#pragma once
#include "analysis/retask.h"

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
int durationMs(int id,int outputs);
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
QStringList assignments(const Topology &topology, const QList<Progress> &flows);
struct PcmFormat {
    int index = -1, channels = 0, rate = 0;
    QString format;
    bool operator==(const PcmFormat &) const = default;
};
struct Sample {
    State state = Failed;
    QString details, expected = {};
    int channels = 0;
    int verified = 0;
    QList<PcmFormat> formats = {};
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
