#include "controller.h"
#include <KLocalizedString>

namespace Kvirt {
double AnalysisController::batchProgress() const
{
    if (!running) return -1;
    const double fraction=running->stepClock.elapsed()/(1000.0*running->plan.seconds(testId));
    return (running->index+qMin(0.95,fraction))/running->plan.stages.size();
}

QVariantMap AnalysisController::previewBatch(bool capture, bool repeat, QString scopeKey) const
{
    const auto plan=planBatch(current(),history,planner,capture,repeat,scopeKey);
    return plan.preview(ticket(0,!scopeKey.isEmpty()),capture,repeat);
}

void AnalysisController::startBatch(QString token,bool capture,bool repeat,QString scopeKey)
{
    const auto plan=planBatch(current(),history,planner,capture,repeat,scopeKey);
    const auto preview=plan.preview(ticket(0,!scopeKey.isEmpty()),capture,repeat);
    if (testing() || refreshing() || applying || !plan.reason.isEmpty() || plan.stages.isEmpty() ||
        token!=preview.value("token").toString()) {
        notice=i18n("A revisão perdeu a validade. Atualize a análise e confira o lote.");
        Q_EMIT changed();
        return;
    }
    if (readingNow) {
        startAfterRead=[this,token,capture,repeat,scopeKey]{ startBatch(token,capture,repeat,scopeKey); };
        Q_EMIT changed();
        return;
    }
    ++generation;
    response.clear();
    notice.clear();
    lastBatch.clear();
    running.emplace();
    running->plan=plan;
    abortTest=false;
    nextStep();
}

void AnalysisController::nextStep()
{
    const auto &plan=running->plan;
    testId=plan.stages.at(running->index);
    auto req=testId==54 ? plan.discovery : testId==53 ? plan.negotiation : plan.flow;
    req.id=testId;
    remaining=qMax(12,plan.seconds(testId)*3+6);
    running->stepClock.start();
    clock.start(1000);
    launch(req);
}

void AnalysisController::finishStep(const QVariantList &records)
{
    clock.stop();
    auto &batch=*running;
    auto &plan=batch.plan;
    const auto value=records.value(0).toMap();
    const auto state=State(value.value("state",Failed).toInt());
    const int count=coveredChecks(testId);
    const bool saved=!records.isEmpty() && save(records);
    const auto name=stepName(testId);
    batch.details << name+" · "+states().value(state);
    if (state!=Done && !value.value("answer").toString().isEmpty())
        batch.details.last()+="\n"+value.value("answer").toString().section('\n',-1).left(240);
    if (!saved) {
        batch.failed+=count;
        batch.details << i18n("Não foi possível registrar o resultado. O lote foi interrompido.");
    } else if (state==Done) batch.completed+=count;
    else if (state==Partial) batch.partial+=count;
    else if (state==Blocked) batch.blocked+=count;
    else if (state!=Cancelled) batch.failed+=count;

    // A failed measurement need not stop independent tests. An unsafe session,
    // a cancelled step or a missing common format always stops the sequence.
    const bool cancelled=abortTest || state==Cancelled;
    bool proceed=saved && !cancelled && state!=Blocked;
    ++batch.index;
    if (proceed && testId==54 && plan.resolving) {
        // save() refreshed the same physical wiring with the newly observed PCMs.
        const auto key=planner.scope(30);
        auto next=planBatch(current(),history,planner,plan.negotiation.capture,plan.repeatAll,key);
        bool allowed=!key.isEmpty() && !next.resolving && next.reason.isEmpty();
        for (int index : next.negotiation.selected) allowed &= plan.negotiation.selected.contains(index);
        for (int id : next.stages) allowed &= id!=54 && plan.stages.contains(id);
        if (!allowed) {
            proceed=false;
            batch.details << i18n("O item 054 não identificou todos os PCMs da ligação. As etapas dependentes não foram iniciadas.");
        } else {
            next.stages.prepend(54);
            next.discovery=plan.discovery;
            plan=next;
        }
    }
    if (proceed && testId==53 && batch.index<plan.stages.size()) {
        plan.flow=storedFormats(current(),plan.negotiation,value);
        if (plan.flow.selected.isEmpty()) {
            proceed=false;
            batch.details << i18n("Sem formato compatível para todos os fluxos. Confira os formatos de cada PCM.");
        }
    }
    if (proceed && batch.index<plan.stages.size()) {
        nextStep();
        return;
    }
    if (!cancelled) batch.blocked+=plan.count(batch.index);
    QStringList summary;
    if (cancelled) summary << i18n("Lote cancelado");
    summary << i18np("%1 teste concluído","%1 testes concluídos",batch.completed);
    if (plan.reused) summary << i18np("%1 reaproveitado","%1 reaproveitados",plan.reused);
    if (batch.partial) summary << i18np("%1 parcial","%1 parciais",batch.partial);
    if (batch.blocked) summary << i18np("%1 bloqueado","%1 bloqueados",batch.blocked);
    if (batch.failed) summary << i18np("%1 falha","%1 falhas",batch.failed);
    lastBatch={{"summary",summary.join(" · ")},{"details",batch.details},{"cancelled",cancelled},
               {"scopeKey",plan.negotiation.route}};
    testId=0;
    running.reset();
    Q_EMIT changed();
    Q_EMIT refreshGraph();
    if (active) read();
}
}
