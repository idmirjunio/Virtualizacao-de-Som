#include "evidence.h"
#include "batch.h"
#include "verification/restore.h"
#include <QFile>
#include <KLocalizedString>
#include <QRegularExpression>
#include <QSysInfo>

namespace Kvirt {
static QString number(int value) { return value>0?QString::number(value):i18n("Desconhecido"); }

struct Map {
    QString pcm;
    QStringList positions;
    bool digital;
};
static QString arrangement(const QList<Map> &maps, QString positions)
{
    const auto wanted = positions.split(' ');
    QStringList results;
    for (bool digital : {false,true}) {
        QSet<QString> all, devices;
        bool single = false;
        for (auto &map : maps) {
            if (map.digital!=digital) continue;
            QSet<QString> channels(map.positions.cbegin(),map.positions.cend());
            auto covers = [&](const auto &set) {
                return std::all_of(wanted.begin(),wanted.end(),[&](auto p){return set.contains(p);});
            };
            if (covers(channels)) {
                single = true;
                results << (digital?i18n("Digital"):i18n("Analógico"))+" · PCM "+map.pcm;
            }
            if (!map.pcm.isEmpty() && !devices.contains(map.pcm)) {
                devices.insert(map.pcm);
                all.unite(channels);
            }
        }
        if (!single && devices.size()>1 && std::all_of(wanted.begin(),wanted.end(),[&](auto p){return all.contains(p);}))
            results << i18n("Distribuído entre PCMs %1",QStringList(devices.values()).join(", "));
    }
    return positions+" — "+(results.isEmpty()?i18n("Mapa não demonstrado"):results.join(" / "));
}

static QString jackDirection(const QString &controls)
{
    const auto flags=controls.split(' ',Qt::SkipEmptyParts);
    const bool input=flags.contains("IN"), output=flags.contains("OUT");
    if (input && output) return i18n("entrada e saída habilitadas");
    if (input) return i18n("agora como entrada");
    if (output) return i18n("agora como saída");
    if (controls.startsWith("0x00:")) return i18n("pino desativado");
    return {};
}

Report evaluate(const Hardware &h, const QVariantList &history, const QVariantMap &profiles,
                const QSet<QString> &detected)
{
    Report r;
    r.date = timestamp();
    const auto &card = h.session;
    const auto &s = h.solution;
    const bool hda = !h.topology.nodes.isEmpty();
    const auto noData = i18n("Sem dados suficientes nesta configuração.");
    const auto policy = !card.policyKnown?i18n("Trava desconhecida"):card.locked?i18n("Pro Áudio travado"):i18n("Sem trava");
    r.status = QStringList{card.current.isEmpty()?i18n("Perfil desconhecido"):card.current,policy,
        h.busy?i18n("Em uso — %1",h.usage.join(", ")):h.pcms.isEmpty()?i18n("Uso desconhecido"):i18n("PCMs livres")}.join(" · ");
    if (QFile::exists(journal(h.key))) r.status += "\n"+i18n("Recuperação pendente. Testes ativos bloqueados.");
    for (auto warning : h.errors+QStringList{h.block}) if (!warning.isEmpty()) r.status += "\n"+warning;
    QMap<int,QStringList> answers;
    QMap<int,Proof> proofs;
    QMap<int,QString> sources;
    QSet<int> partial;
    auto add = [&](int id, QString value, QString source = "ALSA", Proof proof = Declared) {
        if (value.trimmed().isEmpty()) return;
        answers[id] << value;
        sources[id] = source;
        proofs[id] = proof;
    };
    add(1,h.label()+(card.key.isEmpty()?i18n(" · só ALSA"):i18n(" · dispositivo %1 no PipeWire",card.sessionId)));
    if (card.key.isEmpty()) partial << 1;
    add(2,h.product,"sysfs");
    add(3,h.bus,"sysfs");
    add(4,h.product+" "+h.topology.codecs.join("\n"),"sysfs + ALSA");
    add(5,h.topology.codecs.join("\n"));
    add(6,h.driver+" · Linux "+QSysInfo::kernelVersion(),"sysfs");
    add(7,i18n("Hardware %1 com interface ALSA. Monitores e nós virtuais excluídos.",h.bus),"sysfs");
    int jacks=0, converters[2]{}, widths[2]{}, ports[2]{}, usbMax[2]{};
    bool hasLocation=false, hasProperties=false;
    QStringList pins, paths[2], mappings;
    const auto measured=measuredPcms(h,history);
    bool mapped=false, observed=false;
    bool missingPcm[2]{};
    QSet<QString> activeConverters[2], activeJacks;
    QMap<QString,QStringList> destinations;
    QSet<QString> ins, outs;
    for (const auto &a : s.routes) {
        (a.capture?ins:outs).insert(a.jack);
        paths[a.capture] << a.description();
        if (!a.capture && !destinations[a.converter].contains(a.jack)) destinations[a.converter] << a.jack;
        if (a.active) {
            activeJacks << a.jack;
            activeConverters[a.capture] << a.converter;
        }
        add(37,a.description()+(a.selections.isEmpty()?i18n(" · fixa"):i18n(" · selecionável")),"HDA",Estimated);
    }
    for (const auto &w : h.topology.nodes) {
        const auto label = w.id+" · "+w.type;
        add(31,label,"HDA");
        if (w.digital) {
            add(10,label+" "+w.pin+" "+w.caps,"HDA + ELD");
            continue;
        }
        if (w.type=="Audio Output" || w.type=="Audio Input") {
            int dir = w.type=="Audio Input";
            ++converters[dir];
            widths[dir]+=w.width;
            add(8+dir,label,"HDA");
            add(11,i18n("%1 · %2 canais",label,w.width),"HDA");
            const auto pcm=pcmFor(h,w,measured);
            const auto name=w.id+" · "+(dir?i18n("Entrada"):i18n("Saída"));
            if (pcm.isEmpty()) {
                mappings << name+i18n(" · PCM a identificar");
                missingPcm[dir]=true;
            } else {
                mapped=true;
                QString line=name+" · PCM "+pcm;
                if (measured.contains(w.id) && QString::number(measured[w.id].device)==pcm) {
                    const auto &b=measured[w.id];
                    line+=i18n(".0 · canais %1–%2 · fluxo %3 observado no lote",b.offset+1,b.offset+b.width,b.stream);
                    observed=true;
                } else if (!w.pcm.isEmpty()) line+=i18n(" · declarado pelo driver");
                else {
                    line+=i18n(" · fluxo %1 compartilhado em uso",w.stream);
                    observed=true;
                }
                mappings << line;
            }
        }
        if (w.mixer()) {
            QStringList inputs;
            for (int i=0; i<w.sources.size(); ++i)
                inputs << w.sources[i]+(i>=w.muted.size()?" ?":w.muted[i]?i18n(" mudo"):i18n(" aberto"));
            add(32,label+" ← "+inputs.join(", "),"HDA");
        } else if (w.sources.size()>1) add(33,label+" ← "+w.sources.join(", ")+" · "+w.sources.value(w.selected,"?"),"HDA");
        if (!w.amps.isEmpty()) add(34,label+" "+w.amps,"HDA");
        if (!w.pinNode() || !w.external) continue;
        ++jacks;
        auto pin = w.id+" "+w.pin+" "+w.color;
        pins << pin;
        add(16,pin,"HDA");
        const auto jack=jackInfo(w);
        const auto direction=jackDirection(w.direction);
        hasLocation |= !jack.location.isEmpty();
        hasProperties |= !jack.function.isEmpty() || !jack.color.isEmpty() || !direction.isEmpty();
        if (jack.location.isEmpty()) partial << 17;
        if (jack.function.isEmpty() || jack.color.isEmpty() || direction.isEmpty()) partial << 18;
        add(17,w.id+" · "+(jack.location.isEmpty()?i18n("posição desconhecida"):jack.location),"HDA");
        add(18,QStringList{w.id,jack.function.isEmpty()?i18n("função desconhecida"):jack.function,
            jack.color.isEmpty()?i18n("cor desconhecida"):jack.color,
            direction.isEmpty()?i18n("direção atual desconhecida"):direction}.join(" · "),"HDA");
        add(19,w.id+" "+w.direction+" "+w.amps,"HDA + ALSA");
        if (ins.contains(w.id)) add(22,pin,"HDA",Estimated);
        if (outs.contains(w.id)) add(23,pin,"HDA",Estimated);
        if (ins.contains(w.id) && outs.contains(w.id)) add(24,pin+i18n(" · uma direção por vez"),"HDA",Estimated);
        if (outs.contains(w.id) && w.pin.contains("Line Out")) add(25,pin,"HDA",Estimated);
        if (w.has("HP")) add(26,w.id+" "+w.caps+" "+w.eapd+" "+w.controls,"HDA");
        if (!w.vref.isEmpty()) add(27,w.id+" "+w.vref,"HDA");
    }
    if (!hasLocation) proofs[17]=Unknown;
    if (!hasProperties) proofs[18]=Unknown;
    for (auto it=destinations.cbegin(); it!=destinations.cend(); ++it)
        add(13,it.key()+" → "+it.value().join(", "),"HDA",Estimated);
    const QString estimate = i18n("Rotas candidatas · reprodução %1, captura %2. Falta verificar formatos, PCMs e operação conjunta.",
        number(s.channels[0]),number(s.channels[1]))+(s.truncated?i18n(" Busca parcial."):"");
    if (!s.routes.isEmpty()) {
        add(14,estimate,"HDA",Estimated);
        for (const auto &set : s.best) for (const auto &a : set) add(14,a.description(),"HDA",Estimated);
        add(38,answers[13].join("\n")+"\n"+answers[33].join("\n"),"HDA",Estimated);
        add(39,s.mirrors.join("\n"),"HDA",Estimated);
        add(40,s.conflicts.join("\n"),i18n("Seleção ou direção incompatível"),Estimated);
        for (int i : {0,1}) add(35+i,paths[i].join("\n"),"HDA",Estimated);
        add(106,(paths[0]+paths[1]).join("\n"),"HDA",Estimated);
        add(107,answers[14].join("\n")+"\n"+s.conflicts.join("\n"),"HDA",Estimated);
    }
    add(10,h.digital.join("\n"),"HDA + ELD");
    add(19,h.controls.filter("Jack").join("\n"),"HDA + ALSA");
    if (answers.contains(19)) add(19,i18n("Estado dos sensores de plugue no item 020."),"HDA + ALSA");
    const auto sensors=jackStates(h.controls);
    QStringList readings, phantoms;
    bool anyReadable=false;
    for (const auto &[name,connected] : sensors.asKeyValueRange()) {
        if (!connected.has_value()) {
            if (name.contains("Phantom Jack")) phantoms << name;
            else readings << i18n("%1 · estado desconhecido",name);
            partial << 20;
            continue;
        }
        anyReadable=true;
        auto status = *connected ? i18n("conectado") : i18n("desconectado");
        if (detected.contains(name)) status+=i18n(" · conexão e retirada detectadas");
        readings << name+" · "+status;
    }
    if (!phantoms.isEmpty())
        readings << i18n("O driver não informa se há um plugue conectado nas portas abaixo (Phantom Jack).") << phantoms;
    if (readings.isEmpty()) {
        readings << i18n("Nenhum sensor de plugue legível. Presença desconhecida.");
        partial << 20;
    }
    add(20,readings.join("\n"),"ALSA",anyReadable?Observed:Unknown);
    partial << 19 << 38 << 14 << 107 << 66 << 68;
    QSet<QString> listed;
    for (const auto &p : h.pcms) {
        auto name = p.label().section(" · ",1);
        auto key = QString("PCM %1 · ").arg(p.device)+name;
        if (!listed.contains(key)) add(51,key);
        listed << key;
        add(52,p.label()+" · "+p.status);
        const auto width=preferredWidth(h,p);
        if (width>0) mappings << i18n("%1 · %2 canais anunciados pelo PipeWire",p.label(),width);
        if (p.advancing) mappings << p.label()+" · "+p.params.simplified();
    }
    if (missingPcm[0] || missingPcm[1]) {
        partial << 54;
        mappings << i18n("Use “Testar tudo” com a placa livre para identificar os PCMs pendentes.");
        if (missingPcm[1]) mappings << i18n("Para verificar as entradas, marque “Incluir testes de captura”.");
    }
    if (!hda) {
        partial << 54;
        mappings << i18n("O driver não expõe conversores HDA para esta placa.");
    }
    add(54,mappings.join("\n"),"ALSA + HDA + PipeWire",observed?Observed:mapped?Declared:Unknown);
    add(51,h.usb.join("\n"));
    add(60,QStringList{estimate,answers[51].join("\n"),h.errors.join("\n")}.join("\n"),"ALSA + PipeWire",Estimated);
    partial << 60;
    add(61,card.profiles.join("\n"),"WirePlumber");
    QList<Map> maps;
    bool digital = !h.digital.isEmpty() && !converters[0];
    for (auto it=card.interfaces.cbegin(); it!=card.interfaces.cend(); ++it) {
        const auto &iface = it.value();
        QStringList details;
        for (auto port=iface.ports.cbegin(); port!=iface.ports.cend(); ++port)
            details << QString::number(port.key())+" "+port.value().section(' ',-1);
        add(62,QString("%1 · %2 · PCM %3 · %4/%5 · %6").arg(it.key(),iface.direction,iface.pcm)
            .arg(iface.ports.size()).arg(iface.expected).arg(details.join(", ")),"PipeWire",Observed);
        if (iface.inconsistent || iface.expected<1 || !iface.missing().isEmpty()) { partial << 62; continue; }
        ports[iface.capture]+=iface.ports.size();
        if (!iface.capture) maps << Map{iface.pcm,iface.positions,digital || iface.label.contains("hdmi",Qt::CaseInsensitive)};
    }
    for (auto stream : h.usb) {
        bool capture = false;
        for (auto line : stream.split('\n')) {
            line = line.trimmed();
            if (line=="Playback:" || line=="Capture:") capture = line=="Capture:";
            if (line.startsWith("Channels:")) usbMax[capture]=qMax(usbMax[capture],line.section(' ',1).toInt());
            if (!capture && line.startsWith("Channel map:"))
                maps << Map{stream.section('\n',0,0),line.mid(12).simplified().split(' ',Qt::SkipEmptyParts),false};
        }
    }
    if (!answers[62].isEmpty()) {
        for (auto it=profiles.cbegin(); it!=profiles.cend(); ++it)
            if (it.key()!=card.current) add(63,it.key()+"\n"+it.value().toString()+"\n"+card.current+"\n"+answers[62].join("\n"),"PipeWire",Observed);
    }
    if (!card.key.isEmpty()) {
        add(64,card.profiles.filter("pro-audio").value(0,i18n("Pro Áudio não anunciado"))+" · "+card.current+" · "+policy,"WirePlumber");
        add(65,card.current+"\n"+answers[62].join("\n")+"\n"+answers[51].join("\n"),"WirePlumber + ALSA",Observed);
        if (card.current!="pro-audio" || partial.contains(62) || card.expectedInterfaces.isEmpty()
            || card.expectedInterfaces.size()!=card.interfaces.size()) partial << 65;
    }
    add(66,(h.controls.filter("Independent HP")+h.hints.filter("indep_hp")).join("\n"));
    add(67,h.controls.filter("Auto-Mute").join("\n"));
    add(68,(h.controls.filter("Auto-Mic")+h.controls.filter("Auto Switch")+h.hints.filter("auto")).join("\n"));
    const QList<QStringList> layouts{{"MONO"},{"FL FR"},{"FL FR LFE"},{"FL FR FC","FL FR FC LFE"},
        {"FL FR RL RR","FL FR RL RR LFE"},{"FL FR FC RL RR","FL FR FC RL RR LFE"},
        {"FL FR FC LFE RC SL SR"},{"FL FR FC RL RR SL SR","FL FR FC LFE RL RR SL SR"}};
    for (int i=0;i<layouts.size();++i) {
        for (auto pattern : layouts[i]) {
            auto line = arrangement(maps,pattern);
            if (line.endsWith(i18n("Mapa não demonstrado"))) partial << 69+i;
            add(69+i,line,"ALSA + PipeWire",Estimated);
            add(78,line,"ALSA + PipeWire",Estimated);
        }
    }
    for (const auto &map : maps) add(77,"PCM "+map.pcm+" · "+map.positions.join(" "),"ALSA + PipeWire");
    add(78,i18n("Ordem física e sincronismo não medidos."),"ALSA + PipeWire",Estimated);
    add(92,h.initial.join("\n"),"sysfs");
    add(93,(h.overrides+h.hints).join("\n"),"sysfs");
    add(94,(h.initial+h.overrides+h.user+answers[19]).join("\n"),"sysfs + HDA");
    if (hda) add(97,i18n("Parâmetro patch do módulo · %1. Persistência não testada.",h.patches.isEmpty()?noData:h.patches.join(", ")),"sysfs");
    QMap<int,QVariantMap> latest;
    QMap<int,int> confirmed;
    for (auto value : history) {
        auto m = value.toMap();
        int id = m["id"].toInt();
        const auto *check=findCheck(id);
        if (!check || check->mode==Mode::Automatic) continue;
        auto expected = observation(h,id,Waiting,Unknown,{},{},{});
        if (m["config"]!=expected["config"] || m["version"]!=expected["version"]) {
            m["state"] = Stale;
            m["proof"] = Unknown;
        } else if (m["state"]==Done && m["proof"]==Physical) {
            const int count=m["count"].toInt();
            // A corrected physical count replaces the previous one, even if smaller.
            confirmed[id] = id==15?count:qMax(confirmed.value(id),count);
        }
        latest[id] = m;
    }
    auto metric = [&](int id,QString name,int declared,int current,int together) {
        auto values = i18n("Declarado %1 · Agora %2 · Confirmado em conjunto %3",number(declared),number(current),number(together));
        r.metrics << QVariantMap{{"name",name},{"declared",number(declared)},{"current",number(current)},
            {"confirmed",number(together)},{"values",values}};
        add(id,name+" · "+values,i18n("Inventário e medições"),together?Physical:Estimated);
        if (!together) partial << id;
    };
    metric(100,i18n("Jacks analógicos"),jacks,activeJacks.size(),confirmed[15]);
    metric(101,i18n("DACs"),converters[0],activeConverters[0].size(),confirmed[41]);
    metric(101,i18n("ADCs"),converters[1],activeConverters[1].size(),confirmed[42]);
    for (int i : {0,1})
        metric(102,i?i18n("Canais de captura"):i18n("Canais de reprodução"),qMax(widths[i],usbMax[i]),ports[i],
               i?confirmed[49]:qMax(confirmed[47],2*confirmed[48]));
    metric(103,i18n("Saídas mono"),0,0,confirmed[47]);
    metric(103,i18n("Pares estéreo"),0,0,confirmed[48]);
    answers[100] << pins;
    answers[100] << i18n("Agora indica rotas selecionadas sem mute total. Presença do plugue e sinal exigem verificação.");
    for (int id : {100,101,102,103}) proofs[id]=Estimated;
    answers[101] << answers[8] << answers[9];
    answers[102] << answers[62] << answers[51];
    answers[103] << estimate;
    add(104,i18n("Entradas verificadas juntas · %1",number(confirmed[49])),i18n("Medições"),confirmed[49]?Physical:Unknown);
    if (!confirmed[49]) partial << 104;
    add(105,answers[78].join("\n"),"ALSA + PipeWire",Estimated);
    partial << 78 << 105;
    add(108,i18n("As colunas mostram capacidades do driver, portas do perfil atual e provas físicas na mesma configuração. Consulte 014 para as rotas e 099 para a restauração."),i18n("Consolidação"),Estimated);
    const auto statuses = states(), labels = modes();
    const bool hasInputs=std::any_of(h.pcms.cbegin(),h.pcms.cend(),[](const Pcm &p){ return p.capture; });
    const bool hasOutputs=std::any_of(h.pcms.cbegin(),h.pcms.cend(),[](const Pcm &p){ return !p.capture; });
    const QStringList levels{i18n("Desconhecido"),i18n("Declarado"),i18n("Estimado"),i18n("Observado em execução"),i18n("Confirmado fisicamente")};
    const QSet<int> specific{16,17,18,22,23,24,25,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40,92,93,94,97};
    for (auto &check : catalog()) {
        int id = check.id;
        auto row = latest.value(id);
        if (row.isEmpty()) {
            const bool active = check.mode!=Mode::Automatic;
            auto answer = answers.value(id).join("\n");
            State state = active?Waiting:answer.isEmpty() || partial.contains(id)?Partial:Done;
            if (active) answer = check.mode==Mode::Guided?i18n("Requer verificação guiada."):i18n("Requer autorização do lote.");
            if (!hda && specific.contains(id) && h.bus=="USB") {
                state = Inapplicable;
                answer = i18n("O dispositivo USB não expõe essa topologia HDA.");
            } else if (active && !h.block.isEmpty()) {
                state = Blocked;
                answer = h.block;
            }
            row = observation(h,id,state,proofs.value(id,Unknown),sources.value(id,i18n("Sem medição")),answer.isEmpty()?noData:answer,{});
            row["date"] = r.date;
        }
        row["status"] = statuses.value(row["state"].toInt());
        row["evidence"] = levels.value(row["proof"].toInt());
        row["title"] = QString("%1 · ").arg(id,3,10,QChar('0'))+check.name;
        row["mode"] = labels[int(check.mode)];
        const bool interactive=check.mode==Mode::Guided || QList<int>{30,44,45,96}.contains(id);
        row["interactive"]=interactive;
        row["batchable"]=batchable(id);
        const bool wantsOutput=check.mode==Mode::Guided && !manualOnly(id) && (!needsCapture(id) || id==87 || id==89);
        row["manualAvailable"]=interactive && row["state"].toInt()!=Inapplicable && (!needsHelper(id) || hda) &&
            (!needsCapture(id) || hasInputs) && (!wantsOutput || hasOutputs);
        row["group"] = check.group;
        row["stage"] = check.stage;
        row["condition"] = row["state"].toInt()==Stale ? i18n("Configuração anterior") :
            row["state"].toInt()==Blocked ? i18n("Indisponível nesta sessão") :
            row["profile"].toString().isEmpty()?i18n("Perfil desconhecido"):row["profile"].toString();
        row["criterion"] = check.criterion;
        r.rows << row;
    }
    return r;
}
}
