#include "module.h"
#include <KLocalizedString>
#include <KPluginFactory>
#include <QMessageBox>
#include <QUuid>
#include <QtConcurrentRun>

K_PLUGIN_CLASS_WITH_JSON(VirtualizacaoModule,"kcm_virtualizacao.json")

VirtualizacaoModule::VirtualizacaoModule(QObject *parent, const KPluginMetaData &meta)
    : KQuickConfigModule(parent,meta)
{
    setButtons(Apply);
    controller->setParent(this);
    connect(controller,&Kvirt::AnalysisController::refreshGraph,this,&VirtualizacaoModule::refresh);
    connect(&watcher,&QFutureWatcher<Kvirt::Result>::finished,this,&VirtualizacaoModule::finished);
    connect(&timer,&QTimer::timeout,this,&VirtualizacaoModule::refresh);
    timer.start(5000);
}
VirtualizacaoModule::~VirtualizacaoModule()
{
    watcher.waitForFinished();
    if (previousRead.isValid()) previousRead.waitForFinished();
}

QVariantList VirtualizacaoModule::devices() const
{
    QVariantList rows;
    for (const auto &d : draft) {
        QStringList labels;
        for (const auto &key : d.cards)
            labels << (graph.cards.contains(key) ? graph.cards.value(key).name : key);
        rows << QVariantMap{{"uuid",d.uuid},{"name",d.name},{"mic",d.mic},{"channels",d.channels},
                            {"active",d.enabled},{"cards",d.cards},{"labels",labels.join(", ")},
                            {"status",!saved.devices.contains(d) ? i18n("Alteração não aplicada") : graph.status(d)}};
    }
    return rows;
}
QVariantList VirtualizacaoModule::cards() const
{
    QVariantList result;
    QSet<QString> missing;
    for (const auto &d : draft)
        for (const auto &key : d.cards)
            if (!graph.cards.contains(key)) missing.insert(key);
    for (const auto &card : graph.cards)
        result << QVariantMap{{"key",card.key},{"name",card.name},{"details",card.detail()},
                              {"conflict",card.conflict}};
    for (const auto &key : missing)
        result << QVariantMap{{"key",key},{"name",key},{"details",i18n("Desconectada")},{"conflict",false}};
    return result;
}

void VirtualizacaoModule::changed()
{
    setNeedsSave(draft!=saved.devices);
    Q_EMIT modelChanged();
}
QString VirtualizacaoModule::edit(QString uuid, QString name, bool mic, int channels, QStringList cards)
{
    if (!writable() || applying) return i18n("Aguarde o término da operação.");
    auto next = draft;
    auto d = std::find_if(next.begin(),next.end(),[&](const auto &v){ return v.uuid==uuid; });
    if (uuid.isEmpty()) {
        next.append(Kvirt::Device{QUuid::createUuid().toString(QUuid::WithoutBraces),{},mic,channels,true,{}});
        d = next.end()-1;
    } else if (d==next.end() || d->mic!=mic) return i18n("Dispositivo ou tipo inválido.");
    d->name = name.trimmed();
    d->channels = channels;
    d->cards = cards;
    auto error = Kvirt::validate(next);
    if (error.isEmpty()) {
        draft = next;
        changed();
    }
    return error;
}
void VirtualizacaoModule::enable(QString uuid, bool active)
{
    if (!writable() || applying) return;
    for (auto &d : draft) if (d.uuid==uuid) d.enabled = active;
    changed();
}
void VirtualizacaoModule::removeDevice(QString uuid)
{
    if (!writable() || applying) return;
    draft.removeIf([&](const auto &d){return d.uuid==uuid;});
    changed();
}
void VirtualizacaoModule::load()
{
    if (applying) { reload = true; return; }
    try {
        saved = store.read();
        draft = saved.devices;
        m_notice = Kvirt::environmentError();
        m_writable = m_notice.isEmpty();
        m_pending = false;
        changed();
        if (busy()) reload = true;
        else refresh();
    } catch (const QString &e) {
        m_writable = false;
        m_notice = e;
    }
    Q_EMIT statusChanged();
}
bool VirtualizacaoModule::approve(const QString &message)
{
    QMessageBox question(QMessageBox::Question,i18n("Aplicar mudanças de áudio?"),message,
                         QMessageBox::Yes | QMessageBox::Cancel);
    question.setTextFormat(Qt::PlainText);
    question.setDefaultButton(QMessageBox::Cancel);
    return question.exec()==QMessageBox::Yes;
}
void VirtualizacaoModule::save()
{
    if (controller->testing() || !writable() || applying || !needsSave()) return;
    timer.stop();
    QStringList changes;
    QSet<QString> before, after;
    for (const auto &d : saved.devices) if (d.enabled) before.unite(QSet<QString>(d.cards.begin(),d.cards.end()));
    for (const auto &d : draft) if (d.enabled) after.unite(QSet<QString>(d.cards.begin(),d.cards.end()));
    for (const auto &key : after-before)
        changes << i18n("Travar em Pro Áudio — %1",key);
    for (const auto &key : before-after)
        changes << i18n("Restaurar perfil anterior — %1",key);
    const auto plan = reconcile(draft,saved.devices,graph);
    for (const auto &node : plan.remove)
        changes << i18n("Remover ou recriar — %1",node.description);
    if (!graph.error.isEmpty() || (busy() && graph.nodes.isEmpty())) changes << i18n("O servidor está indisponível. Salvar para a próxima sessão?");
    if (!changes.isEmpty() && !approve(changes.join('\n')+i18n("\n\nAs conexões de áudio afetadas podem ser interrompidas."))) {
        timer.start();
        return;
    }
    try {
        saved = store.save(saved,draft);
        draft = saved.devices;
        changed();
        start(true,!plan.remove.isEmpty());
    } catch (const QString &e) {
        m_notice = e;
        Q_EMIT statusChanged();
    }
    timer.start();
}

