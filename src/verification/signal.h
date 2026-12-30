#pragma once
#include <QList>
#include <QString>

namespace Kvirt {
// Streaming frequency and level measurements. No PCM buffer is retained.
class SignalProbe {
    struct Tone {
        double coefficient, a=0, b=0;
    };
    QList<Tone> tones;
    int sampleRate;
    int samples = 0;
    double squares = 0;
public:
    explicit SignalProbe(int rate);
    double peak = 0;
    int onset = -1;
    void sample(double value);
    int frequency() const;
    double rms() const;
};

// Two passes over the physical return cable. A 250 ms slot contains a
// 110 ms stimulus and a guard interval. Keep only level and onset statistics.
class ReturnProbe {
    struct Window {
        double sum = 0;
        int count = 0, onset = -1;
        bool clipped = false;
        double level() const;
    };
    int sampleRate;
    QList<int> order;
    QList<Window> windows;
    double noise = 0;
public:
    static double spacing(int channels) { return qMax(2.5,0.5+channels*0.25); }
    ReturnProbe(int rate,const QList<int> &pattern);
    void sample(qint64 frame,double value);
    double delay(int channel,int pass) const;
    QString describe(int channel) const;
};
}
