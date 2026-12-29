#pragma once
#include <QMap>
#include <QSet>
#include <QStringList>
#include <atomic>

namespace Kvirt {
struct Widget {
    QString id, type, caps, pin, direction, vref, color, eapd, amps, controls, pcm;
    QStringList sources;
    QList<bool> muted;
    int width = 0, selected = -1, stream = -1, offset = -1;
    bool digital = false, external = false, outMuted = false;
    bool mixer() const { return type=="Audio Mixer"; }
    bool pinNode() const { return type=="Pin Complex"; }
    bool has(const QString &flag) const { return caps.split(' ').contains(flag); }
};
struct Topology {
    QStringList codecs;
    QMap<QString, Widget> nodes;
    void parse(const QString &descriptor);
};
struct Route {
    bool capture = false, active = true;
    QString jack, converter;
    QStringList path;
    QMap<QString,QString> selections;
    int width = 0;
    QString description() const;
    bool compatible(const Route &other) const;
};
struct Solution {
    QList<Route> routes, best[2];
    int channels[2]{};
    bool truncated = false;
    QStringList conflicts, mirrors;
};
Solution solve(const Topology &, const std::atomic_bool *cancel = nullptr);
}