void VirtualizacaoModule::start(bool apply, bool confirmed)
{
    if (watcher.isRunning()) previousRead = watcher.future();
    if (apply) retryAfterRead=false;
    applying = apply;
    controller->setApplying(apply);
    watcher.setFuture(QtConcurrent::run(Kvirt::inspect,saved,apply,confirmed));
    Q_EMIT statusChanged();
}
void VirtualizacaoModule::refresh()
{
    if (busy() || applying) return;
    if (writable()) start(false);
    else {
        watcher.setFuture(QtConcurrent::run([] {
            Kvirt::Result r;
            r.graph = Kvirt::readGraph();
            return r;
        }));
    }
}
void VirtualizacaoModule::finished()
{
    auto r = watcher.result();
    const bool retryRequested = retryAfterRead;
    retryAfterRead = false;
    applying = false;
    controller->setApplying(false);
    if (reload) { reload = false; load(); return; }
    const auto oldRows = devices();
    const auto oldCards = cards();
    graph = r.graph;
    controller->update(graph);
    if (!writable()) { Q_EMIT statusChanged(); return; }
    m_pending = r.pending;
    m_notice = r.pending && !saved.bytes.isEmpty() ? i18n("Salvo, aplicação pendente. %1",r.message) : r.message;
    Q_EMIT statusChanged();
    if (oldRows != devices() || oldCards != cards()) Q_EMIT modelChanged();
    if (retryRequested && m_pending) retry();
}
void VirtualizacaoModule::retry()
{
    if (controller->testing() || !writable() || applying || needsSave()) return;
    if (busy()) { retryAfterRead=true; return; }
    try {
        const auto delta = reconcile(saved.devices,store.pending(),graph);
        if (!delta.remove.isEmpty() && !approve(i18n("Recriar ou remover nós pode interromper conexões. Continuar?"))) return;
        start(true,!delta.remove.isEmpty());
    } catch (const QString &e) {
        m_notice=e;
        Q_EMIT statusChanged();
    }
}
void VirtualizacaoModule::restore()
{
    if (controller->testing() || !writable() || applying || needsSave()) return;
    try {
        draft = store.backup().devices;
        changed();
        m_notice = i18n("Revisão anterior carregada. Clique em Aplicar para restaurar.");
    } catch (const QString &e) { m_notice = e; }
    Q_EMIT statusChanged();
}
#include "module.moc"
