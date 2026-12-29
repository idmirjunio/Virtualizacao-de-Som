#include "topology.h"
#include <KLocalizedString>
#include <QRegularExpression>

namespace Kvirt {
void Topology::parse(const QString &descriptor)
{
    static const QRegularExpression header("^Node (0x[0-9a-fA-F]+) \\[(.+)\\] wcaps (0x[0-9a-fA-F]+)");
    static const QRegularExpression link("(0x[0-9a-fA-F]+)(\\*?)");
    static const QRegularExpression assignment("stream=(\\d+), channel=(\\d+)");
    static const QRegularExpression pair("\\[([^\\]]+)\\]");
    QString prefix, meta;
    Widget *node = nullptr;
    bool connections = false;
    for (auto line : descriptor.split('\n')) {
        line = line.simplified();
        if (line.startsWith("Address:")) prefix = line.section(' ',1,1) + "/";
        if (line.startsWith("Codec:") || line.startsWith("Address:") || line.contains(" Id:"))
            meta += line+" ";
        if (line.startsWith("Node ")) {
            node = nullptr;
            connections = false;
            auto match = header.match(line);
            if (!match.hasMatch() || prefix.isEmpty()) continue;
            auto id = prefix+match.captured(1);
            node = &nodes[id];
            node->id = id;
            node->type = match.captured(2);
            auto bits = match.captured(3).toUInt(nullptr,0);
            node->width = 1 + (bits & 1) + ((bits >> 12) & 14);
            node->digital = (bits & 0x200) || line.contains("Digital");
            continue;
        }
        if (!node) continue;
        auto &w = *node;
        if (connections && line.startsWith("0x")) {
            auto matches = link.globalMatch(line);
            while (matches.hasNext()) {
                auto m = matches.next();
                if (!m.captured(2).isEmpty()) w.selected = w.sources.size();
                w.sources << prefix+m.captured(1);
            }
            continue;
        }
        connections = line.startsWith("Connection:");
        if (line.startsWith("Pincap ")) w.caps = line.section(':',1).trimmed();
        if (line.startsWith("Pin Default")) {
            w.pin = line.mid(12);
            w.external = line.contains("[Jack]") && !line.contains(" at Int ");
        }
        if (line.startsWith("Pin-ctls:")) w.direction = line.mid(10);
        if (line.startsWith("Conn =")) w.color = line;
        if (line.startsWith("Vref caps:")) w.vref = line.mid(10);
        if (line.startsWith("EAPD ")) w.eapd = line;
        if (line.startsWith("Control:")) w.controls += line+" ";
        if (line.startsWith("Device:")) w.pcm = line.section("device=",1,1);
        if (line.startsWith("Converter:")) {
            const auto m = assignment.match(line);
            if (m.hasMatch()) {
                w.stream = m.captured(1).toInt();
                w.offset = m.captured(2).toInt();
            }
        }
        if (line.startsWith("Amp-")) {
            w.amps += line+" ";
            if (!line.contains("vals:")) continue;
            auto matches = pair.globalMatch(line);
            while (matches.hasNext()) {
                bool mute = true;
                for (auto v : matches.next().captured(1).split(' ',Qt::SkipEmptyParts))
                    mute &= bool(v.toUInt(nullptr,0) & 128);
                if (line.startsWith("Amp-In")) w.muted << mute;
                else w.outMuted = mute;
            }
        }
    }
    if (!meta.isEmpty()) codecs << meta.trimmed();
}

QString Route::description() const
{
    return path.join(" → ") + (active ? i18n(" · selecionada, conferir sinal") : i18n(" · alternativa"));
}
bool Route::compatible(const Route &other) const
{
    for (auto it = selections.cbegin(); it != selections.cend(); ++it)
        if (other.selections.contains(it.key()) && other.selections.value(it.key())!=it.value()) return false;
    return capture==other.capture || jack!=other.jack;
}

Solution solve(const Topology &t, const std::atomic_bool *cancel)
{
    Solution result;
    int budget = 50000;
    auto limit = [&] {
        if (--budget>0 && !(cancel && *cancel)) return false;
        result.truncated = true;
        return true;
    };
    // Follow upstream edges, keeping selector requirements on the individual path.
    auto walk = [&](auto &&self, const Widget &w, Route route) -> void {
        if (limit() || route.path.contains(w.id) || w.digital) return;
        if (route.path.size()>=64 || result.routes.size()>=512) { result.truncated=true; return; }
        route.path.prepend(w.id);
        route.active &= !w.outMuted;
        if (w.pinNode()) {
            if (!w.external || !w.has(route.capture?"IN":"OUT")) return;
            route.jack = w.id;
            route.active &= w.direction.contains(route.capture?"IN":"OUT");
            if (route.capture) {
                route.width = qMin(route.width,w.width);
                result.routes << route;
                return;
            }
            if (route.path.size()>1) return;
        } else if (w.type=="Audio Output") {
            if (!route.capture) {
                route.converter = w.id;
                route.width = qMin(w.width,t.nodes.value(route.jack).width);
                result.routes << route;
            }
            return;
        } else if (w.type!="Audio Input" && w.type!="Audio Selector" && !w.mixer()) return;
        for (int i=0; i<w.sources.size() && budget>0; ++i) {
            auto source = t.nodes.constFind(w.sources[i]);
            if (source==t.nodes.cend()) continue;
            Route next = route;
            if (!w.mixer() && w.sources.size()>1) {
                next.selections[w.id] = source->id;
                next.active &= i==w.selected;
            }
            next.active &= !w.muted.value(i);
            self(self,*source,next);
        }
    };
    for (const auto &w : t.nodes) {
        Route r;
        if (w.type=="Audio Input") {
            r.capture = true;
            r.converter = w.id;
            r.width = w.width;
        } else if (!w.pinNode()) continue;
        walk(walk,w,r);
    }
    for (int i=0; i<result.routes.size(); ++i) {
        const auto &a = result.routes[i];
        for (int j=0; j<i; ++j) {
            const auto &b = result.routes[j];
            if (!a.compatible(b) && result.conflicts.size()<24)
                result.conflicts << a.path.join(" → ")+ " × "+b.path.join(" → ");
            else if (!a.capture && a.converter==b.converter && a.jack!=b.jack && result.mirrors.size()<24)
                result.mirrors << a.converter+" → "+a.jack+" + "+b.jack;
        }
    }
    for (int dir : {0,1}) {
        QList<Route> chosen;
        budget = 80000;
        auto search = [&](auto &&self, int start, int channels) -> void {
            if (channels>result.channels[dir]) {
                result.channels[dir] = channels;
                result.best[dir] = chosen;
            }
            for (int i=start; i<result.routes.size(); ++i) {
                if (limit()) return;
                const auto &r = result.routes[i];
                if (r.capture!=bool(dir)) continue;
                if (std::any_of(chosen.cbegin(),chosen.cend(),[&](const Route &a){
                    return a.jack==r.jack || a.converter==r.converter || !a.compatible(r);
                })) continue;
                chosen << r;
                self(self,i+1,channels+r.width);
                chosen.removeLast();
            }
        };
        search(search,0,0);
    }
    return result;
}
}
