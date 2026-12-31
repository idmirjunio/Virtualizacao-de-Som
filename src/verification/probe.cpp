#include "probe.h"
#include "signal.h"
#include <alsa/asoundlib.h>
#include <KLocalizedString>
#include <QElapsedTimer>
#include <QRandomGenerator>
#include <QThread>
#include <cmath>
#include <memory>
#include <numbers>
#include <optional>
#include <vector>

namespace Kvirt {
bool PcmBlock::resize(int channels,int sampleBytes,int significantBits)
{
    if (channels<1 || channels>probeBudget || sampleBytes<2 || sampleBytes>4 ||
        significantBits<16 || significantBits>sampleBytes*8) return false;
    stride=sampleBytes;
    shift=significantBits-16;
    bytes.fill(0,qsizetype(frames)*channels*stride);
    return true;
}
void PcmBlock::put(int index,qint16 value)
{
    quint32 encoded=quint32(value)<<shift;
    auto *start=bytes.data()+index*stride;
    for (int b=0;b<stride;++b) start[b]=char(encoded>>(8*b));
}
double PcmBlock::get(int index) const
{
    auto *start=bytes.constData()+index*stride;
    quint32 encoded=0;
    for (int b=0;b<stride;++b) encoded|=quint32(quint8(start[b]))<<(8*b);
    return qint16(encoded>>shift)/32768.0;
}
bool isolatedBeeps(int id)
{
    return id==21 || id==43 || id==79 || id==80 || id==82;
}
namespace {
constexpr int leadMs=200, tailMs=500, pulseMs=110, isolatedMs=300, countedMs=180;
int sequenceMs(int id,int outputs)
{
    return (outputs-1)*(isolatedBeeps(id)?isolatedMs:countedMs)+pulseMs;
}
double peakFor(int db)
{
    return 32768.0*std::pow(10.0,db/20.0);
}
}

bool hasBeeps(int id)
{
    const auto *check = findCheck(id);
    return check && check->mode==Mode::Guided && !needsCapture(id) && !manualOnly(id);
}

int durationMs(int id,int outputs,Beeps beeps)
{
    if (outputs<0 || outputs>probeBudget || beeps.plays<1 || beeps.plays>10 ||
        beeps.pauseSeconds<1 || beeps.pauseSeconds>5) return 0;
    if (id==87 || id==89) return 100+qMax(2500,500+outputs*250)*2;
    if (id==88) return 6000;
    if (id==54) return 1600;
    const auto *check = findCheck(id);
    if (!check || check->mode==Mode::Automatic || manualOnly(id)) return 0;
    if (check->mode!=Mode::Guided) return 1600;
    const int minimum=qMax(3400,leadMs+tailMs+outputs*isolatedMs);
    if (beeps.plays==1 || !outputs || !hasBeeps(id)) return minimum;
    return qMax(minimum,leadMs+tailMs+beeps.plays*sequenceMs(id,outputs)
        +(beeps.plays-1)*beeps.pauseSeconds*1000);
}

QString beepProblem(int id,int outputs,Beeps beeps)
{
    if (!hasBeeps(id) && beeps!=Beeps{}) return i18n("Este teste não permite ajustar os bipes.");
    if (beeps.levelDb < -60 || beeps.levelDb > -20) return i18n("Escolha um nível entre −60 e −20 dBFS.");
    if (beeps.plays<1 || beeps.plays>10 || beeps.pauseSeconds<1 || beeps.pauseSeconds>5)
        return i18n("Escolha de 1 a 10 execuções e uma pausa de 1 a 5 segundos.");
    if (outputs<0 || outputs>probeBudget) return i18n("Teste indisponível · limite de canais excedido.");
    const auto duration=durationMs(id,outputs,beeps);
    if (needsHelper(id) && duration>9500)
        return i18n("O auxiliar permite até 9,5 s de áudio. Reduza as repetições, a pausa ou os canais.");
    if (beeps.plays>1 && duration>120000)
        return i18n("A sequência excede 120 s. Reduza as repetições, a pausa ou os canais.");
    return {};
}

BeepSequence::BeepSequence(int id,int hz,int outputs,Beeps options)
    : rate(hz), plays(options.plays),
      period(qint64(sequenceMs(id,outputs)+1000*options.pauseSeconds)*hz/1000),
      level(qBound(-60,options.levelDb,-20)), isolated(isolatedBeeps(id)),
      from(peakFor(level)), target(from) {}

double BeepSequence::amplitude(qint64 frame) const
{
    const auto elapsed=frame-changeFrame;
    const int ramp=rate/100;
    return elapsed>=ramp ? target : from+(target-from)*elapsed/ramp;
}

void BeepSequence::setLevel(qint64 frame,int db)
{
    db=qBound(-60,db,-20);
    if (level==db) return;
    from=amplitude(frame);
    changeFrame=frame;
    level=db;
    target=peakFor(db);
}

qint16 BeepSequence::sample(qint64 frame,int position) const
{
    const auto elapsed=frame-rate*leadMs/1000;
    if (elapsed<0 || elapsed>=qint64(period)*plays) return 0;
    // Reset the same channel pattern and oscillator phase on every pass.
    const int local=elapsed%period;
    const int slot=rate*(isolated?isolatedMs:countedMs)/1000;
    if (isolated ? local/slot!=position : local/slot>position) return 0;
    const int x=local%slot;
    const int end=rate*pulseMs/1000;
    if (x>=end) return 0;
    const double envelope=qMin(1.0,double(qMin(x,end-x))/(rate/100));
    return qint16(amplitude(frame)*envelope*std::sin(2*std::numbers::pi*(440+position*12)*x/rate));
}
QString probeLimit(const Hardware &h,const Request &req)
{
    int channels[2]{};
    for (int i : req.selected) {
        if (i<0 || i>=h.pcms.size()) return i18n("PCM inválido.");
        int n=req.widths.value(i,2);
        if (n<1 || n>probeBudget-channels[h.pcms[i].capture])
            return i18n("Teste indisponível · a sonda admite até %1 canais por direção em uma única sessão.",probeBudget);
        channels[h.pcms[i].capture]+=n;
    }
    if ((req.id==42 || req.id==49 || req.id==85) && channels[1]>8)
        return i18n("Teste indisponível · o detector identifica oito frequências distintas por vez.");
    if (req.liveLevel && !hasBeeps(req.id)) return i18n("Este teste não permite ajustar os bipes.");
    return beepProblem(req.id,channels[0],req.beeps);
}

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

PcmMap observedPcms(const Topology &t,const Progress &flow)
{
    PcmMap result;
    if (!simultaneous({flow},false,1)) return result;
    // Only a unique stream anchored by a codec Device entry can identify a PCM.
    for (const auto &b : bindings(t,{flow}))
        result[b.converter]={b.device,b.stream,b.offset,b.width,flow.channels,flow.capture};
    return result;
}

QStringList assignments(const Topology &t,const QList<Progress> &flows)
{
    QStringList result;
    for (const auto &w : bindings(t,flows))
        result << i18n("%1 · PCM %2 · fluxo %3 · canais %4–%5",w.converter,w.device,w.stream,w.offset,w.offset+w.width-1);
    return result;
}

bool routeObserved(const Topology &t,const QList<Progress> &flows,const Wiring &expected)
{
    if (expected.isEmpty()) return false;
    const auto observed=bindings(t,flows);
    const auto graph=solve(t);
    if (graph.truncated || observed.isEmpty()) return false;
    for (const auto &c : expected) {
        const auto &r=c.route;
        int matches=0;
        for (const auto &live : graph.routes) {
            if (!live.active || live.capture!=r.capture) continue;
            // A second source at the same destination is a mix, not independent evidence.
            if (r.capture?live.converter!=r.converter:live.jack!=r.jack) continue;
            if (live.path!=r.path || live.width<c.count) return false;
            ++matches;
        }
        if (matches!=1) return false;
        const auto correct=[&](const Binding &b) {
            return b.converter==r.converter && b.firstChannel==c.first && b.width>=c.count &&
                (c.pcm.isEmpty() || QString::number(b.device)==c.pcm);
        };
        if (std::count_if(observed.cbegin(),observed.cend(),correct)!=1) return false;
    }
    return true;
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
constexpr snd_pcm_format_t pcmFormats[] {
    SND_PCM_FORMAT_S16_LE,SND_PCM_FORMAT_S32_LE,SND_PCM_FORMAT_S24_LE,SND_PCM_FORMAT_S24_3LE
};

// Validate the entire selection before opening even the first device.
QString selectionProblem(const Hardware &h,const Request &req,bool negotiation,Mode mode)
{
    if (req.batch && req.id!=54 && (mode!=Mode::Authorized || needsHelper(req.id)))
        return i18n("Esta etapa exige uma revisão individual.");
    QSet<QPair<int,bool>> seen;
    bool input=false,output=false;
    for (int index : req.selected) {
        const auto &p=h.pcms[index]; // probeLimit already checked bounds.
        if (p.capture && !req.capture) return i18n("Captura não autorizada.");
        if (p.status!="closed") return i18n("PCM ocupado. Tente de novo quando estiver livre.");
        if (!req.batch) continue;
        if (!req.widths.contains(index) || seen.contains({p.device,p.capture}))
            return i18n("Seleção de PCMs ou canais inválida.");
        seen.insert({p.device,p.capture});
        (p.capture?input:output)=true;
        if (!negotiation && req.id!=54 && std::none_of(std::begin(pcmFormats),std::end(pcmFormats),[&](auto f){
            return req.formats.value(index)==QLatin1String(snd_pcm_format_name(f));
        })) return i18n("Formato não negociado para o PCM selecionado.");
    }
    if (req.batch && req.id==50 && !(input && output)) return i18n("Selecione os dois sentidos necessários.");
    if (req.batch && (req.id==55 || req.id==59) && seen.size()<2) return i18n("São necessários dois fluxos distintos.");
    return {};
}

struct Stream {
    snd_pcm_t *handle = nullptr;
    int channels = 0, rate = 0, device = 0, base = 0;
    bool capture = false;
    qint64 frames = 0;
    PcmBlock block;
    std::optional<BeepSequence> beeps;
    QList<SignalProbe> meters;
    QList<ReturnProbe> returns;
    ~Stream() { if (handle) { snd_pcm_drop(handle); snd_pcm_close(handle); } }
    int channelRange(unsigned &minimum,unsigned &maximum) const
    {
        snd_pcm_hw_params_t *params;
        snd_pcm_hw_params_alloca(&params);
        int code=snd_pcm_hw_params_any(handle,params);
        if (code<0) return code;
        code=snd_pcm_hw_params_get_channels_min(params,&minimum);
        return code<0?code:snd_pcm_hw_params_get_channels_max(params,&maximum);
    }
    int configure(int width, int hz, snd_pcm_format_t format, QString &description)
    {
        if (!block.resize(width,snd_pcm_format_physical_width(format)/8,snd_pcm_format_width(format))) return -EOVERFLOW;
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
    int transfer(const QList<int> &pattern, int levelDb, bool loopback)
    {
        block.bytes.fill(0);
        if (beeps) {
            beeps->setLevel(frames,levelDb);
            for (int frame=0;frame<PcmBlock::frames;++frame)
                for (int c=0;c<channels;++c) {
                    const auto sample=beeps->sample(frames+frame,pattern[c+base]);
                    if (sample) block.put(frame*channels+c,sample);
                }
        } else if (!capture && loopback) {
            // The two line-return stimuli retain their fixed calibration and timing.
            for (int frame=0;frame<PcmBlock::frames;++frame) {
                const double t = double(frames+frame)/rate;
                for (int c=0;c<channels;++c) {
                    int pos = pattern[c+base];
                    const double x=t-(t>=ReturnProbe::spacing(channels)?ReturnProbe::spacing(channels):0)-0.20-pos*0.25;
                    if (x<0 || x>=0.11) continue;
                    const double ramp = qMin(1.0,qMin(x,0.11-x)/0.01);
                    block.put(frame*channels+c,qint16(320*ramp*sin(6.283185307*(440+pos*12)*t)));
                }
            }
        }
        auto count = capture?snd_pcm_readi(handle,block.bytes.data(),PcmBlock::frames):snd_pcm_writei(handle,block.bytes.constData(),PcmBlock::frames);
        if (count==-EAGAIN) return 0;
        if (count<0) return int(count);
        if (capture) {
            for (int frame=0;frame<count;++frame) for (int c=0;c<channels;++c) {
                const double v = block.get(frame*channels+c);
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
    if (code==-ENODEV || code==-ENOENT || code==-ENXIO) return {Blocked,i18n("Placa ou PCM desconectado.")};
    if (code==-EACCES || code==-EPERM) return {Blocked,i18n("Acesso ALSA recusado.")};
    if (code==-EBUSY) return {Blocked,i18n("PCM ocupado. Tente de novo quando estiver livre.")};
    if (code==-EINVAL || code==-EOPNOTSUPP) return {Partial,i18n("Combinação recusada pelo driver.")};
    return {Failed,i18n("Fluxo interrompido · %1",QString::fromLocal8Bit(snd_strerror(code)))};
}
}

Sample probe(const Hardware &h, const Request &req, std::atomic_bool &stop)
{
    const auto *check = findCheck(req.id);
    const bool discovery=req.id==54 && req.batch && req.selected.size()==1;
    if (!check || (check->mode==Mode::Automatic && !discovery) || manualOnly(req.id))
        return {Blocked,i18n("Esta verificação não admite um ensaio de áudio.")};
    if (req.selected.isEmpty() || !QList<int>{44100,48000,96000}.contains(req.rate))
        return {Blocked,i18n("Selecione os PCMs e o formato.")};
    if (auto limit=probeLimit(h,req); !limit.isEmpty()) return {Blocked,limit};
    const bool negotiation = QList<int>{53,56,57,58}.contains(req.id);
    if (auto error=selectionProblem(h,req,negotiation,check->mode); !error.isEmpty()) return {Blocked,error};
    const bool duplex = req.id==50 || req.id==89 || req.id==87;
    const bool guided = check->mode==Mode::Guided;
    std::vector<std::unique_ptr<Stream>> streams;
    QList<PcmFormat> formats;
    QStringList details;
    int outputs = 0;
    bool complete=true;
    for (auto index : req.selected) {
        if (stop) return {Cancelled,i18n("Cancelado")};
        const auto &p = h.pcms[index];
        // Capability discovery closes this handle before opening the next one.
        // Only flow tests retain the handles to check concurrent operation.
        auto stream=std::make_unique<Stream>();
        auto &s=*stream;
        s.device = p.device;
        s.capture = p.capture;
        s.base = outputs;
        auto name = QString("hw:%1,%2,%3").arg(h.index).arg(p.device).arg(p.sub).toLatin1();
        int code = snd_pcm_open(&s.handle,name,p.capture?SND_PCM_STREAM_CAPTURE:SND_PCM_STREAM_PLAYBACK,
            SND_PCM_NONBLOCK|SND_PCM_NO_AUTO_RESAMPLE|SND_PCM_NO_AUTO_CHANNELS|SND_PCM_NO_AUTO_FORMAT|SND_PCM_NO_SOFTVOL);
        if (code>=0) {
            bool valid = false;
            for (auto &device : AlsaInventory().cards({})) valid |= h.sameDevice(device);
            if (!valid) return {Blocked,i18n("Placa substituída ou desconectada.")};
        }
        QString tuple;
        int wanted=req.widths.value(index,2);
        unsigned minWidth=1,maxWidth=0;
        if (code>=0) code=s.channelRange(minWidth,maxWidth);
        if (code<0 || minWidth>probeBudget) {
            const auto error=code<0?failure(code):Sample{Blocked,i18n("Teste indisponível · largura mínima do PCM acima do limite da sonda.")};
            if (!req.batch || !negotiation || (code<0 && error.state!=Partial)) return error;
            details << p.label()+" · "+error.details;
            complete=false;
            continue;
        }
        if (discovery && unsigned(wanted)>maxWidth) wanted=int(maxWidth);
        if (negotiation) {
            QSet<int> widths{1,2,4,6,8,9,16,32,64,int(minWidth),int(qMin(maxWidth,unsigned(probeBudget))),wanted};
            bool accepted=false;
            auto ordered=widths.values();
            std::sort(ordered.begin(),ordered.end());
            for (int width : ordered) if (width>0 && unsigned(width)>=minWidth && unsigned(width)<=maxWidth)
                for (int rate : {48000,44100,96000})
                for (auto format : pcmFormats) {
                    if (stop) return {Cancelled,details.join("\n")};
                    code = s.configure(width,rate,format,tuple);
                    if (code>=0) {
                        details << tuple;
                        formats << PcmFormat{index,width,rate,QString::fromLatin1(snd_pcm_format_name(format))};
                        accepted |= req.batch?(req.route.isEmpty() || width==wanted):(width==wanted && rate==req.rate);
                        if ((code=snd_pcm_hw_free(s.handle))<0) return failure(code);
                    } else if (code!=-EINVAL && code!=-EOPNOTSUPP) return failure(code);
                }
            complete &= accepted;
            if (!accepted) details << p.label()+" · "+i18n("Nenhuma combinação compatível foi comprovada.");
            continue;
        }
        code=-EINVAL;
        for (auto format : pcmFormats) {
            if (stop) return {Cancelled,i18n("Cancelado")};
            if (req.batch && !discovery && req.formats.value(index)!=QLatin1String(snd_pcm_format_name(format))) continue;
            code=s.configure(wanted,req.rate,format,tuple);
            if (code>=0) formats << PcmFormat{index,wanted,req.rate,QString::fromLatin1(snd_pcm_format_name(format))};
            if (code!=-EINVAL && code!=-EOPNOTSUPP) break;
        }
        if (code<0) return failure(code);
        if (!s.capture) outputs+=s.channels;
        details << tuple;
        streams.push_back(std::move(stream));
    }
    if (stop) return {Cancelled,i18n("Cancelado")};
    if (negotiation) return {complete?Done:Partial,details.join("\n"),{},0,0,std::move(formats)};
    bool hasInput = std::any_of(streams.begin(),streams.end(),[](const auto &s){return s->capture;});
    if ((duplex && !outputs) || (needsCapture(req.id) && !hasInput)) return {Blocked,i18n("Selecione os dois sentidos necessários.")};
    if (guided && !needsCapture(req.id) && !outputs) return {Blocked,i18n("Confira o número de saídas.")};
    const bool loopback = req.id==87 || req.id==89;
    const bool isolated = isolatedBeeps(req.id) || loopback;
    QList<int> order;
    QVariantList expected;
    if (guided) {
        for (int i=0;i<outputs;++i) order << i;
        std::shuffle(order.begin(),order.end(),*QRandomGenerator::global());
        for (int i=0;i<outputs;++i) expected << (1+(isolated?order[i]:order.indexOf(i)));
    }
    QList<int> pattern(order.size());
    for (int i=0;i<order.size();++i) pattern[order[i]]=i;
    const int duration=durationMs(req.id,outputs,req.beeps);
    if (hasBeeps(req.id)) {
        for (auto &s : streams) if (!s->capture) s->beeps.emplace(req.id,req.rate,outputs,req.beeps);
        details << i18n("Bipes · nível inicial %1 dBFS · %2 ms",req.beeps.levelDb,duration);
        details << (req.beeps.plays==1 ? i18n("Uma execução.") :
            i18n("%1 execuções com pausas de %2 s.",req.beeps.plays,req.beeps.pauseSeconds));
    }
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
        if (stop) return {Cancelled,i18n("Cancelado")};
        progress << Progress{s->device,s->capture,s->channels,-1,-1,false};
        if (s->capture) {
            int code = snd_pcm_start(s->handle);
            if (code<0) return failure(code);
        }
    }
    QElapsedTimer clock;
    clock.start();
    bool sampled = false;
    Topology t;
    while (clock.elapsed()<duration) {
        if (stop) return {Cancelled,i18n("Fluxos encerrados.")};
        bool idle = true;
        const int level=req.liveLevel ? req.liveLevel->load(std::memory_order_relaxed) : req.beeps.levelDb;
        for (auto &s : streams) {
            int code = s->transfer(pattern,level,loopback);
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
    QVariantList frequencies;
    QSet<int> distinctTones;
    int inputs = 0;
    for (int i=0;i<progress.size();++i) {
        auto &p = progress[i];
        auto &s = *streams[i];
        p.last = s.position();
        p.running = p.first>=0 && p.last>=0 && p.last-p.first>qint64(duration-500)*req.rate/1000;
        details << i18n("PCM %1 · avanço de %2 quadros",s.device,p.last-p.first);
        if (s.capture) {
            inputs += s.channels;
            for (int c=0;c<s.channels;++c) {
                const auto &meter = s.meters[c];
                details << i18n("Canal %1 · pico %2 · RMS %3",c+1,meter.peak,meter.rms());
                if (const int hz=meter.frequency()) { frequencies << hz; distinctTones << hz; }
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
    if (discovery) {
        auto map=observedPcms(t,progress.first());
        return {map.isEmpty()?Partial:Done,details.join("\n"),{},outputs,0,{},map};
    }
    if (req.id==59) details << i18n("Diferença de avanço nos extremos · %1 quadros. Sincronismo não comprovado.",
        (progress.last().last-progress.last().first)-(progress.first().last-progress.first().first));
    if (guided && !req.wiring.isEmpty() && !routeObserved(t,progress,req.wiring))
        return {Partial,details.join("\n")+i18n("\nRota ativa divergente ou não identificada. A resposta não comprovaria esta ligação.")};
    auto observed = assignments(t,progress);
    details << observed;
    if (req.id==12 && observed.size()<2) return {Partial,details.join("\n")+i18n("\nAtribuições insuficientes ou repetidas.")};
    details << i18n("%1 ms sem xrun detectado.",duration);
    int verified = routeCount(t,progress,req.nodes,req.id);
    if (req.id==83 && req.wiring.size()>=2) {
        QVariantList byJack;
        for (auto &c : req.wiring) {
            if (c.first<0 || c.count<1 || c.first+c.count>outputs) return {Partial,details.join("\n")};
            for (int ch=0;ch<c.count;++ch) byJack << expected[c.first+ch];
        }
        if (byJack.size()>outputs) { expected=byJack; verified=outputs; }
    }
    if (QList<int>{42,49,81,85}.contains(req.id)) {
        if (distinctTones.size()==inputs && (inputs>1 || req.id==81)) {
            expected = frequencies;
            if (req.id!=42 || observed.size()==inputs) verified = inputs;
        } else details << i18n("Sinais ausentes, repetidos ou sem frequência dominante.");
    }
    if (loopback || req.id==59) return {Partial,details.join("\n")};
    return {guided?Partial:Done,details.join("\n"),expected,outputs,verified,std::move(formats)};
}
}
