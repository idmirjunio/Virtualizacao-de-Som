#include "probe.h"
#include "client.h"
#include "restore.h"
#include <KLocalizedString>
#include <QDir>
#include <QLockFile>
#include <QProcess>
#include <QStandardPaths>
#include <QUuid>
#include <QElapsedTimer>

namespace Kvirt {
bool validatePins(const Hardware &h,const QStringList &spec,bool consent)
{
    if (spec.isEmpty() || spec.size()>16 || h.ambiguous || !h.block.isEmpty() || h.solution.truncated) return false;
    QMap<QString,bool> pins;
    for (const auto &entry : spec) {
        auto parts=entry.split('=');
        if (parts.size()!=2 || pins.contains(parts[0]) || (parts[1]!="in" && parts[1]!="out")) return false;
        bool input=parts[1]=="in";
        const auto &w=h.topology.nodes.value(parts[0]);
        if ((input && !consent) || w.digital || !w.external || !w.has(input?"IN":"OUT")) return false;
        pins[parts[0]]=input;
    }
    QList<Route> routes;
    int budget=20000;
    auto visit=[&](auto &&self,QMap<QString,bool>::const_iterator it) -> bool {
        if (it==pins.cend()) return true;
        for (const auto &r : h.solution.routes) {
            if (--budget<=0) return false;
            if (r.jack!=it.key() || r.capture!=it.value()) continue;
            if (std::any_of(routes.cbegin(),routes.cend(),[&](const Route &other){
                return !r.compatible(other) || (r.capture && r.converter==other.converter);
            })) continue;
            routes << r;
            if (self(self,std::next(it))) return true;
            routes.removeLast();
        }
        return false;
    };
    return visit(visit,pins.cbegin());
}
bool needsCapture(int id) { return QList<int>{29,42,49,50,81,85,87,89}.contains(id); }
bool optionalCapture(int id) { return QList<int>{12,53,55,56,57,58,59,88}.contains(id); }
bool manualOnly(int id) { return id==15; }
bool needsHelper(int id) { return QList<int>{28,29,30,44,45,46,95,96,98,99}.contains(id); }
bool helperAvailable()
{
#ifdef HDA_PROGRAM
    return QFileInfo(HDA_PROGRAM).isExecutable() && QFileInfo(HDA_PROGRAM).ownerId()==0;
#else
    return false;
#endif
}

QVariantList runSession(Hardware h, Request req, std::atomic_bool &stop, QList<PcmFormat> *negotiated)
{
    if (negotiated) negotiated->clear();
    QVariantList result;
    const auto session = QUuid::createUuid().toString(QUuid::WithoutBraces);
    auto record = [&](int id, State state, QString text, Proof proof=Unknown) {
        auto item=observation(h,id,state,proof,needsHelper(id)?"HDA":"ALSA",text,session);
        if (!req.route.isEmpty() && id==req.id) {
            item["board"]=h.key;
            item["route"]=req.route;
            item["targets"]=req.nodes;
        }
        result << item;
    };
    auto refuse = [&](QString reason) {
        record(req.id,stop?Cancelled:Blocked,reason);
        return result;
    };
    const auto *check = findCheck(req.id);
    const bool discovery=req.id==54 && req.batch;
    if (!check || (check->mode==Mode::Automatic && !discovery) || manualOnly(req.id))
        return {};
    if (stop) return refuse(i18n("Cancelado"));
    if (req.batch && !discovery && (check->mode!=Mode::Authorized || needsHelper(req.id)))
        return refuse(i18n("Esta etapa exige uma revisão individual."));
    if (!h.block.isEmpty() || h.ambiguous || !environmentError().isEmpty() || (needsCapture(req.id) && !req.capture))
        return refuse(i18n("Identidade ou autorização insuficiente."));
    QLockFile lock(QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation)+"/kvirt-"+h.key+".lock");
    if (!lock.tryLock()) return refuse(i18n("Outro ensaio em curso."));
    const bool recover = req.id==99 && QFile::exists(journal(h.key));
    if (!recover && QFile::exists(journal(h.key))) return refuse(i18n("Rever recuperação."));
    Hardware live;
    AlsaInventory inventory;
    const Graph g = readGraph();
    for (auto device : inventory.cards(g)) if (h.sameDevice(device)) live = device;
    if (live.index<0 || !live.block.isEmpty()) return refuse(i18n("Placa removida ou substituída."));
    if (live.session.key!=h.session.key || live.session.current!=h.session.current ||
        live.session.sessionId!=h.session.sessionId || live.session.locked!=h.session.locked)
        return refuse(i18n("O perfil ou a sessão mudou. Atualize a análise."));
    inventory.inspect(live,&stop);
    if (stop) return refuse(i18n("Cancelado"));
    if (live.config!=h.config || live.busy) return refuse(i18n("Configuração alterada ou PCM ocupado. Atualize a análise."));
    for (int index : req.selected) {
        if (index<0 || index>=h.pcms.size() || index>=live.pcms.size())
            return refuse(i18n("PCM inválido."));
        const auto &before=h.pcms[index], &now=live.pcms[index];
        if (before.device!=now.device || before.sub!=now.sub || before.capture!=now.capture ||
            (now.capture && !req.capture)) return refuse(i18n("Seleção alterada ou captura não autorizada."));
    }
    if (discovery) {
        if (req.selected.isEmpty() || !probeLimit(live,req).isEmpty())
            return refuse(i18n("Seleção inválida para identificar os PCMs."));
        PcmMap found;
        QSet<QString> conflicts;
        bool inputs=false, outputs=false;
        QStringList details;
        for (int index : req.selected) {
            const auto &pcm=live.pcms.at(index);
            if (stop || pcm.sub!=0) return refuse(i18n("Identificação dos PCMs interrompida."));
            (pcm.capture?inputs:outputs)=true;
            auto one=req;
            one.selected={index};
            const auto sample=probe(live,one,stop);
            if (stop || sample.state==Blocked || sample.state==Cancelled) return refuse(sample.details);
            if (sample.state==Failed) {
                record(54,Failed,sample.details);
                return result;
            }
            if (sample.bindings.isEmpty()) details << pcm.label()+i18n(" · associação inconclusiva");
            for (const auto &[node,b] : sample.bindings.asKeyValueRange()) {
                if (found.contains(node)) conflicts << node;
                found[node]=b;
            }
        }
        for (const auto &node : conflicts) found.remove(node);
        bool complete=!found.isEmpty() && conflicts.isEmpty();
        for (const auto &r : live.solution.routes) {
            if (!(r.capture?inputs:outputs) || !live.topology.nodes.value(r.converter).pcm.isEmpty()) continue;
            if (!found.contains(r.converter)) complete=false;
        }
        details << (complete?i18n("Mapeamento dos PCMs verificado."):
            i18n("Alguns conversores ficaram sem PCM comprovado. Consulte o item 054."));
        record(54,complete?Done:Partial,details.join("\n"),found.isEmpty()?Unknown:Observed);
        auto m=result.last().toMap();
        m["board"]=live.key;
        m["testedInputs"]=inputs;
        m["testedOutputs"]=outputs;
        m["pcmMap"]=encodeBindings(found);
        result.last()=m;
        return result;
    }
    if (req.id==30 && !validatePins(live,req.nodes,req.capture))
        return refuse(i18n("Direções inválidas, conflitantes ou sem autorização de captura."));
    QProcess helper;
    const bool temporary = needsHelper(req.id);
    const bool audio = !temporary || QList<int>{28,29,46}.contains(req.id);
    if (temporary) {
        if (!helperAvailable()) return refuse(i18n("Auxiliar HDA indisponível."));
#ifdef HDA_PROGRAM
        QString action;
        switch (req.id) {
        case 30: action="map"; break;
        case 28: case 96: action="out"; break;
        case 29: action="in"; break;
        case 44: action="gain"; break;
        case 45: action="mute"; break;
        case 46: action="split"; break;
        case 99: if (recover) action="recover"; break;
        }
        if (action.isEmpty()) return refuse(i18n("Incluído em um ensaio temporário."));
        helper.start("/usr/bin/pkexec",{"--disable-internal-agent",HDA_PROGRAM,action,h.token,req.nodes.join(','),live.pinSignature()});
        QElapsedTimer clock;
        clock.start();
        if (!helper.waitForStarted(2000)) return refuse(i18n("Não foi possível iniciar o Polkit."));
        while (helper.state()!=QProcess::NotRunning && !helper.canReadLine() && !stop && clock.elapsed()<45000)
            helper.waitForReadyRead(100);
        const bool ready = helper.canReadLine() && helper.readLine()=="READY\n";
        if (!ready || stop) {
            helper.closeWriteChannel();
            if (!helper.waitForFinished(14000) && helper.state()!=QProcess::NotRunning) helper.terminate();
            if (recover && helper.exitStatus()==QProcess::NormalExit && helper.exitCode()==0 && !QFile::exists(journal(h.key))) {
                record(99,Done,i18n("Valores originais relidos e conferidos."),Observed);
                return result;
            }
            return refuse(i18n("Autorização recusada, tempo esgotado ou alteração insegura. Confira a recuperação."));
        }
        record(95,Done,i18n("Registro prévio verificado para %1",req.nodes.join(", ")),Observed);
        record(96,Done,i18n("Mudança temporária conferida · %1 · %2",action,req.nodes.join(", ")),Observed);
#endif
    }
    Sample sample;
    if (audio) sample = probe(live,req,stop);
    if (negotiated) *negotiated=std::move(sample.formats);
    if (temporary) {
        helper.closeWriteChannel();
        bool restored = helper.waitForFinished(14000) && helper.exitStatus()==QProcess::NormalExit
            && helper.exitCode()==0 && !QFile::exists(journal(h.key));
        for (int id : {98,99}) record(id,restored?Done:Failed,restored?i18n("Restauração conferida."):i18n("Confira o registro de recuperação."),restored?Observed:Unknown);
        if (!restored) return refuse(i18n("O ensaio não pôde ser validado."));
        if (!audio && req.id!=96) record(req.id,Done,i18n("Alteração conferida e desfeita · %1. Outras combinações não testadas.",req.nodes.join(", ")),Observed);
    }
    if (audio) {
        for (int id : QList<int>{53,56,57,58}.contains(req.id)?QList<int>{53,56,57,58}:QList<int>{req.id}) {
            record(id,sample.state,sample.details,sample.state==Done || !sample.expected.isEmpty()?Observed:Unknown);
            if (sample.state==Partial && check->mode==Mode::Guided) {
                auto m = result.last().toMap();
                if (!sample.expected.isEmpty()) m["expected"] = sample.expected;
                int inputs=0;
                for (int index : req.selected)
                    if (live.pcms[index].capture) inputs+=req.widths.value(index,2);
                m["channels"] = needsCapture(id)?inputs:sample.channels;
                if (id==83 && sample.expected.size()>sample.channels) {
                    QStringList slotsByJack;
                    for (const auto &c : req.wiring)
                        for (int i=0;i<c.count;++i)
                            slotsByJack << c.route.jack+" · "+(c.count==2?(i?i18n("Direita"):i18n("Esquerda")):i18n("Canal %1",i+1));
                    m["slotsByJack"]=slotsByJack;
                }
                m["verified"] = sample.verified;
                m["targets"] = req.nodes;
                result.last() = m;
            }
        }
    }
    return result;
}
}
