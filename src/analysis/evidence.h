#pragma once
#include "catalog.h"
#include "inventory.h"
#include <QVariant>

namespace Kvirt {
enum State { Waiting, Running, Done, Partial, Skipped, Inapplicable, Blocked, Cancelled, Failed, Stale };
enum Proof { Unknown, Declared, Estimated, Observed, Physical };
QStringList states();
QStringList modes();
QString timestamp();
struct Report {
    QVariantList rows, metrics;
    QString status, date;
    QVariantMap row(int id) const;
    QByteArray serialize(const Hardware &h, bool json) const;
};
QVariantMap observation(const Hardware &h, int id, State state, Proof proof, QString source, QString text, QString session);
Report evaluate(const Hardware &h, const QVariantList &history, const QVariantMap &profiles,
                const QSet<QString> &detected = {});
class EvidenceStore {
public:
    explicit EvidenceStore(const Hardware &h);
    QVariantList history;
    QVariantMap profiles;
    QString path, error;
    bool save();
    bool clear();
};
}
