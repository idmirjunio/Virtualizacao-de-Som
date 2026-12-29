#include "probe.h"
#include "signal.h"
#include <alsa/asoundlib.h>
#include <KLocalizedString>
#include <QElapsedTimer>
#include <QRandomGenerator>
#include <QThread>
#include <cmath>
#include <memory>
#include <vector>

namespace Kvirt {
bool simultaneous(const QList<Progress> &flows, bool duplex, int minimum)
{
    QSet<QPair<int,bool>> seen;
    bool in = false, out = false;
    for (const auto &p : flows) {
        if (!p.running || p.channels<1 || p.last<=p.first || seen.contains({p.device,p.capture})) return false;
        seen.insert({p.device,p.capture});
        (p.capture?in:out) = true;
    }
    return flows.size()>=minimum && (!duplex || (in && out));
}

struct Binding {
    QString converter;
    int device, stream, offset, width, firstChannel;
};
static QList<Binding> bindings(const Topology &t,const QList<Progress> &flows)
{
    QList<Binding> observed;
    QSet<QString> occupied;
    for (const auto &w : t.nodes) {
        if (w.stream<=0 || w.digital || w.offset<0 || w.width<1) continue;
        const bool input = w.type=="Audio Input";
        if (!input && w.type!="Audio Output") continue;
        QString key = w.id.section('/',0,0)+"/"+QString::number(input)+"/"+QString::number(w.stream);
        QSet<QString> devices;
        for (const auto &other : t.nodes) {
            if (w.type==other.type && other.stream==w.stream && other.id.section('/',0,0)==w.id.section('/',0,0)
                && !other.pcm.isEmpty()) devices << other.pcm;
        }
        if (devices.size()!=1) continue;
        int base = 0;
        for (const auto &f : flows) {
            int firstChannel = base+w.offset;
            if (f.capture==input) base+=f.channels;
            if (f.capture!=input || QString::number(f.device)!=*devices.cbegin() || w.width+w.offset>f.channels
                || !f.running || f.last<=f.first) continue;
            for (int i=w.offset;i<w.offset+w.width;++i) {
                auto channel = key+"/"+QString::number(i);
                if (occupied.contains(channel)) return {};
                occupied << channel;
            }
            observed << Binding{w.id,f.device,w.stream,w.offset,w.width,firstChannel};
        }
    }
    return observed;
}

QStringList assignments(const Topology &t,const QList<Progress> &flows)
{
    QStringList result;
    for (const auto &w : bindings(t,flows))
        result << i18n("%1 · PCM %2 · fluxo %3 · canais %4–%5",w.converter,w.device,w.stream,w.offset,w.offset+w.width-1);
    return result;
}

int routeCount(const Topology &t,const QList<Progress> &flows,const QStringList &jacks,int id)
{
    if (id!=41 && id!=47 && id!=48) return 0;
    const auto observed = bindings(t,flows);
    const auto routes = solve(t);
    if (observed.isEmpty() || routes.truncated || jacks.isEmpty()) return 0;
    QSet<QString> distinct;
    int channels = 0;
    for (auto &p : flows) if (!p.capture) channels+=p.channels;
    if (channels<2 || channels!=jacks.size()*(id==47?1:2)) return 0;
    for (const auto &jack : jacks) {
        QStringList active;
        for (const auto &a : routes.routes)
            if (a.jack==jack && a.active && !a.capture && (a.width==2 || id==47))
                active << a.converter;
        if (active.size()!=1 || distinct.contains(active[0])) return 0;
        const auto count = std::count_if(observed.cbegin(),observed.cend(),[&](const Binding &b) {
            return b.converter==active[0] && b.width==(id==47?1:2) && b.firstChannel==distinct.size()*b.width;
        });
        if (count!=1) return 0;
        distinct.insert(active[0]);
    }
    return distinct.size();
}

namespace {
struct Stream {
    snd_pcm_t *handle = nullptr;
    int channels = 0, rate = 0, device = 0, base = 0;
    bool capture = false;
    qint64 frames = 0;
    QList<SignalProbe> meters;
    QList<ReturnProbe> returns;
    ~Stream() { if (handle) { snd_pcm_drop(handle); snd_pcm_close(handle); } }
    int configure(int width, int hz, snd_pcm_format_t format, QString &description)
    {
        snd_pcm_hw_params_t *p;
        snd_pcm_hw_params_alloca(&p);
        int code;
        if ((code=snd_pcm_hw_params_any(handle,p))<0 ||
            (code=snd_pcm_hw_params_set_access(handle,p,SND_PCM_ACCESS_RW_INTERLEAVED))<0 ||
            (code=snd_pcm_hw_params_set_format(handle,p,format))<0 ||
            (code=snd_pcm_hw_params_set_channels(handle,p,width))<0 ||
            (code=snd_pcm_hw_params_set_rate(handle,p,hz,0))<0) return code;
        unsigned usec = 80000, period = 10000;
        if ((code=snd_pcm_hw_params_set_buffer_time_near(handle,p,&usec,nullptr))<0 ||
            (code=snd_pcm_hw_params_set_period_time_near(handle,p,&period,nullptr))<0 ||
            (code=snd_pcm_hw_params(handle,p))<0) return code;
        channels = width;
        rate = hz;
        if (capture) meters = QList<SignalProbe>(width,SignalProbe(hz));
        description = i18n("PCM %1 · %2 · %3 canais · %4 Hz · %5 · %6/%7 bits",device,
            capture?i18n("Captura"):i18n("Reprodução"),width,hz,QString::fromLatin1(snd_pcm_format_name(format)),
            snd_pcm_hw_params_get_sbits(p),snd_pcm_format_physical_width(format));
        return 0;
    }
    qint64 position()
    {
        snd_pcm_sframes_t delay;
        if (snd_pcm_state(handle)!=SND_PCM_STATE_RUNNING || snd_pcm_delay(handle,&delay)<0) return -1;
        return frames+(capture?delay:-delay);
    }
    int transfer(const QList<int> &pattern, bool isolated, bool loopback)
    {
        short buffer[256*8]{};
        if (!capture && !pattern.isEmpty()) {
            for (int frame=0;frame<256;++frame) {
                const double t = double(frames+frame)/rate;
                for (int c=0;c<channels;++c) {
                    int pos = pattern.indexOf(c+base);
                    double phase = loopback ? t-(t>=ReturnProbe::interval?ReturnProbe::interval:0)-0.20-pos*0.25 :
                        t-0.20-(isolated?pos*0.30:0.0);
                    if (phase<0 || phase>=(isolated?0.16:0.18*(pos+1))) continue;
                    const double x = fmod(phase,0.18);
                    if (x>=0.11) continue;
                    const double ramp = qMin(1.0,qMin(x,0.11-x)/0.01);
                    buffer[frame*channels+c] = short(320*ramp*sin(6.283185307*(440+pos*70)*t));
                }
            }
        }
        auto count = capture?snd_pcm_readi(handle,buffer,256):snd_pcm_writei(handle,buffer,256);
        if (count==-EAGAIN) return 0;
        if (count<0) return int(count);
        if (capture) {
            for (int frame=0;frame<count;++frame) for (int c=0;c<channels;++c) {
                const double v = buffer[frame*channels+c]/32768.0;
                if (loopback) returns[c].sample(frames+frame,v);
                meters[c].sample(v);
            }
        }
        frames+=count;
        return int(count);
    }
};
Sample failure(int code)
{
    if (code==-EACCES || code==-EPERM) return {Blocked,i18n("Acesso ALSA recusado.")};
    if (code==-EBUSY) return {Blocked,i18n("PCM ocupado. Tente de novo quando estiver livre.")};
    if (code==-EINVAL) return {Partial,i18n("Combinação recusada pelo driver.")};
    return {Failed,i18n("Fluxo interrompido · %1",QString::fromLocal8Bit(snd_strerror(code)))};
}
}

Sample probe(const Hardware &h, const Request &req, std::atomic_bool &stop)
{
    if (req.selected.isEmpty() || req.id<1 || req.id>108 || !QList<int>{44100,48000,96000}.contains(req.rate))
        return {Blocked,i18n("Selecione os PCMs e o formato.")};
    const bool negotiation = QList<int>{53,56,57,58}.contains(req.id);
    const bool duplex = req.id==50 || req.id==89 || req.id==87;
    const bool guided = catalog()[req.id-1].mode==Mode::Guided;
    std::vector<std::unique_ptr<Stream>> streams;
    QStringList details;
    int outputs = 0;
    for (auto index : req.selected) {
        if (stop) return {Cancelled,i18n("Cancelado")};
        if (index<0 || index>=h.pcms.size()) return {Blocked,i18n("PCM inválido.")};
        const auto &p = h.pcms[index];
        if (p.capture && !req.capture) return {Blocked,i18n("Captura não autorizada.")};
        if (p.status!="closed") return failure(-EBUSY);
        auto &s = *streams.emplace_back(std::make_unique<Stream>());
        s.device = p.device;
        s.capture = p.capture;
        s.base = outputs;
        auto name = QString("hw:%1,%2,%3").arg(h.index).arg(p.device).arg(p.sub).toLatin1();
        int code = snd_pcm_open(&s.handle,name,p.capture?SND_PCM_STREAM_CAPTURE:SND_PCM_STREAM_PLAYBACK,
            SND_PCM_NONBLOCK|SND_PCM_NO_AUTO_RESAMPLE|SND_PCM_NO_AUTO_CHANNELS|SND_PCM_NO_AUTO_FORMAT|SND_PCM_NO_SOFTVOL);
        if (code<0) return failure(code);
        bool valid = false;
        for (auto &device : AlsaInventory().cards({})) valid |= h.sameDevice(device);
        if (!valid) return {Blocked,i18n("Placa substituída ou desconectada.")};
        QString tuple;
        if (negotiation) {
            for (int width : {1,2,4,6,8}) for (int rate : {44100,48000,96000})
                for (auto format : {SND_PCM_FORMAT_S16_LE,SND_PCM_FORMAT_S24_3LE,SND_PCM_FORMAT_S24_LE,SND_PCM_FORMAT_S32_LE}) {
                    if (stop) return {Cancelled,details.join("\n")};
                    code = s.configure(width,rate,format,tuple);
                    if (code>=0) {
                        details << tuple;
                        snd_pcm_hw_free(s.handle);
                    } else if (code!=-EINVAL) return failure(code);
                }
            continue;
        }
        const int width = req.widths.value(index,2);
        if (width<1 || width>8) return failure(-EINVAL);
        code = s.configure(width,req.rate,SND_PCM_FORMAT_S16_LE,tuple);
        if (code<0) return failure(code);
        if (!s.capture) outputs+=s.channels;
        details << tuple;
    }
    if (negotiation) return details.isEmpty()?failure(-EINVAL):Sample{Done,details.join("\n")};
    bool hasInput = std::any_of(streams.begin(),streams.end(),[](const auto &s){return s->capture;});
    if ((duplex && !outputs) || (needsCapture(req.id) && !hasInput)) return {Blocked,i18n("Selecione os dois sentidos necessários.")};
    if (outputs>8 || (guided && !needsCapture(req.id) && !outputs)) return {Blocked,i18n("Confira o número de saídas.")};
    const bool isolated = QList<int>{21,43,79,80,82,87,89}.contains(req.id);
    QList<int> order;
    QStringList expected;
    if (guided) {
        for (int i=0;i<outputs;++i) order << i;
        std::shuffle(order.begin(),order.end(),*QRandomGenerator::global());
        for (int i=0;i<outputs;++i) expected << QString::number(1+(isolated?order[i]:order.indexOf(i)));
    }
    const bool loopback = req.id==87 || req.id==89;
    if (loopback) {
        if (streams.size()!=2) return {Blocked,i18n("Escolha um PCM de reprodução e um de captura para o retorno.")};
        for (auto &s : streams) if (s->capture) {
            if (s->channels!=outputs) return {Blocked,i18n("Use a mesma largura nos dois sentidos.")};
            s->returns = QList<ReturnProbe>(outputs,ReturnProbe(req.rate,order));
        }
        details << i18n("Retorno de linha 1:1. Limiar de 0,002 ou cinco vezes o pico de fundo. Atraso inclui buffers de software.");
    }
    QList<Progress> progress;
    for (auto &s : streams) {
        progress << Progress{s->device,s->capture,s->channels,-1,-1,false};
        if (s->capture) {
            int code = snd_pcm_start(s->handle);
            if (code<0) return failure(code);
        }
    }
    QElapsedTimer clock;
    clock.start();
    int duration = req.id==88?6000:loopback?5100:guided?3400:1600;
    bool sampled = false;
    Topology t;
    while (clock.elapsed()<duration) {
        if (stop) return {Cancelled,i18n("Fluxos encerrados.")};
        bool idle = true;
        for (auto &s : streams) {
            int code = s->transfer(order,isolated,loopback);
            if (code<0) return failure(code);
            idle &= code==0;
        }
        if (!sampled && clock.elapsed()>350) {
            sampled = true;
            for (int i=0;i<progress.size();++i) progress[i].first = streams[i]->position();
            const auto path = QString("/proc/asound/card%1/codec#").arg(h.index);
            QSet<QString> slotsRead;
            for (const auto &w : h.topology.nodes) {
                auto slot = w.id.section('/',0,0);
                if (!slotsRead.contains(slot)) t.parse(readText(path+slot));
                slotsRead << slot;
            }
        }
        if (idle) QThread::msleep(1);
    }
    QStringList frequencies;
    int inputs = 0;
    for (int i=0;i<progress.size();++i) {
        auto &p = progress[i];
        auto &s = *streams[i];
        p.last = s.position();
        p.running = p.first>=0 && p.last>=0 && p.last-p.first>(duration-500)*req.rate/1000;
        details << i18n("PCM %1 · avanço de %2 quadros",s.device,p.last-p.first);
        if (s.capture) {
            inputs += s.channels;
            for (int c=0;c<s.channels;++c) {
                const auto &meter = s.meters[c];
                details << i18n("Canal %1 · pico %2 · RMS %3",c+1,meter.peak,meter.rms());
                if (meter.frequency()) frequencies << QString::number(meter.frequency());
                if (loopback) {
                    const auto &path = s.returns[c];
                    details << path.describe(c);
                    if (c && path.delay(c,0)>=0 && s.returns[0].delay(0,0)>=0)
                        details << i18n("Diferença para a entrada 1 · %1 ms",path.delay(c,0)-s.returns[0].delay(0,0));
                }
            }
        }
    }
    if (!simultaneous(progress,duplex,QList<int>{55,59}.contains(req.id)?2:1))
        return {Partial,details.join("\n")+i18n("\nSem avanço conjunto comprovado.")};
    if (req.id==59) details << i18n("Diferença de avanço nos extremos · %1 quadros. Sincronismo não comprovado.",
        (progress.last().last-progress.last().first)-(progress.first().last-progress.first().first));
    auto observed = assignments(t,progress);
    details << observed;
    if (req.id==12 && observed.size()<2) return {Partial,details.join("\n")+i18n("\nAtribuições insuficientes ou repetidas.")};
    details << i18n("%1 ms sem xrun detectado.",duration);
    int verified = routeCount(t,progress,req.nodes,req.id);
    if (QList<int>{42,49,81,85}.contains(req.id)) {
        if (frequencies.size()==inputs && !frequencies.removeDuplicates() && (inputs>1 || req.id==81)) {
            expected = frequencies;
            if (req.id!=42 || observed.size()==inputs) verified = inputs;
        } else details << i18n("Sinais ausentes, repetidos ou sem frequência dominante.");
    }
    if (loopback || req.id==59) return {Partial,details.join("\n")};
    return {guided?Partial:Done,details.join("\n"),expected.join(","),outputs,verified};
}
}
