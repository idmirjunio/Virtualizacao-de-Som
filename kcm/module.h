#pragma once
#include <KQuickConfigModule>
#include <QFutureWatcher>
#include <QTimer>
#include "client.h"
#include "analysis/controller.h"

class VirtualizacaoModule final : public KQuickConfigModule
{
    Q_OBJECT
    Q_PROPERTY(QObject *analysis READ analysis CONSTANT)
    Q_PROPERTY(QVariantList devices READ devices NOTIFY modelChanged)
    Q_PROPERTY(QVariantList cards READ cards NOTIFY modelChanged)
    Q_PROPERTY(QString notice READ notice NOTIFY statusChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY statusChanged)
    Q_PROPERTY(bool applying READ isApplying NOTIFY statusChanged)
    Q_PROPERTY(bool writable READ writable NOTIFY statusChanged)
    Q_PROPERTY(bool pending READ pending NOTIFY statusChanged)
public:
    VirtualizacaoModule(QObject *parent, const KPluginMetaData &meta);
    ~VirtualizacaoModule() override;
    QObject *analysis() { return controller; }
    QVariantList devices() const;
    QVariantList cards() const;
    QString notice() const { return m_notice; }
    bool busy() const { return watcher.isRunning(); }
    bool isApplying() const { return applying; }
    bool writable() const { return m_writable; }
    bool pending() const { return m_pending; }
    Q_INVOKABLE QString edit(QString uuid, QString name, bool mic, int channels, QStringList cards);
    Q_INVOKABLE void enable(QString uuid, bool active);
    Q_INVOKABLE void removeDevice(QString uuid);
    Q_INVOKABLE void retry();
    Q_INVOKABLE void restore();
    Q_INVOKABLE void refresh();
    void load() override;
    void save() override;
Q_SIGNALS:
    void modelChanged();
    void statusChanged();
private:
    void changed();
    void start(bool apply, bool confirmed = false);
    void finished();
    bool approve(const QString &message);
    Kvirt::AnalysisController *const controller = new Kvirt::AnalysisController;
    Kvirt::DeviceStore store;
    Kvirt::Revision saved;
    Kvirt::Devices draft;
    Kvirt::Graph graph;
    QFutureWatcher<Kvirt::Result> watcher;
    QFuture<Kvirt::Result> previousRead;
    QTimer timer;
    QString m_notice;
    bool m_writable = false, m_pending = false, applying = false, reload = false;
    bool retryAfterRead = false;
};
