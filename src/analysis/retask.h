#pragma once
#include "evidence.h"
#include "pcmmap.h"

namespace Kvirt {
enum class Validity { Unknown, Pending, Verified, Incompatible, Stale };
QString validityName(Validity state);

// Logical positions are a proposal. A physical contact requires separate evidence.
struct Arrangement {
    QString label, origin;
    QStringList positions;
    int channels = 0;
    bool mirror = false, separate = false;
    QString pcm, interface;
};
struct Cable {
    Route route;
    int first = 0, count = 0;
    QString pcm, origin;
    Validity validity = Validity::Pending;
};
using Wiring = QList<Cable>;
class Retask {
public:
    void reset();
    void update(const Hardware &h,const Report &report,const QVariantList &history);
    void choose(int output,int input);
    void variant(int index);
    void more();
    QVariantMap view() const { return data; }
    QString scope(int check) const;
    Wiring paths(int check) const;
    QStringList pins(int check) const;
    const Wiring &wiring() const;
    bool accepts(int id,const QList<int> &selected,const QMap<int,int> &widths,const QStringList &nodes) const;
    QVariantMap defaults(int id) const;
private:
    void generate();
    void render();
    void layouts();
    int direction(int id) const;
    Hardware hw;
    Report report;
    PcmMap measured;
    QVariantList history;
    QList<Arrangement> choices[2];
    int chosen[2]{};
    QList<Wiring> variants;
    int current = 0;
    QList<Route> candidates;
    // DFS cursor retained between pages, one index per connector.
    QList<int> cursor;
    Wiring partial;
    QSet<QString> seen;
    QVariantMap data;
    QString keys[2];
};
}
