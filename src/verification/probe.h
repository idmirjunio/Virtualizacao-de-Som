#pragma once
#include "analysis/evidence.h"

namespace Kvirt {
struct Progress {
    int device;
    bool capture;
    int channels;
    qint64 first, last;
    bool running;
};
bool simultaneous(const QList<Progress> &flows, bool duplex, int minimum);
QStringList assignments(const Topology &topology, const QList<Progress> &flows);
struct Sample {
    State state = Failed;
    QString details, expected;
    int channels = 0;
    int verified = 0;
};
struct Request {
    int id = 0, rate = 48000;
    QMap<int,int> widths;
    QList<int> selected;
    QStringList nodes;
    bool capture = false;
};
Sample probe(const Hardware &, const Request &, std::atomic_bool &stop);
bool needsCapture(int id);
bool optionalCapture(int id);
bool manualOnly(int id);
int routeCount(const Topology &,const QList<Progress> &,const QStringList &jacks,int id);
bool needsHelper(int id);
bool helperAvailable();
QVariantList runSession(Hardware h, Request request, std::atomic_bool &stop);
}
