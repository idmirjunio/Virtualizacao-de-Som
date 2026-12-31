#include "controller.h"
#include "verification/restore.h"
#include <KLocalizedString>
#include <QFile>
#include <QSaveFile>
#include <QUuid>
#include <QtConcurrentRun>
#include <utility>

namespace Kvirt {
void PlugCheck::observe(const QStringList &before,const QStringList &after)
{
    const auto previous = jackStates(before);
    const auto current = jackStates(after);
    QSet<QString> readable;
    for (const auto &[name, connected] : current.asKeyValueRange()) {
        if (!connected.has_value()) continue;
        readable.insert(name);
        const auto last = previous.value(name);
        if (!last.has_value() || last == connected) continue;
        if (*connected) inserted.insert(name);
        else if (inserted.remove(name)) detected.insert(name);
    }
    inserted.intersect(readable);
    detected.intersect(readable);
}

AnalysisController::AnalysisController(AlsaInventory source, Runner runner)
    : inventory(std::move(source)), run(std::move(runner))
{
    connect(&reader,&QFutureWatcher<Scan>::finished,this,[this]{
        readingNow = false;
        if (queued) { queued=false; read(foregroundRead); return; }
        foregroundRead = false;
        if (!abortRead) {
            const auto before = current();
            scan = reader.result();
            if (before.token!=current().token || before.config!=current().config || before.session.key!=current().session.key ||
                before.session.sessionId!=current().session.sessionId || before.ambiguous!=current().ambiguous ||
                before.session.locked!=current().session.locked || before.index!=current().index) {
                ++generation;
                lastBatch.clear();
                response.clear();
            }
            if (!before.sameDevice(current()) || before.session.sessionId!=current().session.sessionId ||
                before.session.key!=current().session.key) {
                plugs={};
            } else plugs.observe(before.controls,current().controls);
            if (wanted!=current().token) notice.clear();
            if (index()<0 && !wanted.isEmpty()) disconnected=true;
            if (!disconnected) wanted = current().token;
            display();
        }
        // A click during polling must be checked against the new inventory and
        // the original authorization, just like a click immediately afterwards.
        if (startAfterRead) {
            auto resume=std::exchange(startAfterRead,{});
            resume();
        }
        Q_EMIT changed();
    });
    connect(&tester,&QFutureWatcher<QVariantList>::finished,this,&AnalysisController::finished);
    connect(&clock,&QTimer::timeout,this,[this]{
        if (--remaining<=0) {
            notice=i18n("Tempo esgotado. Testes interrompidos.");
            stop();
        }
        Q_EMIT changed();
    });
}
AnalysisController::~AnalysisController()
{
    abortRead = abortTest = true;
    reader.waitForFinished();
    tester.waitForFinished();
}
QStringList AnalysisController::cards() const
{
    QStringList result;
    for (const auto &h : scan.cards) result << h.label();
    return result;
}
bool AnalysisController::pending() const
{
    return index()>=0 && QFile::exists(journal(current().key));
}
QString AnalysisController::progress() const
{
    if (!testing()) return {};
    if (startAfterRead) return i18n("Conferindo a placa antes de iniciar…");
    if (running) {
        const auto &batch=*running;
        int seconds=qMax(0,batch.plan.seconds(testId)-int(batch.stepClock.elapsed()/1000));
        for (int i=batch.index+1;i<batch.plan.stages.size();++i)
            seconds+=batch.plan.seconds(batch.plan.stages[i]);
        return i18n("%1 · Etapa %2 de %3 · %4 · %5",current().name,batch.index+1,
            batch.plan.stages.size(),stepName(testId),abortTest || !seconds ? i18n("Encerrando") :
            i18n("Cerca de %1 s restantes",qMax(1,seconds)));
    }
    const auto *check = findCheck(testId);
    if (!check) return {};
    return i18n("%1 · %2 · até %3 s · %4",current().name,check->name,qMax(remaining,0),
        abortTest?i18n("Encerrando"):i18n("Mantenha o volume baixo e aguarde."));
}
void AnalysisController::activate(bool visible)
{
    active = visible;
    if (visible && !testing()) {
        read(report.rows.isEmpty());
        Q_EMIT refreshGraph();
    }
}
void AnalysisController::refresh()
{
    if (!testing()) { read(true); Q_EMIT refreshGraph(); }
}
void AnalysisController::select(int i)
{
    if (i<0 || i>=scan.cards.size() || testing() || (!disconnected && wanted==scan.cards[i].token)) return;
    disconnected=false;
    invalidate();
    wanted = scan.cards[i].token;
    scan.index = -1;
    report = {};
    notice.clear();
    read(true);
    Q_EMIT changed();
}
void AnalysisController::update(Graph value)
{
    graph = std::move(value);
    if (testing()) {
        const auto card = current().session;
        if (!card.key.isEmpty() && (graph.cards.value(card.key).current!=card.current ||
            graph.cards.value(card.key).sessionId!=card.sessionId || graph.cards.value(card.key).conflict ||
            graph.cards.value(card.key).locked!=card.locked)) {
            notice=i18n("A placa ou a sessão mudou. Atualize a análise.");
            stop();
        }
    } else if (active) read();
}
void AnalysisController::read(bool foreground)
{
    if (testId || running) return;
    if (readingNow) {
        queued = abortRead = true;
        if (foreground && !foregroundRead) {
            foregroundRead=true;
            Q_EMIT changed();
        }
        return;
    }
    readingNow = true;
    foregroundRead = foreground;
    abortRead = false;
    reader.setFuture(QtConcurrent::run([inv=inventory,g=graph,key=wanted,lost=disconnected,stop=&abortRead] {
        Scan result;
        result.cards = inv.cards(g);
        for (int i=0;!lost && i<result.cards.size();++i)
            if (key.isEmpty() || result.cards[i].token==key) { result.index=i; break; }

        if (result.index>=0) inv.inspect(result.cards[result.index],stop);
        return result;
    }));
    Q_EMIT changed();
}
void AnalysisController::display()
{
    if (index()<0) { report={}; invalidate(); return; }
    auto h = current();
    EvidenceStore store(h);
    history=store.history;
    report = evaluate(h,history,store.profiles,plugs.detected);
    const auto previous = planner.view();
    planner.update(h,report,store.history);
    if (previous!=planner.view()) Q_EMIT retaskChanged();
    if (!store.error.isEmpty()) notice = store.error;
    const auto map = report.row(62);
    if (!h.session.current.isEmpty() && map["state"]==Done && store.profiles.value(h.session.current)!=map["answer"]) {
        store.profiles[h.session.current] = map["answer"];
        if (!store.save()) notice = i18n("Não foi possível salvar o mapa do perfil.");
    }
}
void AnalysisController::invalidate()
{
    ++generation;
    plugs={};
    response.clear();
    history.clear();
    lastBatch.clear();
    planner.reset();
    Q_EMIT retaskChanged();
}
void AnalysisController::choose(int output,int input)
{
    if (testing() || index()<0) return;
    ++planGeneration;
    planner.choose(output,input);
    Q_EMIT retaskChanged();
}
void AnalysisController::chooseVariant(int i)
{
    if (testing() || index()<0) return;
    ++planGeneration;
    planner.variant(i);
    Q_EMIT retaskChanged();
}
void AnalysisController::moreVariants()
{
    if (testing() || index()<0) return;
    planner.more();
    Q_EMIT retaskChanged();
}
QString AnalysisController::ticket(int id,bool scoped) const
{
    return digest(current().token+current().config+":"+QString::number(generation)+":"+QString::number(id)
        +(scoped?":"+QString::number(planGeneration)+planner.scope(id):QString()));
}
QVariantMap AnalysisController::reviewProfile(int id) const
{
    auto info=review(id);
    if (info.isEmpty() || planner.scope(id).isEmpty() || !planner.view().value("pending").toList().contains(id)) return {};
    if (manualOnly(id) || id==99) return info;
    info["token"]=ticket(id,true);
    info["scoped"]=true;
    auto plan=planner.defaults(id);
    const auto nodes=planner.pins(id);
    if (id==30 || !info["nodes"].toStringList().isEmpty()) info["nodes"]=nodes;
    if (id==30) {
        if (!validatePins(current(),nodes,true)) info["reason"]=i18n("Teste indisponível · conflito ou plano de pinos incompleto.");
        info["capture"]=nodes.filter("=in").size()>0;
        info["impact"]=i18n("Ensaio 030 com registro e restauração (095–099). Retire fontes externas. Cada pino será conferido na direção indicada por até 12 segundos. O ensaio não altera seletores nem ativa polarização.");
        if (nodes.isEmpty()) info["reason"]=i18n("Sem pinos físicos identificados.");
    }
    if (info["pcm"].toBool()) {
        if (info["guide"].toBool() && !nodes.isEmpty())
            info["impact"]=info["impact"].toString()+"\n"+i18n("Rota a conferir · %1",nodes.join(", "));
        info["indices"]=plan.value("indices",QVariantList{});
        info["widths"]=plan.value("widths",QVariantMap{});
        if (plan.isEmpty()) info["reason"]=i18n("PCM a identificar. Confira os itens 051 e 054 antes deste ensaio.");
    }
    return info;
}
QVariantMap AnalysisController::review(int id) const
{
    const auto *check = findCheck(id);
    if (index()<0 || !check || check->mode==Mode::Automatic) return {};
    const auto h = current();
    const bool recover = id==99 && pending();
    QVariantList pcms;
    QStringList nodes, pins;
    const bool duplex = id==50 || id==87 || id==89;
    const bool pcm = !manualOnly(id) && (!needsHelper(id) || id==28 || id==29 || id==46);
    for (int i=0;i<h.pcms.size();++i) {
        const auto &p = h.pcms[i];
        if (!duplex && !optionalCapture(id) && needsCapture(id)!=p.capture) continue;
        pcms << QVariantMap{{"index",i},{"name",p.label()},{"capture",p.capture}};
    }
    for (const auto &w : h.topology.nodes) {
        if (w.digital) continue;
        if (w.external || ((id==44 || id==45) && w.type=="Audio Output")) nodes << w.id;
        if (id==15 && w.external && w.pinNode()) pins << jackDescription(w);
    }
    const bool routing = QList<int>{41,47,48,79,80,83,84,86}.contains(id);
    QString reason = h.block;
    if (pending() && !recover) reason = i18n("Restauração pendente.");
    else if (needsHelper(id) && !helperAvailable()) reason = i18n("Requer o auxiliar HDA opcional instalado.");
    else if (!manualOnly(id) && h.busy) reason = i18n("Em uso · %1",h.usage.join(", "));
    else if (pcm && pcms.isEmpty()) reason = i18n("Nenhum PCM desta direção.");
    if (QList<int>{95,98,99}.contains(id) && !recover) reason = i18n("Etapa automática de um lote com mudança temporária.");
    QStringList impact;
    if (needsHelper(id)) impact << (recover?i18n("Conferir o registro e restaurar os valores pendentes."):
        i18n("Inclui 095, 096, 098 e 099. Polkit · até 12 s. Retire fontes externas. Os pinos selecionados serão alterados e restaurados."));
    if (id==87 || id==89)
        impact << i18n("Conecte saídas de linha a entradas de linha correspondentes 1:1, sem monitoramento. Use volume baixo e larguras iguais. Duas séries de pulsos a −40 dBFS.");
    else if (hasBeeps(id))
        impact << i18n("Comece com o volume baixo. O ajuste vale só para os bipes deste teste e mantém o volume do sistema.");
    else if (pcm && check->mode==Mode::Guided)
        impact << i18n("A captura usa o sinal que chega à entrada. Este teste não emite bipes.");
    else if (pcm) impact << i18n("Até 6 s · fluxo de silêncio ou negociação sem reprodução.");
    if (QList<int>{53,56,57,58}.contains(id)) impact << i18n("Lote 053, 056, 057 e 058 · larguras do PCM, 44,1 a 96 kHz, 16 a 32 bits.");
    if (id==30 || id==96 || id==28) impact << i18n("Direção temporária de saída nos pinos escolhidos.");
    if (id==29) impact << i18n("Entrada sem polarização.");
    if (routing && !nodes.isEmpty()) impact << i18n("Marque os conectores de referência na ordem dos canais dos PCMs. Confira cada contato.");
    if (id==42 || id==49 || id==81 || id==85) impact << i18n("Use sinais simultâneos contínuos de 400, 500, 600 Hz e assim por diante, um por entrada. Registre as frequências na ordem das entradas.");
    if (id==46) impact << i18n("Escolha dois jacks com a mesma origem para mutes complementares.");
    return {{"token",ticket(id)},{"probeBudget",probeBudget},{"id",id},{"name",check->name},{"criterion",check->criterion},
        {"beeps",hasBeeps(id)},
        {"reason",reason},{"manual",manualOnly(id)},{"pcm",pcm},{"pcms",pcms},{"capture",needsCapture(id)},
        {"impact",impact.join("\n")},{"optionalCapture",optionalCapture(id)},{"nodes",(needsHelper(id) && !recover) || routing?nodes:QStringList{}},
        {"guide",check->mode==Mode::Guided},{"pins",pins.join("\n")}};
}
void AnalysisController::setBeepLevel(int level)
{
    if (!liveLevel || abortTest || level < -60 || level > -20 || level==beepLevel()) return;
    liveLevel->store(level);
    Q_EMIT beepLevelChanged();
}
QVariantMap AnalysisController::beepPreview(int id,int outputs,int levelDb,int plays,int pauseSeconds) const
{
    if (!hasBeeps(id) || outputs<1 || outputs>probeBudget) return {};
    const Beeps beeps{levelDb,plays,pauseSeconds};
    const auto reason=beepProblem(id,outputs,beeps);
    if (!reason.isEmpty()) return {{"reason",reason}};
    return {{"seconds",(durationMs(id,outputs,beeps)+999)/1000}};
}
void AnalysisController::start(int id,QString token,QVariantList selected,QStringList nodes,QVariantMap widths,int rate,bool consent,
                               int levelDb,int plays,int pauseSeconds)
{
    const bool scoped=token==ticket(id,true);
    const auto info = scoped?reviewProfile(id):review(id);
    if (info.isEmpty() || token!=info["token"] || !info["reason"].toString().isEmpty() || applying ||
        testing() || refreshing() || manualOnly(id) || (info.value("capture").toBool() && !consent)) {
        notice = i18n("Ensaio bloqueado. Atualize a análise e revise a autorização.");
        Q_EMIT changed();
        return;
    }
    if (readingNow) {
        startAfterRead=[this,id,token,selected,nodes,widths,rate,consent,levelDb,plays,pauseSeconds]{
            start(id,token,selected,nodes,widths,rate,consent,levelDb,plays,pauseSeconds);
        };
        Q_EMIT changed();
        return;
    }
    Request req;
    req.id = id;
    req.beeps={levelDb,plays,pauseSeconds};
    for (auto it=widths.cbegin(); it!=widths.cend(); ++it) req.widths[it.key().toInt()] = it.value().toInt();
    req.rate = rate;
    req.capture = consent && (needsCapture(id) || optionalCapture(id) || id==30);
    req.nodes = nodes;
    if (id==30 && !scoped) for (auto &node : req.nodes) node+="=out";
    for (auto item : selected) {
        int i = item.toInt();
        if (i<0 || i>=current().pcms.size() || req.selected.contains(i)) return;
        if (current().pcms[i].capture && !req.capture) return;
        req.selected << i;
    }
    if (scoped) {
        if (!planner.accepts(id,req.selected,req.widths,nodes)) {
            notice=i18n("Seleção diferente do plano revisado. Revise os canais e as direções.");
            Q_EMIT changed();
            return;
        }
        req.route=planner.scope(id);
        req.wiring=planner.paths(id);
    }
    if (auto reason=probeLimit(current(),req); !reason.isEmpty()) { notice=reason; Q_EMIT changed(); return; }
    int outputs=0;
    for (int i : req.selected) if (!current().pcms[i].capture) outputs+=req.widths.value(i,2);
    ++generation; // The authorization is consumed by one launch.
    response.clear();
    testId = id;
    abortTest = false;
    notice.clear();
    remaining = needsHelper(id)?58:qMax(12,6+durationMs(id,outputs,req.beeps)/1000);
    if (hasBeeps(id)) {
        liveLevel=req.liveLevel=std::make_shared<std::atomic<int>>(levelDb);
        Q_EMIT beepLevelChanged();
    }
    clock.start(1000);
    lastBatch.clear();
    launch(req);
}
void AnalysisController::launch(Request req)
{
    tester.setFuture(QtConcurrent::run([h=current(),req,stop=&abortTest,runner=run]{
        QList<PcmFormat> formats;
        auto results=runner(h,req,*stop,&formats);
        tagResults(h,req,formats,results);
        return results;
    }));
    Q_EMIT changed();
}
bool AnalysisController::save(const QVariantList &batch)
{
    EvidenceStore store(current());
    store.history << batch;
    const bool saved=store.save();
    if (!saved) notice = i18n("Não foi possível salvar a evidência.");
    else display();
    Q_EMIT changed();
    return saved;
}
void AnalysisController::finished()
{
    auto results = tester.result();
    if (running) { finishStep(results); return; }
    const int id = testId;
    const auto *check = findCheck(id);
    testId = 0;
    if (liveLevel) {
        liveLevel.reset();
        Q_EMIT beepLevelChanged();
    }
    clock.stop();
    bool askNow = false;
    for (auto &value : results) {
        auto m = value.toMap();
        if (m["id"]!=id) continue;
        notice = m["answer"].toString().left(320);
        if (check && check->mode==Mode::Guided && m["state"]==Partial && !abortTest &&
            (m.contains("expected") || needsCapture(id))) {
            response = m;
            askNow = true;
            m.remove("expected");
            value = m;
            notice = i18n("Fluxos encerrados. Registre sua observação.");
        }
    }
    save(results);
    if (askNow) Q_EMIT ask(id,ticket(id));
    Q_EMIT refreshGraph();
    if (active) read();
}
void AnalysisController::answer(int id,QString token,QString text,bool skip,QString contacts)
{
    const auto *check = findCheck(id);
    if (testing() || index()<0 || !check || check->mode==Mode::Automatic) return;
    if (token!=ticket(id) && !(skip && token==ticket(id,true))) {
        notice = i18n("A placa ou a configuração mudou. Resposta descartada.");
        Q_EMIT changed();
        return;
    }
    if (!skip && text.trimmed().isEmpty()) return;
    auto m = response;
    if (skip || manualOnly(id)) {
        const int count = text.toInt();
        if (!skip && (count<1 || count>256)) return;
        m = observation(current(),id,skip?Skipped:Done,skip?Unknown:Physical,i18n("Relato manual"),
            skip?i18n("Pulado pela pessoa."):QString::number(count),QUuid::createUuid().toString());
        m["manual"] = !skip;
        if (!skip) m["count"]=count;
        notice = skip?i18n("Etapa pulada."):i18n("Observação registrada.");
    } else {
        if (m.value("id")!=id) return;
        m["measurement"] = m["answer"];
        auto expected = m.take("expected").toString();
        bool match = !expected.isEmpty() && expected==text.simplified().remove(' ');
        if (!m["targets"].toStringList().isEmpty()) m["answer"] = m["answer"].toString()+"\n"+m["targets"].toStringList().join(", ");
        notice = expected.isEmpty()?i18n("Relato registrado. Confira a medição."):
            i18n("Esperado %1 · observado %2 · %3",expected,text.left(100),match?i18n("Coincide"):i18n("Divergência ou dúvida"));
        m["answer"] = m["answer"].toString()+"\n"+notice+"\n"+text.left(1000);
        m["manual"] = true;
        bool sufficient = (id==21 || id==43) ? m["channels"].toInt()==2 :
            id==82 ? m["channels"].toInt()>=1 : id==84 ? m["channels"].toInt()>=2 : m["verified"].toInt()>0;
        if (match && sufficient) {
            if ((id==82 || id==81 || id==49) && !contacts.isEmpty()) {
                auto parts=contacts.left(1024).split(',',Qt::SkipEmptyParts);
                for (auto &part : parts) part=part.trimmed();
                if (parts.size()==m[id==82?"channels":"verified"].toInt() && !parts.contains("")) m["contacts"]=parts;
            }
            m["count"] = m["verified"];
            m["state"] = Done;
            m["proof"] = Physical;
        }
    }
    response.clear();
    save({m});
}
void AnalysisController::stop()
{
    startAfterRead={};
    abortTest=true;
    Q_EMIT changed();
}
void AnalysisController::exportFile(QUrl file,bool json)
{
    if (index()<0 || !file.isLocalFile()) return;
    QSaveFile out(file.toLocalFile());
    auto bytes = report.serialize(current(),json);
    notice = out.open(QIODevice::WriteOnly) && out.write(bytes)==bytes.size() && out.commit()
        ?i18n("Relatório exportado."):i18n("Não foi possível exportar.");
    Q_EMIT changed();
}
void AnalysisController::clear()
{
    if (testing() || index()<0) return;
    plugs={};
    EvidenceStore store(current());
    if (!store.clear()) {
        notice=i18n("Não foi possível apagar.");
        Q_EMIT changed();
        return;
    }
    ++generation;
    history.clear();
    lastBatch.clear();
    notice=i18n("Histórico apagado.");
    report = evaluate(current(),{},{});
    planner.update(current(),report,{});
    Q_EMIT retaskChanged();
    Q_EMIT changed();
}
}
