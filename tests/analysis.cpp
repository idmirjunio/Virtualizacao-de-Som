#include "verification/answers.h"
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
        QCOMPARE(catalog().size(),106);
        QCOMPARE(groupNames().size(),12);
        QList<int> counts{0,0,0}, groups(12,0), stages(6,0);
        int previous = 0;
        for (auto &c : catalog()) {
            QVERIFY(c.id>previous && c.id<=108);
            previous=c.id;
            QCOMPARE(findCheck(c.id),&c);
            QCOMPARE(manualOnly(c.id),c.id==15);
            QVERIFY(!c.name.isEmpty() && !c.criterion.isEmpty());
            ++counts[int(c.mode)];
            ++groups[c.group-1];
            ++stages[c.stage-1];
        }
        for (int id : {-1,0,90,91,109}) QVERIFY(!findCheck(id));
        QCOMPARE(counts,QList<int>({69,16,21}));
        QCOMPARE(groups,QList<int>({7,7,7,9,10,10,10,8,10,11,8,9}));
        QCOMPARE(stages,QList<int>({23,37,4,12,21,9}));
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
        QCOMPARE(report.row(14)["proof"].toInt(),int(Estimated));
        QCOMPARE(report.row(74)["state"].toInt(),int(Partial));
        for (auto row : report.rows) {
            QVERIFY(row.toMap()["proof"]!=Physical);
            QVERIFY(!row.toMap()["answer"].toString().isEmpty());
        }
    }
    void automaticConnectors()
    {
        Hardware h;
        h.topology.parse("Address: 1\nNode 0x14 [Pin Complex] wcaps 0x1: Stereo\n"
            " Pin Default 0x1: [Jack] Mic at Ext Rear\n Conn = 1/8, Color = Pink\n Pin-ctls: 0x40: OUT\n"
            "Node 0x15 [Pin Complex] wcaps 0x201: Digital\n Pin Default 0x2: [Jack] HDMI at Ext Front\n"
            "Node 0x16 [Pin Complex] wcaps 0x1: Stereo\n Pin Default 0x3: [Fixed] Speaker at Int N/A\n");
        auto report=evaluate(h,{},{});
        for (int id : {17,18}) {
            auto row=report.row(id);
            QCOMPARE(row["state"].toInt(),int(Done));
            QCOMPARE(row["proof"].toInt(),int(Declared));
            const auto answer=row["answer"].toString();
            QVERIFY(answer.contains("1/0x14"));
            QVERIFY(!answer.contains("1/0x15") && !answer.contains("1/0x16"));
        }
        QVERIFY(report.row(17)["answer"].toString().contains("traseira"));
        const auto original=report.row(18)["answer"].toString();
        QVERIFY(original.contains("Microfone") && original.contains("Rosa") && original.contains("saída"));
        auto &jack=h.topology.nodes["1/0x14"];
        jack.pin="0x1: [Jack] Mic at Ext N/A";
        jack.color="Conn = 1/8, Color = Unknown";
        report=evaluate(h,{},{});
        QCOMPARE(report.row(17)["state"].toInt(),int(Partial));
        QCOMPARE(report.row(17)["proof"].toInt(),int(Unknown));
        QCOMPARE(report.row(18)["state"].toInt(),int(Partial));
        QCOMPARE(report.row(18)["proof"].toInt(),int(Declared));
        QVERIFY(report.row(18)["answer"].toString().contains("Microfone"));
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
        QCOMPARE(report.row(70)["state"].toInt(),int(Done));
        QCOMPARE(report.row(71)["state"].toInt(),int(Partial));
        for (int id : {17,18,27}) QCOMPARE(report.row(id)["state"].toInt(),int(Inapplicable));
        QCOMPARE(report.row(20)["state"].toInt(),int(Partial));
        QCOMPARE(report.row(20)["proof"].toInt(),int(Unknown));
        h.controls={"USB Headphone Jack #0 = 1"};
        auto sensor=evaluate(h,{},{}).row(20);
        QCOMPARE(sensor["state"].toInt(),int(Done));
        QCOMPARE(sensor["proof"].toInt(),int(Observed));
        QVERIFY(sensor["answer"].toString().contains("USB Headphone Jack #0 · conectado"));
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
        QCOMPARE(report.row(62)["state"].toInt(),int(Partial));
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
    void beepLimits()
    {
        for (int id : {21,28,41,43,46,47,48,79,80,82,83,84,86}) QVERIFY(hasBeeps(id));
        for (int id : {0,15,17,18,20,29,42,49,50,53,81,85,87,88,89,90,91,109}) {
            QVERIFY(!hasBeeps(id));
            QVERIFY(!beepProblem(id,2,{-40,2,2}).isEmpty());
            QVERIFY(!beepProblem(id,2,{-25,1,2}).isEmpty());
        }
        QCOMPARE(durationMs(82,2),3400);
        QCOMPARE(durationMs(82,2,{-40,3,2}),5930);
        QCOMPARE(durationMs(48,3,{-40,3,2}),6110);
        QCOMPARE(durationMs(87,2),5100);
        QCOMPARE(durationMs(88,2),6000);
        QVERIFY(beepProblem(82,0,{-20,10,5}).isEmpty());
        QVERIFY(beepProblem(28,2,{-60,3,2}).isEmpty());
        QVERIFY(!beepProblem(46,2,{-40,4,3}).isEmpty());
        QVERIFY(!beepProblem(82,64,{-20,10,5}).isEmpty());
        Hardware h;
        h.pcms={{0,0,false}};
        Request req;
        req.id=82;
        req.selected={0};
        for (auto settings : QList<Beeps>{{-61,1,2},{-19,1,2},{-30,0,1},{-30,11,1},{-40,2,0},{-40,2,6}}) {
            req.beeps=settings;
            QVERIFY(!probeLimit(h,req).isEmpty());
        }
        req.beeps={};
        req.id=89;
        req.liveLevel=std::make_shared<std::atomic<int>>(-40);
        QVERIFY(!probeLimit(h,req).isEmpty());
    }
    void beepPulses()
    {
        for (int rate : {44100,48000,96000}) {
            // One order is used across every PCM. Position 1 starts 300 ms after position 0.
            const auto ms=[rate](int t){ return rate*t/1000; };
            BeepSequence stereo(82,rate,2,{-40,2,1});
            BeepSequence together(48,rate,2,{-40,2,1});
            auto peak=[&](const BeepSequence &sequence,int position,int start,int end) {
                int value=0;
                for (int i=ms(start);i<ms(end);++i)
                    value=qMax(value,std::abs(int(sequence.sample(i,position))));
                return value;
            };
            QCOMPARE(peak(stereo,0,0,200),0);
            QVERIFY(peak(stereo,0,200,201)<34);
            QCOMPARE(peak(stereo,0,220,290),327);
            QVERIFY(peak(stereo,0,309,310)<34);
            QCOMPARE(peak(stereo,0,310,1610),0);
            QCOMPARE(peak(stereo,1,0,500),0);
            QCOMPARE(peak(stereo,1,510,600),327);
            QCOMPARE(peak(stereo,1,610,1610),0);
            QCOMPARE(peak(stereo,0,2900,3500),0);
            QCOMPARE(peak(together,0,210,300),327);
            QCOMPARE(peak(together,1,210,300),327);
            QCOMPARE(peak(together,0,310,1490),0);
            QCOMPARE(peak(together,1,310,380),0);
            QCOMPARE(peak(together,1,390,480),327);
            QCOMPARE(peak(together,1,490,1490),0);
            for (int pos : {0,1}) {
                for (int i=ms(200); i<ms(610); ++i)
                    if (stereo.sample(i,pos)!=stereo.sample(i+ms(1410),pos)) QFAIL("Ordem alterada na repetição");
                for (int i=ms(200); i<ms(490); ++i)
                    if (together.sample(i,pos)!=together.sample(i+ms(1290),pos)) QFAIL("Contagem alterada na repetição");
            }
            // A live change ramps over 10 ms without a discontinuity on the first frame.
            const int change=ms(231);
            const auto before=stereo.sample(change,0);
            stereo.setLevel(change,-20);
            QCOMPARE(stereo.sample(change,0),before);
            QVERIFY(peak(stereo,0,231,232)<630);
            QVERIFY(peak(stereo,0,245,270)>3200);
            stereo.setLevel(ms(270),-60);
            QCOMPARE(peak(stereo,0,280,300),32);
        }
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
    void guidedChoices()
    {
        for (auto &check : catalog()) {
            if (check.mode!=Mode::Guided) continue;
            const auto form=answerForm(check.id,{{"channels",2}});
            QVERIFY2(!form.rows.isEmpty(),qPrintable(check.name));
            QVERIFY(!form.options.isEmpty());
            QCOMPARE(form.values.size(),form.options.size());
            QVERIFY(!form.values.contains(0));
            QVERIFY(!form.view().contains("expected"));
        }
        const auto h=reference();
        const auto run=[&](int id,QVariantList expected,int verified) {
            auto m=observation(h,id,Partial,Observed,"ALSA","measurement","test");
            m["channels"]=2;
            m["verified"]=verified;
            m["expected"]=expected;
            return m;
        };
        QString notice;
        for (const QVariantList &choices : QList<QVariantList>{{2,1},{-1,2},{-2,1},{1,-3},{1,1}}) {
            auto m=run(43,{1,2},0);
            QVERIFY(answerForm(43,m).record(m,choices,{},notice));
            QCOMPARE(m["state"].toInt(),int(Partial));
            QCOMPARE(m["proof"].toInt(),int(Observed));
            QVERIFY(!m.contains("expected"));
            if (choices==QVariantList({2,1})) QVERIFY(notice.contains("ordem inversa"));
        }
        auto multi=run(82,{5,2,3,4,1,6},0);
        multi["channels"]=6;
        const auto surround=answerForm(82,multi);
        QCOMPARE(surround.rows.size(),6);
        QVERIFY(!surround.radio);
        QVERIFY(!surround.record(multi,{5,2,3,4,1,7},{},notice));
        QVERIFY(surround.record(multi,{5,2,3,4,1,6},{},notice));
        QCOMPARE(multi["state"].toInt(),int(Done));
        auto m=run(82,{2,1},0);
        const auto stereo=answerForm(82,m);
        QVERIFY(!stereo.record(m,{"2",1},{},notice));
        QVERIFY(!stereo.record(m,{2,1},{0},notice));
        QVERIFY(!stereo.record(m,{2,1},{0,20},notice));
        QVERIFY(stereo.record(m,{2,1},{0,1},notice));
        QCOMPARE(m["proof"].toInt(),int(Physical));
        QCOMPARE(m["contacts"].toStringList(),stereo.contacts.mid(0,2));
        QCOMPARE(m["choices"].toList(),QVariantList({2,1}));
        const auto json=evaluate(h,{m},{}).serialize(h,true);
        QVERIFY(!json.contains("choices") && !json.contains("contacts"));
        m=run(49,{400,1100},2);
        const auto tones=answerForm(49,m);
        QVERIFY(!tones.record(m,{400,1200},{},notice));
        QVERIFY(tones.record(m,{400,1100},{0,1},notice));
        QCOMPARE(m["proof"].toInt(),int(Physical));
        QCOMPARE(m["count"].toInt(),2);
        for (int id : {29,42,49,81,85,87,89}) {
            m=run(id,{},0);
            const auto form=answerForm(id,m);
            QVERIFY(form.record(m,QVariantList(form.rows.size(),form.values.first()),{},notice));
            QCOMPARE(m["state"].toInt(),int(Partial));
            QVERIFY(!m.contains("count"));
        }
        m=run(83,{2,1,2,1},2);
        m["slotsByJack"]=QStringList{"a L","a R","b L","b R"};
        const auto mirrors=answerForm(83,m);
        QCOMPARE(mirrors.rows.size(),4);
        QVERIFY(!mirrors.record(m,{2,1},{},notice));
        QVERIFY(mirrors.record(m,{2,1,2,1},{},notice));
        QCOMPARE(m["state"].toInt(),int(Done));
        m=run(41,{1,2},0);
        QVERIFY(answerForm(41,m).record(m,{1,2},{},notice));
        QCOMPARE(m["state"].toInt(),int(Partial));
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
        for (int id : {0,90,91,109}) {
            request.id=id;
            QVERIFY(runSession(h,request,stop).isEmpty());
        }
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
    void pcmDiscovery()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        qputenv("XDG_STATE_HOME",root.path().toUtf8());
        auto h=reference();
        h.token="board";
        h.pcms={{0,0,false,"Analog","closed"},{2,0,false,"Alt","closed"}};
        for (const auto &pcm : h.pcms) {
            auto &iface=h.session.interfaces[pcm.name];
            iface.pcm=QString::number(pcm.device);
            iface.expected=pcm.device==0?4:2;
            for (int i=0;i<iface.expected;++i) iface.ports[i]=QString::number(i);
        }
        h.session.locked=true;
        const auto live=h.topology;
        for (auto &w : h.topology.nodes) w.stream=0;
        const auto idle=evaluate(h,{},{});
        const auto summary=idle.row(54)["answer"].toString();
        QVERIFY(summary.contains("1/0x02") && summary.contains("PCM 0") && summary.contains("PCM 2"));
        QVERIFY(summary.contains("1/0x03") && summary.contains("4 canais"));
        QCOMPARE(idle.row(54)["state"].toInt(),int(Partial));
        Retask plan;
        plan.update(h,idle,{});
        const int surround=plan.view()["outputs"].toStringList().indexOf("Surround 5.1");
        plan.choose(surround,0);
        QVERIFY(plan.defaults(53).isEmpty());
        auto preview=planBatch(h,{},plan,false,false,plan.scope(30));
        QVERIFY(preview.resolving && preview.reason.isEmpty());
        QCOMPARE(preview.stages.first(),54);
        QCOMPARE(preview.discovery.selected,QList<int>({0,1}));
        QCOMPARE(preview.discovery.widths[0],4);
        QVERIFY(!preview.discovery.capture);
        QVERIFY(planBatch(h,{},plan,false,false,{}).stages.contains(54));
        auto duplex=h;
        duplex.session.locked=false;
        duplex.pcms << Pcm{0,0,true,"In","closed"};
        duplex.topology.nodes["1/0x09"].type="Audio Input";
        Route input;
        input.converter="1/0x09";
        input.capture=true;
        duplex.solution.routes << input;
        const auto playback=planBatch(duplex,{},plan,false,false,{});
        QVERIFY(!playback.discovery.capture && !playback.discovery.selected.contains(2));
        const auto capture=planBatch(duplex,{},plan,true,false,{});
        QVERIFY(capture.discovery.capture && capture.discovery.selected.contains(2));
        duplex.busy=true;
        QVERIFY(planBatch(duplex,{},plan,true,false,{}).stages.isEmpty());

        const Progress flow{0,false,4,100,500,true};
        auto map=observedPcms(live,flow);
        QCOMPARE(map.size(),2);
        QCOMPARE(map["1/0x03"].offset,2);
        QCOMPARE(map["1/0x03"].device,0);
        QVERIFY(observedPcms(live,{0,false,4,100,100,true}).isEmpty());
        QVERIFY(!observedPcms(live,{0,false,2,100,500,true}).contains("1/0x03"));
        auto conflict=live;
        conflict.nodes["1/0x04"].stream=1;
        QVERIFY(observedPcms(conflict,flow).isEmpty());
        map.insert(observedPcms(live,{2,false,2,100,500,true}));
        auto m=observation(h,54,Done,Observed,"ALSA + HDA","test","verified");
        m["board"]=h.key;
        m["pcmMap"]=encodeBindings(map);
        m["testedOutputs"]=true;
        EvidenceStore store(h);
        store.history << m;
        QVERIFY(store.save());
        const auto saved=EvidenceStore(h).history;
        const auto after=evaluate(h,saved,{});
        QCOMPARE(after.row(54)["proof"].toInt(),int(Observed));
        QCOMPARE(after.row(54)["state"].toInt(),int(Done));
        QVERIFY(after.row(54)["answer"].toString().contains("canais 3–4"));
        plan.update(h,after,saved);
        QVERIFY(!plan.view()["pending"].toList().contains(54));
        QVERIFY(plan.accepts(82,{0,1},{{0,4},{1,2}},{}));
        QVERIFY(!planBatch(h,saved,plan,false,false,{}).stages.contains(54));
        QVERIFY(planBatch(h,saved,plan,false,true,{}).stages.contains(54));
        QVERIFY(!planBatch(h,saved,plan,false,false,plan.scope(30)).resolving);
        auto other=h;
        other.config="changed";
        QVERIFY(measuredPcms(other,saved).isEmpty());
        other=h;
        other.key="different-card";
        QVERIFY(measuredPcms(other,saved).isEmpty());
        other=h;
        other.topology.nodes["1/0x02"].pcm.clear();
        QVERIFY(!measuredPcms(other,saved).contains("1/0x03"));
        m["state"]=Partial;
        m["proof"]=Unknown;
        m["pcmMap"]=QVariantMap{};
        QVERIFY(measuredPcms(h,saved+QVariantList{m}).isEmpty());
    }
    void retaskProfiles()
    {
        auto h=reference();
        h.token="physical";
        h.overrides={"driver_pin_configs"};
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
        // The missing BIOS data (092) and available override (093) follow the retired IDs.
        const auto pending=plan.view()["pending"].toList();
        QVERIFY(pending.contains(92) && !pending.contains(93) && !pending.contains(94));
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
    void legacyConnectorHistory()
    {
        const auto h=reference();
        QVariantList history;
        for (int id : {17,18,20,90,91}) {
            auto old=observation(h,id,Done,Physical,"manual","legacy-note","old");
            old["manual"]=true;
            history << old;
        }
        const auto report=evaluate(h,history,{});
        for (int id : {17,18,20}) {
            const auto row=report.row(id);
            QCOMPARE(row["mode"].toString(),modes().at(int(Mode::Automatic)));
            QCOMPARE(row["stage"].toInt(),id==20?1:2);
            QVERIFY(!row["interactive"].toBool() && !row["manualAvailable"].toBool());
            QVERIFY(!row["answer"].toString().contains("legacy-note"));
            QVERIFY(row["proof"].toInt()!=Physical);
        }
        for (int id : {90,91}) QVERIFY(report.row(id).isEmpty());
        const auto checks=QJsonDocument::fromJson(report.serialize(h,true)).object()["checks"].toArray();
        QCOMPARE(checks.size(),catalog().size());
        for (int i=0;i<checks.size();++i) {
            const int id=catalog().at(i).id;
            QCOMPARE(checks.at(i).toObject()["id"].toInt(),id);
            QCOMPARE(report.row(id)["id"].toInt(),id);
        }
        const auto text=report.serialize(h,false);
        QVERIFY(!text.contains("090 ·") && !text.contains("091 ·"));
        QVERIFY(text.contains("100 ·") && text.contains("108 ·"));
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
        QCOMPARE(r.row(43)["state"].toInt(),int(Stale));
        QCOMPARE(r.row(43)["proof"].toInt(),int(Unknown));
        auto bytes = r.serialize(h,true);
        QVERIFY(!bytes.contains("private"));
        QCOMPARE(QJsonDocument::fromJson(bytes).object()["checks"].toArray().size(),106);
        QVERIFY(saved.clear());
        QVERIFY(EvidenceStore(h).history.isEmpty());
    }
};
QTEST_GUILESS_MAIN(AnalysisTest)
#include "analysis.moc"
