#pragma once
#include "analysis/retask.h"
#include <atomic>
#include <memory>

namespace Kvirt {
// Resource budget for a single simultaneous probe, independent of the card's capabilities.
constexpr int probeBudget=256;
struct PcmBlock {
    QByteArray bytes;
    int stride=0, shift=0;
    static constexpr int frames=256;
    bool resize(int channels,int sampleBytes,int significantBits);
    void put(int index,qint16 value);
    double get(int index) const;
};
struct Beeps {
    int levelDb=-40, plays=1, pauseSeconds=2;
    bool operator==(const Beeps &) const = default;
};
bool hasBeeps(int id);
bool isolatedBeeps(int id);
int durationMs(int id,int outputs,Beeps beeps={});
QString beepProblem(int id,int outputs,Beeps beeps);

// Playback uses the submitted PCM frame index, including across short writes.
class BeepSequence {
public:
    BeepSequence(int id,int rate,int outputs, Beeps options);
    void setLevel(qint64 frame,int levelDb);
    qint16 sample(qint64 frame,int position) const;
private:
    double amplitude(qint64 frame) const;
    int rate, plays, period, level;
    bool isolated;
    qint64 changeFrame=0;
    double from, target;
};
struct Request;
QString probeLimit(const Hardware &,const Request &);
struct Progress {
    int device;
    bool capture;
    int channels;
    qint64 first, last;
    bool running;
};
bool simultaneous(const QList<Progress> &flows, bool duplex, int minimum);
PcmMap observedPcms(const Topology &,const Progress &);
QStringList assignments(const Topology &topology, const QList<Progress> &flows);
struct PcmFormat {
    int index = -1, channels = 0, rate = 0;
    QString format;
    bool operator==(const PcmFormat &) const = default;
};
struct Sample {
    State state = Failed;
    QString details;
    QVariantList expected = {};
    int channels = 0;
    int verified = 0;
    QList<PcmFormat> formats = {};
    PcmMap bindings = {};
};
struct Request {
    int id = 0, rate = 48000;
    QMap<int,int> widths;
    QList<int> selected;
    QStringList nodes;
    QString route;
    Wiring wiring;
    bool capture = false;
    QMap<int,QString> formats;
    bool batch = false;
    Beeps beeps;
    std::shared_ptr<std::atomic<int>> liveLevel;
};
Sample probe(const Hardware &, const Request &, std::atomic_bool &stop);
bool routeObserved(const Topology &,const QList<Progress> &,const Wiring &);
bool validatePins(const Hardware &h,const QStringList &spec,bool consent);
bool needsCapture(int id);
bool optionalCapture(int id);
bool manualOnly(int id);
int routeCount(const Topology &,const QList<Progress> &,const QStringList &jacks,int id);
bool needsHelper(int id);
bool helperAvailable();
QVariantList runSession(Hardware h, Request request, std::atomic_bool &stop, QList<PcmFormat> *negotiated = nullptr);
}
