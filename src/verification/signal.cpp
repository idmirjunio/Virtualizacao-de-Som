#include "signal.h"
#include <cmath>
#include <KLocalizedString>
#include <numbers>

namespace Kvirt {
SignalProbe::SignalProbe(int rate) : sampleRate(rate)
{
    for (int hz=400;hz<=1100;hz+=100)
        tones << Tone{2*std::cos(2*std::numbers::pi*hz/rate)};
}
void SignalProbe::sample(double value)
{
    peak = qMax(peak,std::abs(value));
    squares += value*value;
    if (onset<0 && std::abs(value)>0.002) onset = samples;
    ++samples;
    // Analyze a common one-second window after the sources have stabilized.
    if (samples<=sampleRate || samples>2*sampleRate) return;
    for (auto &tone : tones) {
        double next = value + tone.coefficient*tone.a - tone.b;
        tone.b = tone.a;
        tone.a = next;
    }
}
int SignalProbe::frequency() const
{
    if (samples<2*sampleRate || peak>=0.999) return 0;
    double best=0, runner=0;
    int hz=0;
    for (int i=0;i<tones.size();++i) {
        const auto &v = tones[i];
        double power = v.a*v.a+v.b*v.b-v.coefficient*v.a*v.b;
        if (power>best) { runner=best; best=power; hz=400+i*100; }
        else runner=qMax(runner,power);
    }
    // Require a dominant component, not just the loudest bin in silence.
    return best>runner*100 && 2*std::sqrt(best)/sampleRate>qMax(0.002,rms())?hz:0;
}
double SignalProbe::rms() const { return std::sqrt(squares/qMax(1,samples)); }

ReturnProbe::ReturnProbe(int rate,const QList<int> &pattern)
    : sampleRate(rate), order(pattern), windows(pattern.size()*2) {}

double ReturnProbe::Window::level() const { return std::sqrt(sum/qMax(1,count)); }

void ReturnProbe::sample(qint64 frame,double value)
{
    const double interval=spacing(order.size());
    const int pass = frame>=int(interval*sampleRate);
    const auto local = frame-pass*int(interval*sampleRate)-sampleRate/5;
    if (local<0) {
        noise = qMax(noise,std::abs(value));
        return;
    }
    const int slot = int(local/(sampleRate/4));
    if (slot>=order.size()) return;
    auto &w = windows[pass*order.size()+order[slot]];
    w.sum += value*value;
    ++w.count;
    w.clipped |= std::abs(value)>0.999;
    if (w.onset<0 && std::abs(value)>qMax(0.002,noise*5))
        w.onset = int(local%(sampleRate/4));
}

double ReturnProbe::delay(int channel,int pass) const
{
    if (channel<0 || channel>=order.size() || pass<0 || pass>1) return -1;
    const auto &w = windows[pass*order.size()+channel];
    if (w.onset<0 || w.onset>sampleRate/8 || w.clipped || w.count<sampleRate/4 || w.level()<=noise) return -1;
    return w.onset*1000.0/sampleRate;
}
QString ReturnProbe::describe(int channel) const
{
    const double first = delay(channel,0), second = delay(channel,1);
    if (first<0 || second<0) return i18n("Retorno inconclusivo. Confira o cabo, o nível e o ruído.");
    QStringList lines;
    lines << i18n("Retorno por limiar · %1 e %2 ms · variação de %3 ms em %4 s",first,second,second-first,spacing(order.size()));
    for (int i=0;i<order.size();++i) {
        if (i==channel) continue;
        const auto &other = windows[i];
        const double ratio = other.level()/windows[channel].level();
        if (other.clipped || !ratio || other.level()<=noise)
            lines << i18n("Saída %1 · sem relação mensurável",i+1);
        else lines << i18n("Saída %1 → entrada %2 · nível relativo %3 dB RMS",i+1,channel+1,20*std::log10(ratio));
    }
    return lines.join('\n');
}
}
