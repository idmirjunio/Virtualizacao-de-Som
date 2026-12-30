#include "analysis/controller.h"
#include "verification/restore.h"
#include <QTest>
#include "verification/signal.h"
#include <cmath>
#include <unistd.h>
#include <sys/wait.h>
#include <QTemporaryDir>
#include <QJsonDocument>
#include <QJsonArray>

using namespace Kvirt;

static Hardware reference()
{
    Hardware h;
    h.key = digest("board");
    h.config = "A";
    h.index = 2;
    QString codec = "Codec: ALC662 rev3\nAddress: 1\n";
    for (int i=0;i<3;++i) {
        QString dac = QString("0x0%1").arg(i+2);
        codec += "Node "+dac+" [Audio Output] wcaps 0x41d: Stereo\n";
        if (i!=1) codec += QString(" Device: name=\"PCM\", device=%1\n").arg(i);
        codec += QString(" Converter: stream=%1, channel=%2\n").arg(i==2?2:1).arg(i==1?2:0);
        codec += "Node 0x0"+QString::number(i+12,16)+" [Audio Mixer] wcaps 0x20010b: Stereo\n";
        codec += " Amp-In vals: [0x00 0x00] [0x80 0x80]\n Connection: 2\n "+dac+" 0x0b\n";
    }
    codec += "Node 0x0b [Audio Mixer] wcaps 0x20010b: Stereo\n Connection: 1\n 0x0c\n";
    const QMap<QString,QString> jacks{{"14","c"},{"18","d"},{"19","d"},{"1a","e"},{"1b","e"},{"1c","e"}};
    for (auto it=jacks.cbegin();it!=jacks.cend();++it) {
        codec += "Node 0x"+it.key()+" [Pin Complex] wcaps 0x40058d: Stereo\n Pincap 0x34: IN OUT\n";
        codec += it.key()=="1c"?" Pin Default 0x0: [Fixed] at Int Speaker\n":" Pin Default 0x1: [Jack] Line Out at Ext Rear\n";
        codec += " Pin-ctls: 0x40: OUT\n Connection: 1\n 0x0"+it.value()+"\n";
    }
    codec += "Node 0x06 [Audio Output] wcaps 0x611: Stereo Digital\n";
    h.topology.parse(codec);
    h.solution = solve(h.topology);
    return h;
}

class AnalysisTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void catalogue()
    {
        QCOMPARE(catalog().size(),108);
        QCOMPARE(groupNames().size(),12);
        QList<int> counts{0,0,0}, groups(12,0), stages(6,0);
        int id = 0;
        for (auto &c : catalog()) {
            QCOMPARE(c.id,++id);
            QVERIFY(!c.name.isEmpty() && !c.criterion.isEmpty());
            ++counts[int(c.mode)];
            ++groups[c.group-1];
            ++stages[c.stage-1];
        }
        QCOMPARE(counts,QList<int>({66,16,26}));
        QCOMPARE(groups,QList<int>({7,7,7,9,10,10,10,8,10,12,9,9}));
        QCOMPARE(stages,QList<int>({22,35,4,12,26,9}));
    }
    void alc662()
    {
        auto h = reference();
        QCOMPARE(h.solution.channels[0],6);
        QCOMPARE(h.solution.best[0].size(),3);
        QVERIFY(!h.solution.truncated);
        QVERIFY(!h.solution.mirrors.isEmpty());
        auto report = evaluate(h,{},{});
        QCOMPARE(report.metrics[0].toMap()["declared"].toString(),"5");
        QCOMPARE(report.metrics[1].toMap()["declared"].toString(),"3");
        QCOMPARE(report.metrics[3].toMap()["declared"].toString(),"6");
        QCOMPARE(report.rows[13].toMap()["proof"].toInt(),int(Estimated));
        QCOMPARE(report.rows[73].toMap()["state"].toInt(),int(Partial));
        for (auto row : report.rows) {
            QVERIFY(row.toMap()["proof"]!=Physical);
            QVERIFY(!row.toMap()["answer"].toString().isEmpty());
        }
    }
    void selectors()
    {
        Topology t;
        t.parse("Codec: example\nAddress: 0\nNode 0x02 [Audio Output] wcaps 0x1: Stereo\n"
                "Node 0x03 [Audio Output] wcaps 0x1: Stereo\n"
                "Node 0x04 [Audio Selector] wcaps 0x1: Stereo\n Connection: 2\n 0x02* 0x03\n"
                "Node 0x05 [Pin Complex] wcaps 0x1: Stereo\n Pin Default 0x0: [Jack] Line Out at Ext Rear\n"
                " Pincap 0x1: OUT\n Pin-ctls: 0x40: OUT\n Connection: 1\n 0x04\n"
                "Node 0x06 [Pin Complex] wcaps 0x1: Stereo\n Pin Default 0x0: [Jack] Line Out at Ext Front\n"
                " Pincap 0x1: OUT\n Pin-ctls: 0x40: OUT\n Connection: 1\n 0x04\n");
        auto s = solve(t);
        QCOMPARE(s.channels[0],2);
        QCOMPARE(s.routes.size(),4);
        QVERIFY(!s.conflicts.isEmpty());
        QVERIFY(s.routes[0].active && !s.routes[1].active);
    }
    void usb()
    {
        Hardware h;
        h.bus = "USB";
        h.usb << "stream0\nPlayback:\n Altset 1\n Channels: 2\n Channel map: FL FR\n Altset 2\n Channels: 4";
        auto report = evaluate(h,{},{});
        QCOMPARE(report.metrics[3].toMap()["declared"].toString(),"4");
        QVERIFY(report.metrics[1].toMap()["declared"].toString().toInt()==0);
        QVERIFY(report.metrics[1].toMap()["declared"].toString()!="0");
        QCOMPARE(report.rows[69].toMap()["state"].toInt(),int(Done));
        QCOMPARE(report.rows[70].toMap()["state"].toInt(),int(Partial));
        QCOMPARE(report.rows[26].toMap()["state"].toInt(),int(Inapplicable));
    }
    void inventory()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        auto put = [&](QString path,QString data) {
            QFile f(root.path()+path);
            QVERIFY(QDir().mkpath(QFileInfo(f).absolutePath()));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(data.toUtf8());
        };
        for (int n : {0,1}) {
            auto name = QString("card%1").arg(n);
            put("/proc/asound/"+name+"/id",name);
            put("/sys/class/sound/"+name+"/device/uevent","DEVTYPE=usb_interface\nPRODUCT=1/2/3");
            put("/sys/class/sound/"+name+"/serial","same");
        }
        AlsaInventory inv(root.path());
        auto cards = inv.cards({});
        QCOMPARE(cards.size(),2);
        QVERIFY(cards[0].ambiguous && cards[1].ambiguous);
        QVERIFY(!cards[0].sameDevice(cards[1]));
        put("/sys/class/sound/card1/serial","other");
        cards = inv.cards({});
        QVERIFY(!cards[0].ambiguous && !cards[1].ambiguous);
        QVERIFY(!cards[0].sameDevice(cards[1]));
        QVERIFY(QDir(root.path()+"/sys/class/sound/card1").removeRecursively());
        QCOMPARE(inv.cards({}).size(),1);
    }
    void physicalPorts()
    {
        Hardware h;
        for (int n : {0,1}) {
            auto &iface = h.session.interfaces[QString::number(n)];
            iface.capture = n;
            iface.expected = 8;
            for (int i=0;i<8;++i) iface.ports[i] = "AUX"+QString::number(i);
        }
        auto report = evaluate(h,{},{});
        for (int i : {3,4}) QCOMPARE(report.metrics[i].toMap()["current"].toString(),"8");
        h.session.interfaces["1"].ports.remove(3);
        report = evaluate(h,{},{});
        QCOMPARE(report.rows[61].toMap()["state"].toInt(),int(Partial));
        QVERIFY(report.metrics[4].toMap()["current"].toString()!="8");
    }
    void flows()
    {
        QList<Progress> flows{{0,false,4,100,500,true},{2,false,2,500,901,true}};
        auto h = reference();
        QVERIFY(simultaneous(flows,false,2));
        QVERIFY(!simultaneous(flows,true,2));
        QCOMPARE(assignments(h.topology,flows).size(),3);
        QCOMPARE(routeCount(h.topology,flows,{"1/0x14","1/0x18","1/0x1a"},48),3);
        QCOMPARE(routeCount(h.topology,flows,{"1/0x14","1/0x18","1/0x19"},48),0);
        h.topology.nodes["1/0x0d"].muted[1] = false;
        QCOMPARE(routeCount(h.topology,flows,{"1/0x14","1/0x18","1/0x1a"},48),0);
        h.topology.nodes["1/0x03"].offset=0;
        QVERIFY(assignments(h.topology,flows).isEmpty());
        flows[1].last = flows[1].first;
        QVERIFY(!simultaneous(flows,false,2));
        flows[1] = flows[0];
        QVERIFY(!simultaneous(flows,false,2));
        flows[1].capture=true;
        QVERIFY(simultaneous(flows,true,2));
        flows[0].running=false;
        QVERIFY(!simultaneous(flows,true,2));
    }
    void tones()
    {
        SignalProbe quiet(48000), good(48000), mixed(48000), clipped(48000);
        for (int i=0;i<96000;++i) {
            const double signal = std::sin(2.*3.141592653589793*i*600/48000);
            good.sample(0.05*signal);
            mixed.sample(0.05*(signal+std::sin(2.*3.141592653589793*i*700/48000)));
            quiet.sample(0.0001*signal);
            clipped.sample(signal);
        }
        QCOMPARE(quiet.frequency(),0);
        QCOMPARE(mixed.frequency(),0);
        QCOMPARE(clipped.frequency(),0);
        QCOMPARE(good.frequency(),600);
        QVERIFY(std::abs(good.rms()-0.035355)<0.00001);
    }
    void loopback()
    {
        ReturnProbe meter(48000,{1,0}), quiet(48000,{1,0});
        for (int i=0;i<5*48000;++i) {
            int frame = i%120000;
            double v = 0;
            if (frame>=10560 && frame<15360) v=0.0001;
            if (frame>=22560 && frame<27360) v=0.01;
            meter.sample(i,v);
            quiet.sample(i,0);
        }
        QCOMPARE(meter.delay(0,0),20.);
        QCOMPARE(meter.delay(0,1),20.);
        QVERIFY(meter.delay(1,0)<0);
        QVERIFY(quiet.delay(0,0)<0);
        QVERIFY(meter.describe(0).contains("dB RMS"));
    }
    void passive()
    {
        Hardware h = reference();
        std::atomic_bool stop{false};
        Request request;
        for (const auto &c : catalog()) {
            request.id = c.id;
            if (c.mode==Mode::Automatic || manualOnly(c.id)) QVERIFY(runSession(h,request,stop).isEmpty());
            if (needsCapture(c.id)) {
                auto results = runSession(h,request,stop);
                QCOMPARE(results.size(),1);
                QCOMPARE(results.first().toMap()["state"].toInt(),int(Blocked));
            }
        }
        h.ambiguous = true;
        request.id = 53;
        QCOMPARE(runSession(h,request,stop).first().toMap()["state"].toInt(),int(Blocked));
    }
    void watchdog()
    {
        int value=12;
        bool pending=false;
        RestoreGuard::Plan plan{{4,Field::Left,12,11}};
        RestoreGuard guard{[]{return true;},[&](Change){return value;},
            [&](Change,int v){value=v;return true;},[&](auto){pending=true;return true;},
            [&]{pending=false;return true;}};
        for (int test : {0,1,2}) {
            int fds[2];
            QVERIFY(pipe(fds)==0);
            QVERIFY(guard.apply(plan,[]{return false;}));
            if (test==0) {
                pid_t child = fork();
                QVERIFY(child>=0);
                if (!child) { close(fds[0]); _exit(1); }
                close(fds[1]);
                QVERIFY(guard.supervise(plan,fds[0],1000,[]{return false;}));
                waitpid(child,nullptr,0);
            } else {
                QVERIFY(!guard.supervise(plan,fds[0],20,[&]{return test==2;}));
                close(fds[1]);
            }
            close(fds[0]);
            QCOMPARE(value,12);
            QVERIFY(!pending);
        }
    }
    void retaskProfiles()
    {
        auto h=reference();
        h.token="physical";
        h.pcms={{0,0,false,"PCM 0","closed",{},true},{2,0,false,"PCM 2","closed",{},false}};
        Retask plan;
        auto report=evaluate(h,{},{});
        plan.update(h,report,{});
        auto outputs=plan.view()["outputs"].toStringList();
        const int surround=outputs.indexOf("Surround 5.1");
        QVERIFY(surround>0 && !outputs.contains("Surround 7.1"));
        plan.choose(surround,0);
        QCOMPARE(plan.wiring().size(),3);
        QVERIFY(plan.view()["variants"].toStringList().size()>=2);
        auto key=plan.scope(82);
        QList<Progress> live{{0,false,4,100,500,true},{2,false,2,500,901,true}};
        QVERIFY(routeObserved(h.topology,live,plan.wiring()));
        live[1].last=live[1].first;
        QVERIFY(!routeObserved(h.topology,live,plan.wiring()));
        QCOMPARE(plan.view()["outCount"].toInt(),6);
        QVERIFY(plan.view()["pending"].toList().contains(59));
        QVERIFY(plan.accepts(82,{0,1},{{0,4},{1,2}},{}));
        QVERIFY(!plan.accepts(82,{0},{{0,4}},{}));
        auto proof=observation(h,82,Done,Physical,"guide","answer","session");
        proof["board"]=h.key;
        proof["route"]=key;
        proof["contacts"]=QStringList{"tip","ring","tip","ring","tip","ring"};
        for (auto field : {"board","route","session"}) {
            auto invalid=proof;
            invalid.remove(field);
            plan.update(h,report,{invalid});
            QVERIFY(plan.view()["pending"].toList().contains(82));
        }
        auto partial=proof;
        partial["state"]=Partial;
        plan.update(h,report,{partial});
        QVERIFY(plan.view()["pending"].toList().contains(82));
        plan.update(h,report,{proof});
        QVERIFY(!plan.view()["pending"].toList().contains(82));
        QCOMPARE(plan.view()["contacts"].toStringList().size(),6);
        h.pcms[0].advancing=false;
        plan.update(h,report,{proof});
        QVERIFY(plan.scope(82)!=key);
        QVERIFY(!plan.view().contains("contacts"));
        QCOMPARE(plan.view()["outputStatus"].toString(),validityName(Validity::Unknown));
        h.pcms[0].advancing=true;
        plan.update(h,report,{proof});
        QCOMPARE(plan.scope(82),key);
        plan.variant(1);
        QVERIFY(key!=plan.scope(82));
        QVERIFY(plan.view()["pending"].toList().contains(82));
        QVERIFY(!plan.view().contains("contacts"));
        plan.variant(0);
        proof["config"]="expired";
        plan.update(h,report,{proof});
        QCOMPARE(plan.view()["status"].toString(),validityName(Validity::Stale));
        plan.choose(outputs.indexOf("6 canais com cópias"),0);
        QCOMPARE(plan.wiring().size(),5);
        QCOMPARE(plan.view()["outCount"].toInt(),6);
        QCOMPARE(plan.wiring()[3].first,plan.wiring()[4].first);
        QCOMPARE(plan.wiring()[1].first,plan.wiring()[2].first);
        QVERIFY(plan.accepts(82,{0,1},{{0,4},{1,2}},{}));
        int same=outputs.indexOf("Mono repetido em vários jacks");
        QVERIFY(same>0);
        plan.choose(same,0);
        QCOMPARE(plan.view()["outCount"].toInt(),1);
        QVERIFY(plan.wiring().size()>=2);
        for (auto &c : plan.wiring()) QCOMPARE(c.first,0);
        plan.choose(outputs.indexOf("2 saídas mono independentes"),0);
        QCOMPARE(plan.wiring().size(),2);
        QVERIFY(plan.wiring()[0].route.converter!=plan.wiring()[1].route.converter);
        h.ambiguous=true;
        plan.update(h,report,{});
        QVERIFY(plan.view().isEmpty() && plan.wiring().isEmpty());
    }
    void retaskDuplex()
    {
        auto h=reference();
        h.token="card";
        h.topology.parse("Address: 1\nNode 0x08 [Audio Input] wcaps 0x10051b: Stereo\n Connection: 1\n 0x1a\n");
        h.solution=solve(h.topology);
        Retask plan;
        plan.update(h,evaluate(h,{},{}),{});
        auto out=plan.scope(82);
        plan.choose(1,1);
        QCOMPARE(plan.scope(82),out);
        QCOMPARE(plan.wiring().size(),2);
        QVERIFY(plan.view()["pending"].toList().contains(50));
        QVERIFY(plan.scope(50)!=plan.scope(82));
        auto pins=plan.pins(30);
        QCOMPARE(pins,QStringList({"1/0x14=out","1/0x1a=in"}));
        QVERIFY(validatePins(h,pins,true));
        QVERIFY(!validatePins(h,pins,false));
        QVERIFY(!validatePins(h,{"1/0x14=out","1/0x14=in"},true));
        QVERIFY(!validatePins(h,{"1/0x14=in"},true));
        QVERIFY(!validatePins(h,{"1/0x14=out=extra"},true));
        QVERIFY(!validatePins(h,{"1/0x1c=out"},true));
        QVERIFY(!validatePins(h,{"1/0xff=out"},true));
        QVERIFY(!plan.accepts(30,{},{},{"1/0x14=out"}));
        QVERIFY(plan.accepts(30,{},{},pins));
        h.solution.routes.removeIf([](const Route &r){ return !r.capture && r.jack!="1/0x1a"; });
        h.config="B";
        plan.update(h,evaluate(h,{},{}),{});
        plan.choose(1,1);
        QVERIFY(plan.wiring().isEmpty());
        QCOMPARE(plan.view()["status"].toString(),validityName(Validity::Incompatible));
    }
    void selectionLifetime()
    {
        QTemporaryDir dir;
        auto write=[&](const QString &path, const QString &content) {
            QFile f(dir.path()+path);
            QVERIFY(QDir().mkpath(QFileInfo(f).absolutePath()));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(content.toUtf8());
        };
        for (QString card : {"card0","card1"}) {
            write("/proc/asound/"+card+"/id",card);
            write("/proc/asound/"+card+"/stream0","USB\nPlayback:\n Channels: 9");
            write("/sys/class/sound/"+card+"/device/uevent","DEVTYPE=usb_interface\nPRODUCT=1/2/3");
        }
        AnalysisController controller{AlsaInventory(dir.path())};
        controller.activate(true);
        QTRY_VERIFY(!controller.reading());
        QCOMPARE(controller.index(),0);
        const auto old=controller.reviewProfile(82)["token"].toString();
        QVERIFY(!old.isEmpty());
        controller.refresh();
        controller.select(1);
        QVERIFY(controller.retask().isEmpty());
        QTRY_VERIFY(!controller.reading());
        QCOMPARE(controller.index(),1);
        QVERIFY(controller.reviewProfile(82)["token"].toString()!=old);
        QVERIFY(QDir(dir.path()+"/sys/class/sound/card1").removeRecursively());
        controller.refresh();
        QTRY_VERIFY(!controller.reading());
        QCOMPARE(controller.index(),-1);
        QVERIFY(controller.retask().isEmpty());
        QVERIFY(controller.review(82).isEmpty());
        controller.select(0);
        QTRY_VERIFY(!controller.reading());
        QVERIFY(controller.reviewProfile(82)["token"].toString()!=old);
        controller.start(82,old,{},{},{},48000,false);
        QVERIFY(!controller.testing());
        QVERIFY(!controller.message().isEmpty());
    }
    void largeMap()
    {
        Hardware h;
        h.bus="USB";
        h.index=1;
        h.token="unit";
        h.config="layout";
        h.usb << "stream0\nPlayback:\n Interface 1\n Altset 1\n Channels: 64\n Altset 2\n Channels: 64\nCapture:\n Interface 2\n Channels: 9";
        Retask plan;
        plan.update(h,evaluate(h,{},{}),{});
        QCOMPARE(plan.view()["outputs"].toStringList().size(),2);
        plan.choose(1,1);
        QCOMPARE(plan.view()["outCount"].toInt(),64);
        QCOMPARE(plan.view()["inCount"].toInt(),9);
        QCOMPARE(plan.wiring().size(),2);
        QCOMPARE(plan.wiring()[0].count,64);
        QVERIFY(plan.pins(30).isEmpty());
        QCOMPARE(plan.view()["status"].toString(),validityName(Validity::Unknown));
        plan.update({}, {}, {});
        QVERIFY(plan.view().isEmpty());
    }
    void wideProbe()
    {
        Hardware h;
        h.pcms={{0,0,false},{1,0,false}};
        Request req;
        req.id=82;
        req.selected={0};
        PcmBlock buffer;
        for (int channels : {9,64}) {
            req.widths[0]=channels;
            QVERIFY(probeLimit(h,req).isEmpty());
            QVERIFY(durationMs(82,channels)>300*channels);
            for (int bits : {16,24,32}) {
                for (int stride=bits/8;stride<=4;++stride) {
                    QVERIFY(buffer.resize(channels,stride,bits));
                    QCOMPARE(buffer.bytes.size(),channels*stride*PcmBlock::frames);
                    for (int frame=0;frame<PcmBlock::frames;++frame)
                        for (int i=0;i<channels;++i)
                            buffer.put(frame*channels+i,(i+1)*(frame%2?1:-1));
                    for (int frame=0;frame<PcmBlock::frames;++frame)
                        for (int i=0;i<channels;++i)
                            QCOMPARE(buffer.get(frame*channels+i)*32768.,(i+1)*(frame%2?1:-1));
                }
            }
        }
        QVERIFY(!buffer.resize(0,2,16));
        QVERIFY(!buffer.resize(INT_MAX,4,32));
        QVERIFY(!buffer.resize(64,2,24));
        req.selected={0,1};
        req.widths[0]=probeBudget;
        QVERIFY(probeLimit(h,req).contains("Teste indisponível"));
        QVERIFY(!simultaneous({{0,false,64,1,128,true}},false,2));
        QCOMPARE(ReturnProbe::spacing(64),16.5);
    }
    void rollback()
    {
        RestoreGuard::Plan plan{{0,Field::Direction,32,64},{1,Field::Left,12,11},{2,Field::Right,12,140}};
        for (int fault : {-1,0,1,2}) {
            QList<int> state{32,12,12};
            bool same=true, logged=false;
            RestoreGuard guard{[&]{return same;},[&](Change c){return state.at(c.nid);},
                [&](Change c,int value){if (!logged) return false; state[c.nid]=value;
                    return c.nid!=fault || value==c.original;},
                [&](auto){return logged=true;},[&]{logged=false;return true;}};
            QCOMPARE(guard.apply(plan,[]{return false;}),fault<0);
            if (fault<0) {
                same=false;
                QVERIFY(!guard.restore(plan) && logged);
                same=true;
                state[1]=9;
                QVERIFY(!guard.restore(plan) && logged);
                QCOMPARE(state[1],9);
                state[1]=11;
                auto restarted = guard;
                QVERIFY(restarted.restore(plan));
            }
            QCOMPARE(state,QList<int>({32,12,12}));
            QVERIFY(!logged);
            QVERIFY(!guard.apply(plan,[&]{return state[0]==64;}));
            QCOMPARE(state,QList<int>({32,12,12}));
            guard.persist=[](auto){return false;};
            QVERIFY(!guard.apply(plan,[]{return false;}));
            QCOMPARE(state,QList<int>({32,12,12}));
        }
    }
    void privacy()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        qputenv("XDG_STATE_HOME",root.path().toUtf8());
        Hardware h = reference();
        h.serial = "private-serial";
        h.product = h.serial;
        auto entry = observation(h,43,Done,Physical,"guide","/home/person/private","test");
        entry["manual"]=true;
        EvidenceStore store(h);
        store.history<<entry;
        QVERIFY(store.save());
        EvidenceStore saved(h);
        QCOMPARE(saved.history.size(),1);
        h.config="B";
        auto r = evaluate(h,saved.history,{});
        QCOMPARE(r.rows[42].toMap()["state"].toInt(),int(Stale));
        QCOMPARE(r.rows[42].toMap()["proof"].toInt(),int(Unknown));
        auto bytes = r.serialize(h,true);
        QVERIFY(!bytes.contains("private"));
        QCOMPARE(QJsonDocument::fromJson(bytes).object()["checks"].toArray().size(),108);
        QVERIFY(saved.clear());
        QVERIFY(EvidenceStore(h).history.isEmpty());
    }
};
QTEST_GUILESS_MAIN(AnalysisTest)
#include "analysis.moc"
