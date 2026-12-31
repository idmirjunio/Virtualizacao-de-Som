#include "pcmmap.h"
#include "evidence.h"

namespace Kvirt {
int preferredWidth(const Hardware &h,const Pcm &pcm)
{
    for (const auto &iface : h.session.interfaces) {
        if (iface.capture!=pcm.capture || iface.pcm!=QString::number(pcm.device) ||
            (!iface.subdevice.isEmpty() && iface.subdevice!=QString::number(pcm.sub))) continue;
        if (!iface.inconsistent && iface.expected>0 && iface.expected==iface.ports.size() && iface.missing().isEmpty())
            return iface.expected;
    }
    return 0;
}

QVariantMap encodeBindings(const PcmMap &map)
{
    QVariantMap result;
    for (const auto &[node,b] : map.asKeyValueRange())
        result[node]=QVariantMap{{"device",b.device},{"sub",0},{"capture",b.capture},{"stream",b.stream},
            {"offset",b.offset},{"width",b.width},{"channels",b.channels}};
    return result;
}

PcmMap measuredPcms(const Hardware &hw,const QVariantList &history)
{
    PcmMap result;
    if (hw.key.isEmpty() || hw.config.isEmpty() || hw.ambiguous) return result;
    // A fresh sweep supersedes the previous one only for the directions tested.
    QSet<bool> seen;
    for (auto it=history.crbegin();it!=history.crend() && seen.size()<2;++it) {
        const auto m=it->toMap();
        if (m.value("id")!=54 || m.value("version")!=1 || m.value("board")!=hw.key ||
            m.value("config")!=hw.config || m.value("session").toString().isEmpty() ||
            (m.value("state")!=Done && m.value("state")!=Partial)) continue;
        const auto map=m.value("pcmMap").toMap();
        for (bool input : {false,true}) {
            if (seen.contains(input) || !m.value(input?"testedInputs":"testedOutputs").toBool()) continue;
            seen.insert(input);
            if (m.value("proof")!=Observed) continue;
            for (const auto &[node,value] : map.asKeyValueRange()) {
                const auto fields=value.toMap();
                const auto w=hw.topology.nodes.value(node);
                if (w.digital || w.type!=(input?"Audio Input":"Audio Output") ||
                    fields.value("capture")!=input || fields.value("sub")!=0) continue;
                PcmBinding b{fields.value("device",-1).toInt(),fields.value("stream").toInt(),
                    fields.value("offset",-1).toInt(),fields.value("width").toInt(),fields.value("channels").toInt(),input};
                if (b.device<0 || b.stream<=0 || b.offset<0 || b.width!=w.width || b.width<1 ||
                    b.channels<b.width || b.offset>b.channels-b.width ||
                    (!w.pcm.isEmpty() && w.pcm!=QString::number(b.device))) continue;
                for (const auto &p : hw.pcms) {
                    if (p.device!=b.device || p.sub!=0 || p.capture!=input) continue;
                    const int width=preferredWidth(hw,p);
                    if (!width || width==b.channels) result[node]=b;
                }
            }
        }
    }
    // A shared converter needs its declared anchor from the same measured stream.
    for (auto it=result.begin();it!=result.end();) {
        const auto &w=hw.topology.nodes[it.key()];
        if (!w.pcm.isEmpty()) { ++it; continue; }
        bool anchored=false;
        for (const auto &[node,b] : result.asKeyValueRange()) {
            if (b.capture!=it->capture || b.device!=it->device || b.stream!=it->stream ||
                b.channels!=it->channels || node.section('/',0,0)!=it.key().section('/',0,0)) continue;
            if (hw.topology.nodes[node].pcm==QString::number(b.device) &&
                (b.offset+b.width<=it->offset || it->offset+it->width<=b.offset)) anchored=true;
        }
        if (anchored) ++it;
        else it=result.erase(it);
    }
    return result;
}

QString pcmFor(const Hardware &hw,const Widget &w,const PcmMap &measured)
{
    if (!w.pcm.isEmpty()) return w.pcm;
    if (w.stream>0) {
        QSet<QString> possible;
        for (const auto &other : hw.topology.nodes)
            if (other.id.section('/',0,0)==w.id.section('/',0,0) && other.type==w.type && other.stream==w.stream
                && !other.pcm.isEmpty()) possible.insert(other.pcm);
        if (possible.size()==1) {
            for (const auto &p : hw.pcms)
                if (p.advancing && p.capture==(w.type=="Audio Input") && QString::number(p.device)==*possible.begin())
                    return *possible.begin();
        }
    }
    return measured.contains(w.id)?QString::number(measured[w.id].device):QString{};
}
}
