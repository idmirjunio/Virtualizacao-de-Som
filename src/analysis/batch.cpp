#include "batch.h"
#include "verification/restore.h"
#include <KLocalizedString>
#include <QFile>
#include <QDataStream>

namespace Kvirt {
namespace {
const QList<int> stages{53,12,50,55,59,88};
const QList<int> negotiationIds{53,56,57,58};

QString requestKey(const Hardware &h, const Request &req)
{
    QStringList fields{h.key,h.config,req.route};
    const bool negotiation = negotiationIds.contains(req.id);
    if (!negotiation) fields << QString::number(req.rate);
    for (int i : req.selected) {
        const auto &p = h.pcms.at(i);
        fields << QString("%1/%2/%3/%4").arg(p.device).arg(p.sub).arg(p.capture).arg(req.widths.value(i,2));
        if (!negotiation) fields << req.formats.value(i);
    }
    return digest(fields.join('|'));
}

int preferredWidth(const Hardware &h, const Pcm &pcm)
{
    for (const auto &iface : h.session.interfaces) {
        if (iface.capture!=pcm.capture || iface.pcm!=QString::number(pcm.device) ||
            (!iface.subdevice.isEmpty() && iface.subdevice!=QString::number(pcm.sub))) continue;
        if (!iface.inconsistent && iface.expected>0 && iface.expected==iface.ports.size() && iface.missing().isEmpty())
            return iface.expected;
    }
    return 0;
}

bool valid(const QVariantMap &m)
{
    return m.value("state").toInt()==Done && m.value("proof").toInt()>=Observed &&
           !m.value("session").toString().isEmpty() && m.value("version").toInt()==1;
}
}

bool batchable(int id) { return stages.contains(id) || negotiationIds.contains(id); }
int coveredChecks(int id) { return id==53 ? negotiationIds.size() : 1; }
QString stepName(int id)
{
    if (id==53) return i18n("Canais, taxas e formatos");
    const auto *check = findCheck(id);
    return check ? check->name : QString{};
}

int BatchPlan::seconds(int stage) const
{
    return stage==53 ? qMax(2,int(negotiation.selected.size())) : (durationMs(stage,0)+999)/1000;
}
int BatchPlan::count(int first) const
{
    int n=0;
    for (int i=first;i<stages.size();++i) n+=coveredChecks(stages[i]);
    return n;
}
QVariantMap BatchPlan::preview(const QString &ticket, bool capture, bool repeat) const
{
    QStringList names;
    int duration=0;
    for (int id : stages) {
        names << stepName(id);
        duration+=seconds(id);
    }
    QByteArray selection;
    QDataStream stream(&selection,QIODevice::WriteOnly);
    stream << ticket << negotiation.route << capture << repeat << stages << negotiation.selected
           << negotiation.widths << flow.rate << flow.widths << flow.formats << reason << reused;
    const QString token=digest(QString::fromLatin1(selection.toHex()));
    return {{"token",token},{"reason",reason},{"limitation",limitation},{"active",count()},{"reused",reused},{"available",count()+reused},
            {"seconds",duration},{"captureAvailable",captureAvailable},{"excluded",excluded},{"steps",names},
            {"targets",targets},{"scoped",!negotiation.route.isEmpty()}};
}

Request selectFormats(const Hardware &h, const Request &base, const QList<PcmFormat> &supported)
{
    // Prefer the active profile width. An explicit Retask width is mandatory.
    static const QStringList formats{"S16_LE","S32_LE","S24_LE","S24_3LE"};
    Request best;
    int bestMatches=-1;
    for (int rate : {48000,44100,96000}) {
        Request trial=base;
        trial.formats.clear();
        trial.rate=rate;
        int matches=0;
        for (int i : base.selected) {
            const int preferred=base.widths.value(i,2);
            int lowest=INT_MAX;
            for (const auto &f : supported) {
                if (f.index!=i || f.rate!=rate || f.channels<1 || f.channels>probeBudget ||
                    (!base.route.isEmpty() && f.channels!=preferred)) continue;
                const int rank=formats.indexOf(f.format);
                if (rank<0) continue;
                const int cost=8*qAbs(f.channels-preferred)+rank;
                if (cost>=lowest) continue;
                trial.widths[i]=f.channels;
                trial.formats[i]=f.format;
                lowest=cost;
            }
            if (trial.widths.value(i)==preferred) ++matches;
        }
        if (trial.formats.size()!=base.selected.size() || matches<=bestMatches || !probeLimit(h,trial).isEmpty()) continue;
        bestMatches=matches;
        best=trial;
    }
    return best;
}

Request storedFormats(const Hardware &h, const Request &base, const QVariantMap &record)
{
    QList<PcmFormat> formats;
    for (const auto &entry : record.value("pcmSelection").toList()) {
        const auto fields=entry.toList();
        if (fields.size()==4)
            formats << PcmFormat{fields[0].toInt(),fields[1].toInt(),fields[2].toInt(),fields[3].toString()};
    }
    return selectFormats(h,base,formats);
}

void tagResults(const Hardware &h, const Request &req, const QList<PcmFormat> &supported, QVariantList &records)
{
    if (!batchable(req.id)) return;
    auto actual=req;
    if (!negotiationIds.contains(req.id))
        for (const auto &f : supported) actual.formats[f.index]=f.format;
    const auto key=requestKey(h,actual);
    for (auto &value : records) {
        auto m=value.toMap();
        m["batchKey"]=key;
        if (m.value("id").toInt()==53 && !supported.isEmpty()) {
            const auto selected=selectFormats(h,req,supported);
            QVariantList encoded;
            for (int i : selected.selected)
                encoded.append(QVariant(QVariantList{i,selected.widths[i],selected.rate,selected.formats[i]}));
            m["pcmSelection"]=encoded;
        }
        value=m;
    }
}

BatchPlan planBatch(const Hardware &h,const QVariantList &history,const Retask &profile,
                    bool capture,bool repeat,const QString &scope)
{
    BatchPlan plan;
    auto &base=plan.negotiation;
    base.id=53;
    base.batch=true;
    base.route=scope;
    const bool scoped=!scope.isEmpty();
    const auto view=profile.view();
    if (h.index<0 || h.key.isEmpty() || h.token.isEmpty() || h.config.isEmpty() || h.ambiguous)
        plan.reason=i18n("Selecione uma placa física identificada.");
    else if (scoped && view.value("key")!=scope) plan.reason=i18n("A ligação mudou. Volte ao Retask.");
    else if (!h.block.isEmpty()) plan.reason=h.block;
    else if (QFile::exists(journal(h.key))) plan.reason=i18n("Reveja a recuperação antes de testar.");
    else if (h.busy) plan.reason=i18n("Placa em uso. Pause os aplicativos de áudio e atualize a análise.");
    if (!plan.reason.isEmpty()) return plan;

    if (scoped) {
        const auto fixed=profile.defaults(53);
        for (auto entry : fixed.value("indices").toList()) {
            const int i=entry.toInt();
            base.selected << i;
            base.widths[i]=fixed.value("widths").toMap().value(QString::number(i)).toInt();
            if (h.pcms.at(i).capture) plan.captureAvailable=true;
        }
        if (!profile.accepts(53,base.selected,base.widths,{})) {
            plan.reason=i18n("Identifique os PCMs desta ligação antes de testar.");
            return plan;
        }
        base.wiring=profile.paths(53);
        if (plan.captureAvailable && !capture) {
            plan.reason=i18n("Esta ligação inclui entradas. Autorize a captura para testar o perfil completo.");
            return plan;
        }
    } else {
        for (int i=0;i<h.pcms.size();++i) {
            const auto &p=h.pcms[i];
            if (p.sub!=0) continue;
            const int width=preferredWidth(h,p);
            if (h.session.locked && !width) {
                plan.excluded << i18n("%1 · fora do mapa Pro Áudio disponível.",p.label());
                continue;
            }
            if (p.capture) {
                plan.captureAvailable=true;
                if (!capture) continue;
            }
            base.selected << i;
            base.widths[i]=width ? width : 2;
        }
    }
    if (base.selected.isEmpty()) {
        plan.reason=plan.captureAvailable ? i18n("Autorize a captura para testar as entradas.") :
            i18n("Nenhum PCM disponível para o teste automático.");
        return plan;
    }
    bool output=false;
    for (int i : base.selected) {
        const auto &p=h.pcms.at(i);
        if (p.capture) base.capture=true;
        else output=true;
        if (p.status!="closed") plan.reason=i18n("PCM ocupado. Atualize a análise.");
        plan.targets << (scoped ? i18n("%1 · %2 canais",p.label(),base.widths[i]) : p.label());
    }
    if (!plan.reason.isEmpty()) return plan;
    plan.reason=probeLimit(h,base);
    if (!plan.reason.isEmpty()) return plan;

    // Reuse only the latest result for this exact group of endpoints and route.
    const auto latest = [&](int id,const QString &key) -> QVariantMap {
        for (auto it=history.crbegin();it!=history.crend();++it) {
            const auto m=it->toMap();
            if (m.value("id").toInt()==id && m.value("config")==h.config && m.value("batchKey")==key)
                return m;
        }
        return {};
    };
    const auto key=requestKey(h,base);
    const auto negotiated=latest(53,key);
    bool reuse=!repeat && valid(negotiated);
    for (int id : negotiationIds) {
        const auto entry=latest(id,key);
        reuse &= valid(entry) && entry.value("session")==negotiated.value("session");
    }
    if (reuse) plan.flow=storedFormats(h,base,negotiated);
    if (!plan.flow.selected.isEmpty()) plan.reused+=coveredChecks(53);
    else if (reuse && negotiated.contains("pcmSelection")) {
        plan.reused=coveredChecks(53);
        plan.limitation=i18n("Não foi possível testar os fluxos em conjunto. Use “Refazer todos os testes” para negociar os formatos novamente.");
        return plan;
    } else plan.stages << 53;
    const auto requirements=view.value("requirements").toMap();
    const auto pending=view.value("pending").toList();
    int converters=0;
    for (const auto &w : h.topology.nodes)
        if (!w.digital && ((output && w.type=="Audio Output") || (base.capture && w.type=="Audio Input"))) ++converters;
    for (int id : stages) {
        if (id==53 || (scoped && !requirements.contains(QString::number(id)))) continue;
        if (id==12 && converters<2) {
            plan.excluded << i18n("Conversores simultâneos · são necessários dois conversores identificáveis.");
            continue;
        }
        if (id==50 && !(base.capture && output)) {
            plan.excluded << i18n("Reprodução e captura simultâneas exigem os dois sentidos autorizados.");
            continue;
        }
        if ((id==55 || id==59) && base.selected.size()<2) {
            if (id==55) plan.excluded << i18n("Concorrência e sincronismo exigem pelo menos dois fluxos.");
            continue;
        }
        auto flow=plan.flow;
        flow.id=id;
        if (!repeat && ((scoped && !pending.contains(id)) ||
            (!scoped && !flow.selected.isEmpty() && valid(latest(id,requestKey(h,flow)))))) {
            ++plan.reused;
            continue;
        }
        plan.stages << id;
    }
    return plan;
}
}
