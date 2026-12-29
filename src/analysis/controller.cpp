#include "controller.h"
#include "verification/restore.h"
#include <KLocalizedString>
#include <QFile>
#include <QSaveFile>
#include <QUuid>
#include <QtConcurrentRun>

namespace Kvirt {
AnalysisController::AnalysisController()
{
    connect(&reader,&QFutureWatcher<Scan>::finished,this,[this]{
        readingNow = false;
        if (queued) { queued=false; read(); return; }
        if (!abortRead) {
            const auto before = current();
            scan = reader.result();
            if (before.token!=current().token) {
                inserted.clear();
                detected.clear();
            } else {
                for (auto line : current().controls.filter("Jack")) {
                    const auto sensor = line.section(" = ",0,0);
                    if (line.endsWith(" = 1") && before.controls.contains(sensor+" = 0")) inserted << sensor;
                    if (line.endsWith(" = 0") && before.controls.contains(sensor+" = 1") && inserted.remove(sensor))
                        detected << sensor;
                }
            }
            if (wanted!=current().token) notice.clear();
            wanted = current().token;
            display();
        }
        Q_EMIT changed();
    });
    connect(&tester,&QFutureWatcher<QVariantList>::finished,this,&AnalysisController::finished);
    connect(&clock,&QTimer::timeout,this,[this]{
        if (--remaining<=0) stop();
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
    return i18n("%1 · %2 · até %3 s · %4",current().name,catalog()[testId-1].name,qMax(remaining,0),
        abortTest?i18n("Encerrando"):i18n("Mantenha o volume baixo e aguarde."));
}
void AnalysisController::activate(bool visible)
{
    active = visible;
    if (visible) refresh();
}
void AnalysisController::refresh()
{
    if (!testing()) { read(); Q_EMIT refreshGraph(); }
}
void AnalysisController::select(int i)
{
    if (i<0 || i>=scan.cards.size() || testing() || wanted==scan.cards[i].token) return;
    wanted = scan.cards[i].token;
    scan.index = -1;
    report = {};
    notice.clear();
    read();
}
void AnalysisController::update(Graph value)
{
    graph = std::move(value);
    if (testing()) {
        const auto card = current().session;
        if (!card.key.isEmpty() && (graph.cards.value(card.key).current!=card.current ||
            graph.cards.value(card.key).sessionId!=card.sessionId || graph.cards.value(card.key).conflict)) stop();
    } else if (active) read();
}
void AnalysisController::read()
{
    if (testing()) return;
    if (readingNow) {
        queued = abortRead = true;
        return;
    }
    readingNow = true;
    abortRead = false;
    reader.setFuture(QtConcurrent::run([g=graph,key=wanted,stop=&abortRead] {
        Scan result;
        AlsaInventory inv;
        result.cards = inv.cards(g);
        for (int i=0;i<result.cards.size();++i)
            if (key.isEmpty() || result.cards[i].token==key) { result.index=i; break; }
        if (result.index<0 && !result.cards.isEmpty()) result.index=0;
        if (result.index>=0) inv.inspect(result.cards[result.index],stop);
        return result;
    }));
    Q_EMIT changed();
}
void AnalysisController::display()
{
    if (index()<0) { report={}; return; }
    auto h = current();
    EvidenceStore store(h);
    report = evaluate(h,store.history,store.profiles);
    if (!store.error.isEmpty()) notice = store.error;
    auto map = report.rows[61].toMap();
    if (!h.session.current.isEmpty() && map["state"]==Done && store.profiles.value(h.session.current)!=map["answer"]) {
        store.profiles[h.session.current] = map["answer"];
        if (!store.save()) notice = i18n("Não foi possível salvar o mapa do perfil.");
    }
}
QVariantMap AnalysisController::review(int id) const
{
    if (index()<0 || id<1 || id>108 || catalog()[id-1].mode==Mode::Automatic) return {};
    const auto h = current();
    const bool recover = id==99 && pending();
    QVariantList pcms;
    QStringList nodes;
    const bool duplex = id==50 || id==87 || id==89;
    const bool pcm = !manualOnly(id) && (!needsHelper(id) || id==28 || id==29 || id==46);
    for (int i=0;i<h.pcms.size();++i) {
        const auto &p = h.pcms[i];
        if (!duplex && !optionalCapture(id) && needsCapture(id)!=p.capture) continue;
        pcms << QVariantMap{{"index",i},{"name",p.label()},{"capture",p.capture}};
    }
    for (const auto &w : h.topology.nodes)
        if (!w.digital && (w.external || ((id==44 || id==45) && w.type=="Audio Output"))) nodes << w.id;
    const bool routing = QList<int>{41,47,48,79,80,83,84,86}.contains(id);
    QString reason = h.block;
    if (pending() && !recover) reason = i18n("Restauração pendente.");
    else if (needsHelper(id) && !helperAvailable()) reason = i18n("Requer o auxiliar HDA opcional instalado.");
    else if (!manualOnly(id) && h.busy) reason = i18n("Em uso · %1",h.usage.join(", "));
    else if (pcm && pcms.isEmpty()) reason = i18n("Nenhum PCM desta direção.");
    if (QList<int>{95,98,99}.contains(id) && !recover) reason = i18n("Etapa automática de um lote com mudança temporária.");
    const auto &check = catalog()[id-1];
    QStringList impact;
    if (needsHelper(id)) impact << (recover?i18n("Conferir o registro e restaurar os valores pendentes."):
        i18n("Inclui 095, 096, 098 e 099. Polkit · até 12 s. Retire fontes externas. Os pinos selecionados serão alterados e restaurados."));
    if (id==87 || id==89)
        impact << i18n("Até 6 s. Conecte saídas de linha a entradas de linha correspondentes 1:1, sem monitoramento. Use volume baixo e larguras iguais. Duas séries de pulsos a −40 dBFS.");
    else if (pcm) impact << (check.mode==Mode::Guided?
        i18n("Até 4 s · S16_LE. Use volume baixo. Os bipes, quando presentes, têm pico próximo de −40 dBFS."):
        i18n("Até 6 s · fluxo de silêncio ou negociação sem reprodução."));
    if (QList<int>{53,56,57,58}.contains(id)) impact << i18n("Lote 053, 056, 057 e 058 · 1 a 8 canais, 44,1 a 96 kHz, 16 a 32 bits.");
    if (id==20) impact << i18n("Insira o plugue, aguarde uma atualização, retire-o e aguarde outra. Sem sensor, registre a conferência manual.");
    if (id==30 || id==96 || id==28) impact << i18n("Direção temporária de saída nos pinos escolhidos.");
    if (id==29) impact << i18n("Entrada sem polarização.");
    if (routing && !nodes.isEmpty()) impact << i18n("Marque os conectores de referência na ordem dos canais dos PCMs. Confira cada contato.");
    if (id==42 || id==49 || id==81 || id==85) impact << i18n("Use sinais simultâneos contínuos de 400, 500, 600 Hz e assim por diante, um por entrada. Registre as frequências na ordem das entradas.");
    if (id==46) impact << i18n("Escolha dois jacks com a mesma origem para mutes complementares.");
    return {{"token",id==20?h.token:h.token+h.config},{"id",id},{"name",check.name},{"criterion",check.criterion},
        {"reason",reason},{"manual",manualOnly(id)},{"pcm",pcm},{"pcms",pcms},{"capture",needsCapture(id)},
        {"impact",impact.join("\n")},{"optionalCapture",optionalCapture(id)},{"nodes",(needsHelper(id) && !recover) || routing?nodes:QStringList{}},
        {"guide",check.mode==Mode::Guided},{"pins",manualOnly(id)?report.rows[15].toMap()["answer"].toString():QString()}};
}
void AnalysisController::start(int id,QString token,QVariantList selected,QStringList nodes,QVariantMap widths,int rate,bool consent)
{
    const auto info = review(id);
    if (info.isEmpty() || token!=info["token"] || !info["reason"].toString().isEmpty() || applying ||
        testing() || readingNow || manualOnly(id) || (needsCapture(id) && !consent)) {
        notice = i18n("Ensaio bloqueado. Atualize a análise e revise a autorização.");
        Q_EMIT changed();
        return;
    }
    Request req;
    req.id = id;
    for (auto it=widths.cbegin(); it!=widths.cend(); ++it) req.widths[it.key().toInt()] = it.value().toInt();
    req.rate = rate;
    req.capture = consent && (needsCapture(id) || optionalCapture(id));
    req.nodes = nodes;
    for (auto item : selected) {
        int i = item.toInt();
        if (i<0 || i>=current().pcms.size() || req.selected.contains(i)) return;
        if (current().pcms[i].capture && !req.capture) return;
        req.selected << i;
    }
    response.clear();
    testId = id;
    abortTest = false;
    notice.clear();
    remaining = needsHelper(id)?58:12;
    clock.start(1000);
    tester.setFuture(QtConcurrent::run([h=current(),req,stop=&abortTest]{return runSession(h,req,*stop);}));
    Q_EMIT changed();
}
void AnalysisController::save(const QVariantList &batch)
{
    EvidenceStore store(current());
    store.history << batch;
    if (!store.save()) notice = i18n("Não foi possível salvar a evidência.");
    else display();
    Q_EMIT changed();
}
void AnalysisController::finished()
{
    auto results = tester.result();
    const int id = testId;
    testId = 0;
    clock.stop();
    bool askNow = false;
    for (auto &value : results) {
        auto m = value.toMap();
        if (m["id"]!=id) continue;
        notice = m["answer"].toString().left(320);
        if (catalog()[id-1].mode==Mode::Guided && m["state"]==Partial && !abortTest &&
            (m.contains("expected") || needsCapture(id))) {
            response = m;
            askNow = true;
            m.remove("expected");
            value = m;
            notice = i18n("Fluxos encerrados. Registre sua observação.");
        }
    }
    save(results);
    if (askNow) Q_EMIT ask(id,current().token+current().config);
    Q_EMIT refreshGraph();
    if (active) read();
}
void AnalysisController::answer(int id,QString token,QString text,bool skip)
{
    if (testing() || id<1 || id>108 || index()<0) return;
    if (token!=(id==20?current().token:current().token+current().config)) {
        notice = i18n("A placa ou a configuração mudou. Resposta descartada.");
        Q_EMIT changed();
        return;
    }
    if (catalog()[id-1].mode==Mode::Automatic || (!skip && text.trimmed().isEmpty())) return;
    auto m = response;
    if (skip || manualOnly(id)) {
        m = observation(current(),id,skip?Skipped:Partial,Unknown,i18n("Relato manual"),
            skip?i18n("Pulado pela pessoa."):text.left(1000),QUuid::createUuid().toString());
        m["manual"] = !skip;
        if (!skip && id==20 && !detected.isEmpty()) {
            m["measurement"] = i18n("Inserção e remoção no mesmo sensor · %1",QStringList(detected.values()).join(", "));
            m["answer"] = m["measurement"].toString()+"\n"+text.left(1000);
            m["proof"] = Observed;
            m["state"] = Done;
            m["source"] = "ALSA";
            detected.clear();
        }
        if (!skip && id==15) {
            bool ok;
            int count = text.toInt(&ok);
            if (ok && count>0 && count<=256) { m["count"]=count; m["proof"]=Physical; m["state"]=Done; }
        }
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
            (id==82 || id==84) ? m["channels"].toInt()>=2 : m["verified"].toInt()>0;
        if (match && sufficient) {
            m["count"] = m["verified"];
            m["state"] = Done;
            m["proof"] = Physical;
        }
    }
    response.clear();
    save({m});
}
void AnalysisController::stop() { abortTest = true; Q_EMIT changed(); }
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
    inserted.clear();
    detected.clear();
    EvidenceStore store(current());
    notice = store.clear()?i18n("Histórico apagado."):i18n("Não foi possível apagar.");
    report = evaluate(current(),{},{});
    Q_EMIT changed();
}
}
