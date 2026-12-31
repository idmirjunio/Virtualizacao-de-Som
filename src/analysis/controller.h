#pragma once
#include "batch.h"
#include <QElapsedTimer>
#include <QFutureWatcher>
#include <QTimer>
#include <QUrl>
#include <functional>
#include <optional>

namespace Kvirt {
struct Scan {
    QList<Hardware> cards;
    int index = -1;
};

struct PlugCheck {
    QSet<QString> inserted, detected;
    void observe(const QStringList &before,const QStringList &after);
};

class AnalysisController final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantMap retask READ retask NOTIFY retaskChanged)
    Q_PROPERTY(QStringList cards READ cards NOTIFY changed)
    Q_PROPERTY(int index READ index NOTIFY changed)
    Q_PROPERTY(QStringList groups READ groups CONSTANT)
    Q_PROPERTY(QStringList modes READ modeLabels CONSTANT)
    Q_PROPERTY(QStringList states READ stateLabels CONSTANT)
    Q_PROPERTY(QVariantList checks READ checks NOTIFY changed)
    Q_PROPERTY(QVariantList metrics READ metrics NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(QString message READ message NOTIFY changed)
    Q_PROPERTY(bool pending READ pending NOTIFY changed)
    Q_PROPERTY(bool reading READ reading NOTIFY changed)
    Q_PROPERTY(bool refreshing READ refreshing NOTIFY changed)
    Q_PROPERTY(bool testing READ testing NOTIFY changed)
    Q_PROPERTY(bool beeping READ beeping NOTIFY changed)
    Q_PROPERTY(int beepLevel READ beepLevel WRITE setBeepLevel NOTIFY beepLevelChanged)
    Q_PROPERTY(QString progress READ progress NOTIFY changed)
    Q_PROPERTY(QVariantMap batch READ batch NOTIFY changed)
    Q_PROPERTY(QVariantMap batchResult READ batchResult NOTIFY changed)
    Q_PROPERTY(double batchProgress READ batchProgress NOTIFY changed)
public:
    using Runner=std::function<QVariantList(Hardware,Request,std::atomic_bool &,QList<PcmFormat> *)>;
    explicit AnalysisController(AlsaInventory source=AlsaInventory{}, Runner runner=runSession);
    ~AnalysisController() override;
    QStringList cards() const;
    int index() const { return scan.index; }
    QStringList groups() const { return groupNames(); }
    QStringList modeLabels() const { return modes(); }
    QStringList stateLabels() const { return states(); }
    QVariantList checks() const { return report.rows; }
    QVariantList metrics() const { return report.metrics; }
    QString status() const { return report.date.mid(11,8)+" · "+report.status; }
    QString message() const { return notice; }
    bool pending() const;
    bool reading() const { return readingNow; }
    bool refreshing() const { return foregroundRead; }
    bool testing() const { return startAfterRead || testId>0 || running.has_value(); }
    bool beeping() const { return bool(liveLevel); }
    int beepLevel() const { return liveLevel ? liveLevel->load() : Beeps{}.levelDb; }
    void setBeepLevel(int level);
    Q_INVOKABLE QVariantMap beepPreview(int id,int outputs,int levelDb,int plays,int pauseSeconds) const;
    QString progress() const;
    QVariantMap batch() const { return previewBatch(false,false,{}); }
    QVariantMap batchResult() const { return lastBatch; }
    double batchProgress() const;
    Q_INVOKABLE QVariantMap previewBatch(bool capture,bool repeat,QString scopeKey) const;
    Q_INVOKABLE void startBatch(QString token,bool capture,bool repeat,QString scopeKey);
    void update(Graph graph);
    void setApplying(bool value) { applying = value; }
    QVariantMap retask() const { return planner.view(); }
    Q_INVOKABLE void choose(int output,int input);
    Q_INVOKABLE void chooseVariant(int index);
    Q_INVOKABLE void moreVariants();
    Q_INVOKABLE QVariantMap reviewProfile(int id) const;
    Q_INVOKABLE void activate(bool visible);
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void select(int index);
    Q_INVOKABLE QVariantMap review(int id) const;
    Q_INVOKABLE void start(int id,QString token,QVariantList selected,QStringList nodes,QVariantMap widths,int rate,bool consent,
                           int levelDb=-40,int plays=1,int pauseSeconds=2);
    Q_INVOKABLE void answer(int id,QString token,QVariantList choices,bool skip,QVariantList contacts = {});
    Q_INVOKABLE void stop();
    Q_INVOKABLE void exportFile(QUrl file,bool json);
    Q_INVOKABLE void clear();
Q_SIGNALS:
    void changed();
    void beepLevelChanged();
    void retaskChanged();
    void refreshGraph();
    void ask(int id,QString token,QVariantMap form);
private:
    QString ticket(int id,bool scoped=false) const;
    void invalidate();
    void read(bool foreground=false);
    void display();
    bool save(const QVariantList &batch);
    void launch(Request req);
    void nextStep();
    void finishStep(const QVariantList &records);
    void finished();
    Hardware current() const { return scan.cards.value(scan.index); }
    AlsaInventory inventory;
    Runner run;
    struct BatchRun {
        BatchPlan plan;
        int index=0, completed=0, partial=0, failed=0, blocked=0;
        QElapsedTimer stepClock;
        QStringList details;
    };
    std::optional<BatchRun> running;
    QVariantList history;
    QVariantMap lastBatch;
    Scan scan;
    Graph graph;
    Report report;
    Retask planner;
    quint64 generation=0, planGeneration=0;
    QString wanted, notice;
    bool disconnected=false;
    PlugCheck plugs;
    std::shared_ptr<std::atomic<int>> liveLevel;
    QFutureWatcher<Scan> reader;
    std::function<void()> startAfterRead;
    QFutureWatcher<QVariantList> tester;
    std::atomic_bool abortRead{false}, abortTest{false};
    bool active=false, queued=false, readingNow=false, foregroundRead=false, applying=false;
    int testId=0, remaining=0;
    QTimer clock;
    QVariantMap response;
};
}
