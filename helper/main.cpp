// Privileged, one-shot HDA service. No file names, verbs or values supplied by the client.
#include "analysis/inventory.h"
#include "verification/restore.h"
#include "verification/probe.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLockFile>
#include <QSaveFile>
#include <poll.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <csignal>
using namespace Kvirt;

static volatile sig_atomic_t interrupted;
static void cancel(int) { interrupted = 1; }

static int verb(int fd, int nid, unsigned code, unsigned payload)
{
    // Linux sound/hda_hwdep.h ABI
    struct Request { quint32 command, result; };
    Request v{(unsigned(nid)<<24)|(code<<8)|payload,0};
    if (ioctl(fd,_IOWR('H',0x11,Request),&v)<0 || v.result>255) return -1;
    return int(v.result);
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc,argv);
    if (geteuid()!=0 || argc!=5) return 1;
    const auto args = app.arguments();
    const QString action = args[1], token = args[2], target = args[3];
    if (!QStringList{"out","in","map","gain","mute","split","recover"}.contains(action)) return 1;
    Hardware h;
    AlsaInventory inventory;
    for (auto device : inventory.cards({}))
        if (!device.ambiguous && device.token==token) h = device;
    if (h.index<0 || !h.bus.startsWith("PCI")) return 2;
    QLockFile lock("/run/kvirt-hda-"+h.key+".lock");
    if (!lock.tryLock()) return 2;
    inventory.inspect(h);
    if (h.busy || h.topology.nodes.isEmpty() || h.pcms.isEmpty() || h.topology.codecs.size()!=1 || h.solution.truncated) return 2;
    const auto path = journal(h.key);
    const bool recovery = action=="recover";
    if (QFile::exists(path)!=recovery) return 3;
    bool ok;
    auto slot = h.topology.nodes.firstKey().section('/',0,0).toInt(&ok);
    if (!ok || slot<0 || slot>15) return 2;
    QFile hw(QString("/dev/snd/hwC%1D%2").arg(h.index).arg(slot));
    int version = 0;
    if (!hw.open(QIODevice::ReadWrite|QIODevice::Unbuffered)
        || ioctl(hw.handle(),_IOR('H',0x10,int),&version)<0 || version!=0x10000) return 2;
    const int fd = hw.handle();
    auto identity = [&] {
        for (const auto &other : inventory.cards({})) if (h.sameDevice(other)) return true;
        return false;
    };
    auto read = [&](const Change &c) {
        return c.field==Field::Direction?verb(fd,c.nid,0xf07,0):
            verb(fd,c.nid,0xb00,c.field==Field::Left?0xa000:0x8000);
    };
    RestoreGuard guard{identity,read,[&](const Change &c,int value) {
        if (c.field==Field::Direction) return verb(fd,c.nid,0x707,value)>=0;
        return verb(fd,c.nid,0x300,(c.field==Field::Left?0xa000:0x9000)|value)>=0;
    },[&](const RestoreGuard::Plan &changes) {
        QJsonArray list;
        for (auto c : changes) list.append(QJsonArray{c.nid,int(c.field),c.original,c.temporary});
        QSaveFile file(path);
        auto bytes = QJsonDocument(QJsonObject{{"token",token},{"fields",list}}).toJson();
        return file.open(QIODevice::WriteOnly) && file.setPermissions(QFile::ReadOwner|QFile::WriteOwner)
            && file.write(bytes)==bytes.size() && file.commit();
    },[&]{return QFile::remove(path);}};
    RestoreGuard::Plan plan;
    if (recovery) {
        auto record = QJsonDocument::fromJson(readText(path).toUtf8()).object();
        if (record["token"]!=token || record["fields"].toArray().size()>32) return 3;
        for (auto entry : record["fields"].toArray()) {
            auto a = entry.toArray();
            if (a.size()!=4 || a[0].toInt(-1)<2 || a[0].toInt()>127 || a[1].toInt(-1)<0 || a[1].toInt()>2
                || a[2].toInt(-1)<0 || a[2].toInt()>255 || a[3].toInt(-1)<0 || a[3].toInt()>255) return 3;
            plan << Change{a[0].toInt(),Field(a[1].toInt()),a[2].toInt(),a[3].toInt()};
        }
        return guard.restore(plan)?0:3;
    }
    if (h.pinSignature()!=args[4]) return 2;
    auto targets = target.split(',');
    if (action=="map" && !validatePins(h,targets,true)) return 2;
    if (targets.isEmpty() || targets.size()>16 || targets.removeDuplicates()) return 2;
    bool changed = false;
    QString common;
    for (const auto &entry : targets) {
        const auto id=action=="map"?entry.section('=',0,0):entry;
        const auto w = h.topology.nodes.value(id);
        auto nid = id.section('/',1).toInt(&ok,0);
        if (!ok || nid<2 || nid>127 || w.digital || w.width!=2) return 2;
        if (action=="out" || action=="in" || action=="map") {
            bool input = action=="in" || (action=="map" && entry.endsWith("=in"));
            if (!w.external || !w.has(input?"IN":"OUT") ||
                !std::any_of(h.solution.routes.cbegin(),h.solution.routes.cend(),[&](const Route &r){
                    return r.jack==id && r.capture==input;
                })) return 2;
            Change c{nid,Field::Direction,0,input?0x20:0x40};
            c.original = read(c);
            // Refuse bias, headphone boost and undocumented combinations.
            if (c.original!=0 && c.original!=0x20 && c.original!=0x40) return 2;
            changed |= c.original!=c.temporary;
            plan << c;
        } else {
            if ((!w.external && w.type!="Audio Output") || !w.amps.contains("Amp-Out vals:")) return 2;
            if (action=="split") {
                if (!w.external || targets.size()!=2) return 2;
                QString source;
                for (const auto &r : h.solution.routes)
                    if (r.active && !r.capture && r.jack==id) source = r.converter;
                if (source.isEmpty() || (!common.isEmpty() && source!=common)) return 2;
                common = source;
            }
            for (auto side : {Field::Left,Field::Right}) {
                Change c{nid,side,0,0};
                c.original = read(c);
                if (c.original<0 || c.original>127) return 2;
                c.temporary = c.original;
                if ((side==Field::Left)==(action!="split" || id==targets.front())) {
                    if (action=="gain") {
                        if (!c.original) return 2;
                        --c.temporary;
                    } else {
                        if (!w.amps.contains("mute=1")) return 2;
                        c.temporary |= 128;
                    }
                    changed = true;
                }
                plan << c;
            }
        }
    }
    if (!changed) return 2;
    for (auto sig : {SIGTERM,SIGHUP,SIGINT,SIGPIPE}) std::signal(sig,cancel);
    QElapsedTimer clock;
    clock.start();
    auto stop = [&]{
        pollfd pipe{STDIN_FILENO,POLLIN,0};
        return interrupted || clock.elapsed()>12000 || poll(&pipe,1,0)!=0;
    };
    if (!guard.apply(plan,stop)) return 4;
    if (action=="gain" || action=="mute") {
        if (!guard.restore(plan)) return 3;
        for (int i=0;i<plan.size();i+=2) {
            auto &left = plan[i];
            auto &right = plan[i+1];
            if (action=="gain" && !right.original) return 2;
            left.temporary = left.original;
            right.temporary = action=="gain"?right.original-1:right.original|128;
        }
        if (!guard.apply(plan,stop)) return 4;
    }
    if (::write(STDOUT_FILENO,"READY\n",6)!=6) interrupted=1;
    return guard.supervise(plan,STDIN_FILENO,12000-int(clock.elapsed()),[]{return interrupted!=0;})?0:4;
}
