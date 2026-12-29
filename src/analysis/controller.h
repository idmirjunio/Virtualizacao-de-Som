#pragma once
#include "verification/probe.h"
#include <QFutureWatcher>
#include <QTimer>
#include <QUrl>

namespace Kvirt {
struct Scan {
    QList<Hardware> cards;
    int index = -1;
};

class AnalysisController final : public QObject {
    Q_OBJECT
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
    Q_PROPERTY(bool testing READ testing NOTIFY changed)
    Q_PROPERTY(QString sensors READ sensors NOTIFY changed)
    Q_PROPERTY(QString progress READ progress NOTIFY changed)
public:
    AnalysisController();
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
    bool testing() const { return testId>0; }
    QString sensors() const { return current().controls.filter("Jack").join('\n'); }
    QString progress() const;
    void update(Graph graph);
    void setApplying(bool value) { applying = value; }
    Q_INVOKABLE void activate(bool visible);
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void select(int index);
    Q_INVOKABLE QVariantMap review(int id) const;
    Q_INVOKABLE void start(int id,QString token,QVariantList selected,QStringList nodes,QVariantMap widths,int rate,bool consent);
    Q_INVOKABLE void answer(int id,QString token,QString text,bool skip);
    Q_INVOKABLE void stop();
    Q_INVOKABLE void exportFile(QUrl file,bool json);
    Q_INVOKABLE void clear();
Q_SIGNALS:
    void changed();
    void refreshGraph();
    void ask(int id,QString token);
private:
    void read();
    void display();
    void save(const QVariantList &batch);
    void finished();
    Hardware current() const { return scan.cards.value(scan.index); }
    Scan scan;
    Graph graph;
    Report report;
    QString wanted, notice;
    QSet<QString> inserted, detected;
    QFutureWatcher<Scan> reader;
    QFutureWatcher<QVariantList> tester;
    std::atomic_bool abortRead{false}, abortTest{false};
    bool active=false, queued=false, readingNow=false, applying=false;
    int testId=0, remaining=0;
    QTimer clock;
    QVariantMap response;
};
}
