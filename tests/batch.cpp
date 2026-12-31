#include "analysis/controller.h"
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using namespace Kvirt;

static Hardware card()
{
    Hardware h;
    h.index=2;
    h.key="fixture";
    h.token="selected";
    h.config="profile";
    h.pcms={{0,0,false,"Out","closed"},{0,1,false,"Out","closed"},{0,0,true,"In","closed"}};
    h.topology.nodes["a"].type="Audio Output";
    h.topology.nodes["b"].type="Audio Input";
    return h;
}

// No real audio device is used. A fake inventory drives the actual asynchronous controller.
struct Fixture {
    QTemporaryDir files;
    QList<int> calls;
    std::atomic<int> current{0};
    int pauseAt=0, blockedAt=0, failAt=0;
    bool noFormat=false;
    bool invalidRequest=false;

    void write(const QString &path,const QByteArray &value) {
        QFile f(files.path()+path);
        QVERIFY(QDir().mkpath(QFileInfo(f).absolutePath()));
        QVERIFY(f.open(QIODevice::WriteOnly));
        QCOMPARE(f.write(value),value.size());
    }
    void prepare() {
        QVERIFY(files.isValid());
        qputenv("XDG_STATE_HOME",files.path().toUtf8());
        write("/proc/asound/card0/id","Fixture");
        write("/sys/class/sound/card0/device/uevent","DEVTYPE=usb_interface\nPRODUCT=1/2/3");
        write("/proc/asound/card0/stream0","USB\nPlayback:\n Interface 1\n Channels: 2\nCapture:\n Interface 2\n Channels: 1");
        for (QString suffix : {"0p","0c"}) {
            const auto base="/proc/asound/card0/pcm"+suffix;
            write(base+"/info","name: USB");
            write(base+"/sub0/status","closed");
        }
    }
    AnalysisController::Runner runner() {
        return [this](Hardware h,Request req,std::atomic_bool &stop,QList<PcmFormat> *formats) {
            calls << req.id;
            current=req.id;
            invalidRequest |= !req.batch || !batchable(req.id) || !req.nodes.isEmpty() ||
                req.capture!=(req.selected.size()==2) || req.selected.isEmpty();
            for (int i : req.selected) {
                invalidRequest |= h.pcms[i].capture && !req.capture;
                if (req.id==53 && !noFormat) *formats << PcmFormat{i,req.widths[i],44100,"S24_3LE"};
                if (req.id!=53) invalidRequest |= req.rate!=44100 || req.formats[i]!="S24_3LE";
            }
            while (req.id==pauseAt && !stop) QThread::msleep(2);
            const State state=stop?Cancelled:req.id==blockedAt?Blocked:req.id==failAt?Failed:
                req.id==59 || noFormat?Partial:Done;
            QVariantList rows;
            const auto ids=req.id==53 ? QList<int>{53,56,57,58} : QList<int>{req.id};
            for (int id : ids) {
                auto record=observation(h,id,state,state==Done?Observed:Unknown,"ALSA","test","session");
                if (id==req.id && !req.route.isEmpty()) {
                    record["route"]=req.route;
                    record["board"]=h.key;
                }
                rows << record;
            }
            return rows;
        };
    }
};

class BatchTest : public QObject {
    Q_OBJECT
private Q_SLOTS:
    void initTestCase() {
        for (const auto key : {"PIPEWIRE_REMOTE","PIPEWIRE_CONFIG_DIR","PIPEWIRE_CONFIG_PREFIX","PIPEWIRE_CONFIG_NAME"})
            qunsetenv(key);
    }
    void eligibility() {
        auto h=card();
        auto output=planBatch(h,{},{},false,false,{});
        QCOMPARE(output.stages,QList<int>({53,88}));
        QCOMPARE(output.negotiation.selected,QList<int>({0}));
        QVERIFY(output.captureAvailable && !output.negotiation.capture);
        auto duplex=planBatch(h,{},{},true,false,{});
        QCOMPARE(duplex.stages,QList<int>({53,12,50,55,59,88}));
        QCOMPARE(duplex.negotiation.selected,QList<int>({0,2}));
        QCOMPARE(duplex.count(),9);
        QCOMPARE(duplex.preview("test",true,false)["steps"].toStringList().size(),6);
        int checks=0;
        for (const auto &c : catalog()) if (batchable(c.id)) {
            QVERIFY(c.mode==Mode::Authorized && !needsHelper(c.id));
            ++checks;
        }
        QCOMPARE(checks,9);
        h.busy=true;
        QVERIFY(!planBatch(h,{},{},true,false,{}).reason.isEmpty());
        h.busy=false;
        h.ambiguous=true;
        QVERIFY(planBatch(h,{},{},true,false,{}).stages.isEmpty());
        h.ambiguous=false;
        h.session.locked=true;
        QVERIFY(planBatch(h,{},{},true,false,{}).stages.isEmpty());
        auto &iface=h.session.interfaces["0"];
        iface.pcm="0";
        iface.expected=9;
        for (int i=0;i<9;++i) iface.ports[i]=QString::number(i);
        auto locked=planBatch(h,{},{},true,false,{});
        QCOMPARE(locked.negotiation.selected,QList<int>{0});
        QCOMPARE(locked.negotiation.widths[0],9);
        QVERIFY(!locked.captureAvailable);
    }
    void negotiation() {
        auto h=card();
        auto req=planBatch(h,{},{},true,false,{}).negotiation;
        QList<PcmFormat> formats{{0,1,48000,"S16_LE"},{0,2,44100,"S32_LE"},{2,1,96000,"S24_LE"}};
        QVERIFY(selectFormats(h,req,formats).selected.isEmpty());
        formats << PcmFormat{2,2,44100,"S24_LE"} << PcmFormat{2,2,48000,"S16_LE"};
        auto selected=selectFormats(h,req,formats);
        QCOMPARE(selected.rate,44100);
        QCOMPARE(selected.formats[0],"S32_LE");
        QCOMPARE(selected.formats[2],"S24_LE");
        req.route="retask";
        req.widths[0]=6;
        QVERIFY(selectFormats(h,req,formats).selected.isEmpty());
        // These invalid requests are stopped before opening any PCM.
        std::atomic_bool stop{false};
        req.capture=false;
        QCOMPARE(probe(h,req,stop).state,Blocked);
        req.capture=true;
        req.id=88;
        QCOMPARE(probe(h,req,stop).state,Blocked);
        req.id=30;
        QCOMPARE(probe(h,req,stop).state,Blocked);
        stop=true;
        req.id=53;
        auto result=runSession(h,req,stop,&formats);
        QCOMPARE(result.first().toMap()["state"].toInt(),int(Cancelled));
        QVERIFY(formats.isEmpty());
    }
    void runAndReuse() {
        Fixture f;
        f.prepare();
        AnalysisController c(AlsaInventory(f.files.path()),f.runner());
        QSignalSpy questions(&c,&AnalysisController::ask);
        c.activate(true);
        QTRY_VERIFY(!c.reading());
        const auto preview=c.batch();
        QCOMPARE(preview["active"].toInt(),5);
        const auto token=preview["token"].toString();
        c.startBatch(token,true,false,{});
        QVERIFY(!c.testing());
        c.startBatch(token,false,false,{});
        QVERIFY(c.testing());
        QVERIFY(c.batchProgress()>=0);
        QTRY_VERIFY(!c.testing() && !c.reading());
        QCOMPARE(f.calls,QList<int>({53,88}));
        QVERIFY(!f.invalidRequest);
        QCOMPARE(c.batch()["active"].toInt(),0);
        QCOMPARE(c.batch()["reused"].toInt(),5);
        QCOMPARE(c.previewBatch(false,true,{})["active"].toInt(),5);
        c.startBatch(token,false,false,{});
        QVERIFY(!c.testing());
        auto duplex=c.previewBatch(true,false,{});
        QCOMPARE(duplex["active"].toInt(),8);
        c.startBatch(duplex["token"].toString(),true,false,{});
        QTRY_VERIFY(!c.testing() && !c.reading());
        QCOMPARE(f.calls,QList<int>({53,88,53,50,55,59,88}));
        QVERIFY(!f.invalidRequest);
        QCOMPARE(c.previewBatch(true,false,{})["active"].toInt(),1);
        QCOMPARE(c.previewBatch(true,false,{})["reused"].toInt(),7);
        QCOMPARE(c.batch()["reused"].toInt(),5);
        QVERIFY(c.batchResult()["summary"].toString().contains("parcial"));
        QCOMPARE(questions.size(),0);
        c.clear();
        QCOMPARE(c.batch()["active"].toInt(),5);
    }
    void validity() {
        auto h=card();
        const auto base=planBatch(h,{},{},false,false,{}).negotiation;
        QVariantList history;
        for (int id : {53,56,57,58})
            history << observation(h,id,Done,Observed,"ALSA","parameters","one");
        tagResults(h,base,{{0,2,48000,"S16_LE"}},history);
        auto plan=planBatch(h,history,{},false,false,{});
        QCOMPARE(plan.reused,4);
        QCOMPARE(plan.stages,QList<int>({88}));
        auto flow=plan.flow;
        flow.id=88;
        QVariantList successful{observation(h,88,Done,Observed,"ALSA","ok","two")};
        tagResults(h,flow,{},successful);
        history << successful;
        QVERIFY(planBatch(h,history,{},false,false,{}).stages.isEmpty());
        const auto json=evaluate(h,history,{}).serialize(h,true);
        QVERIFY(!json.contains("pcmSelection") && !json.contains("batchKey"));
        const auto oldConfig=h.config;
        h.config="other";
        QCOMPARE(planBatch(h,history,{},false,false,{}).reused,0);
        h.config=oldConfig;
        h.key="different-board";
        QCOMPARE(planBatch(h,history,{},false,false,{}).reused,0);
        h.key="fixture";
        auto wrong=history[1].toMap();
        wrong["session"]="different-measurement";
        history[1]=wrong;
        QCOMPARE(planBatch(h,history,{},false,false,{}).reused,0);
    }
    void authorizationExpires() {
        Fixture f;
        f.prepare();
        AnalysisController c(AlsaInventory(f.files.path()),f.runner());
        c.activate(true);
        QTRY_VERIFY(!c.reading());
        const auto token=c.previewBatch(false,true,{})["token"].toString();
        f.write("/proc/asound/card0/pcm0p/info","name: Changed");
        c.refresh();
        QTRY_VERIFY(!c.reading());
        c.startBatch(token,false,true,{});
        QVERIFY(!c.testing() && f.calls.isEmpty());
        const auto newToken=c.previewBatch(false,true,{})["token"].toString();
        c.startBatch(newToken,false,true,{});
        QTRY_VERIFY(!c.testing() && !c.reading());
        QCOMPARE(f.calls,QList<int>({53,88}));
        c.startBatch(newToken,false,true,{});
        QVERIFY(!c.testing());
        c.startBatch(c.previewBatch(false,true,{})["token"].toString(),false,true,{});
        QTRY_VERIFY(!c.testing() && !c.reading());
        QCOMPARE(f.calls,QList<int>({53,88,53,88}));
    }
    void clickDuringPoll() {
        Fixture f;
        f.prepare();
        AnalysisController c(AlsaInventory(f.files.path()),f.runner());
        c.activate(true);
        QVERIFY(c.refreshing());
        QTRY_VERIFY(!c.reading());
        const auto token=c.batch()["token"].toString();
        c.update({});
        QVERIFY(c.reading() && !c.refreshing());
        c.startBatch(token,false,false,{});
        QVERIFY(c.testing() && !c.progress().isEmpty());
        c.stop();
        QTRY_VERIFY(!c.reading() && !c.testing());
        QVERIFY(f.calls.isEmpty());

        c.update({});
        c.update({}); // A second pass was queued before the click.
        c.startBatch(token,false,false,{});
        QTRY_VERIFY(!c.reading() && !c.testing());
        QCOMPARE(f.calls,QList<int>({53,88}));
        const auto retry=c.previewBatch(false,true,{})["token"].toString();
        f.write("/proc/asound/card0/pcm0p/info","name: Changed");
        c.update({});
        c.startBatch(retry,false,true,{});
        QTRY_VERIFY(!c.reading() && !c.testing());
        QCOMPARE(f.calls,QList<int>({53,88}));
        QVERIFY(!c.message().isEmpty());
    }
    void individualDuringPoll() {
        Fixture f;
        f.prepare();
        AnalysisController c(AlsaInventory(f.files.path()),[&](Hardware h,Request req,std::atomic_bool &,QList<PcmFormat> *){
            f.calls << req.id;
            return QVariantList{observation(h,req.id,Done,Observed,"ALSA","ok","single")};
        });
        c.activate(true);
        QTRY_VERIFY(!c.reading());
        const auto info=c.review(88);
        QVariantList outputs;
        for (auto pcm : info["pcms"].toList())
            if (!pcm.toMap()["capture"].toBool()) outputs << pcm.toMap()["index"];
        QCOMPARE(outputs.size(),1);
        c.update({});
        c.start(88,info["token"].toString(),outputs,{},{},48000,false);
        QVERIFY(c.testing());
        QTRY_VERIFY(!c.reading() && !c.testing());
        QCOMPARE(f.calls,QList<int>({88}));
        c.update({});
        c.refresh();
        QVERIFY(c.refreshing());
        c.start(88,c.review(88)["token"].toString(),outputs,{},{},48000,false);
        QVERIFY(!c.testing());
        QTRY_VERIFY(!c.reading() && !c.refreshing());
        QCOMPARE(f.calls,QList<int>({88}));
    }
    void connectorReview() {
        Fixture f;
        f.prepare();
        AlsaInventory inventory(f.files.path());
        const auto cards=inventory.cards({});
        QCOMPARE(cards.size(),1);
        auto h=cards.first();
        inventory.inspect(h,nullptr);
        EvidenceStore prior(h);
        prior.history << observation(h,91,Partial,Unknown,"manual","old reference","old");
        QVERIFY(prior.save());
        AnalysisController c(inventory,f.runner());
        QSignalSpy questions(&c,&AnalysisController::ask);
        c.activate(true);
        QTRY_VERIFY(!c.reading());
        const auto count=c.review(15);
        QVERIFY(count["manual"].toBool());
        const auto token=count["token"].toString();
        QVERIFY(!token.isEmpty());
        for (int id : {0,17,18,20,90,91,109}) {
            QVERIFY(c.review(id).isEmpty());
            QVERIFY(c.reviewProfile(id).isEmpty());
            c.start(id,token,{0},{},{},48000,false);
            c.answer(id,token,{1},false);
            c.answer(id,token,{},true);
            QVERIFY(!c.testing());
        }
        QCOMPARE(c.review(96)["id"].toInt(),96);
        QCOMPARE(c.review(99)["id"].toInt(),99);
        for (const auto &invalid : QVariantList{0,-1,257,"3",1.5}) c.answer(15,token,{invalid},false);
        QCOMPARE(EvidenceStore(h).history.size(),1);
        c.answer(15,token,{3},false);
        c.refresh();
        QTRY_VERIFY(!c.reading());
        const auto saved=EvidenceStore(h).history;
        QCOMPARE(saved.size(),2);
        QCOMPARE(saved.first().toMap()["answer"].toString(),"old reference");
        QCOMPARE(saved.last().toMap()["id"].toInt(),15);
        QCOMPARE(saved.last().toMap()["proof"].toInt(),int(Physical));
        QCOMPARE(c.metrics().first().toMap()["confirmed"].toString(),"3");
        c.answer(15,c.review(15)["token"].toString(),{2},false);
        QCOMPARE(c.metrics().first().toMap()["confirmed"].toString(),"2");
        QVERIFY(f.calls.isEmpty() && questions.isEmpty());
    }
    void structuredAnswer() {
        Fixture f;
        f.prepare();
        AnalysisController c(AlsaInventory(f.files.path()),[](Hardware h,Request req,std::atomic_bool &,QList<PcmFormat> *) {
            auto m=observation(h,req.id,Partial,Observed,"ALSA","sample","session");
            m["channels"]=2;
            m["expected"]=QVariantList{2,1};
            return QVariantList{m};
        });
        QSignalSpy ask(&c,&AnalysisController::ask);
        c.activate(true);
        QTRY_VERIFY(!c.reading());
        const auto info=c.review(43);
        const auto output=info["pcms"].toList().first().toMap()["index"];
        c.start(43,info["token"].toString(),{output},{},{},48000,false);
        QTRY_VERIFY(ask.size()==1 && !c.reading());
        const auto args=ask.takeFirst();
        const auto token=args[1].toString();
        const auto form=args[2].toMap();
        QCOMPARE(form["rows"].toStringList().size(),2);
        QVERIFY(!form.contains("expected"));
        const auto row=[&] { for (const auto &item : c.checks())
            if (item.toMap()["id"].toInt()==43) return item.toMap();
            return QVariantMap{}; };
        QVERIFY(!row().contains("expected"));
        c.answer(43,token,{2},false);
        c.answer(43,token,{2,3},false);
        c.answer(43,token,{2,1},false,{0,1});
        QCOMPARE(row()["state"].toInt(),int(Partial));
        c.answer(43,token,{2,1},false);
        QCOMPARE(row()["state"].toInt(),int(Done));
        QCOMPARE(row()["proof"].toInt(),int(Physical));
        c.answer(43,token,{1,2},false);
        QCOMPARE(row()["choices"].toList(),QVariantList({2,1}));
    }
    void plugCheck() {
        const QStringList empty{"Front Jack #0 = 0","Rear Jack = 0"};
        const QStringList front{"Front Jack #0 = 1","Rear Jack = 0"};
        const QStringList both{"Front Jack #0 = 1","Rear Jack = 1"};
        PlugCheck check;
        check.observe(empty,front);
        QVERIFY(check.detected.isEmpty());
        check.observe(front,empty);
        QCOMPARE(check.detected,QSet<QString>{"Front Jack #0"});
        Hardware h;
        h.controls=empty;
        auto sensor=evaluate(h,{},{},check.detected).row(20);
        QCOMPARE(sensor["state"].toInt(),int(Done));
        QCOMPARE(sensor["proof"].toInt(),int(Observed));
        QVERIFY(sensor["answer"].toString().contains("Front Jack #0 · desconectado"));
        QVERIFY(sensor["answer"].toString().contains("conexão e retirada"));
        check.observe(empty,{});
        QVERIFY(check.detected.isEmpty());

        check.observe(front,both); // Rear inserted, front already present.
        const QStringList rear{"Front Jack #0 = 0","Rear Jack = 1"};
        check.observe(both,rear);
        QVERIFY(check.detected.isEmpty());
        check.observe(rear,{});
        QVERIFY(check.inserted.isEmpty());
        check.observe({},both);
        check.observe(both,empty);
        QVERIFY(check.detected.isEmpty());
    }
    void unreadableSensors() {
        Hardware h;
        h.controls={"Front Jack #0 = 1","Front Jack #0 = 0","Rear Jack = 2",
                    "Jack Mode #0 = 1","Jack Detect #0 = 1","Speaker Phantom Jack #0 = 1"};
        const auto states=jackStates(h.controls);
        QCOMPARE(states.size(),3);
        QVERIFY(!states.value("Speaker Phantom Jack #0").has_value());
        QVERIFY(!states.value("Front Jack #0").has_value());
        QVERIFY(!states.value("Rear Jack").has_value());
        const auto unknown=evaluate(h,{},{}).row(20);
        QCOMPARE(unknown["state"].toInt(),int(Partial));
        QCOMPARE(unknown["proof"].toInt(),int(Unknown));
        h.controls << "Line Out Jack #0 = 1";
        const auto mixed=evaluate(h,{},{}).row(20);
        QCOMPARE(mixed["state"].toInt(),int(Partial));
        QCOMPARE(mixed["proof"].toInt(),int(Observed));
        QVERIFY(mixed["answer"].toString().contains("estado desconhecido"));
        h.controls={"Headphone Mic Phantom Jack #0 = 1","Line Out Front Phantom Jack #0 = 0"};
        const auto phantom=evaluate(h,{},{}).row(20);
        QCOMPARE(phantom["state"].toInt(),int(Partial));
        QCOMPARE(phantom["proof"].toInt(),int(Unknown));
        QVERIFY(phantom["answer"].toString().contains("driver não informa"));
        QVERIFY(!phantom["answer"].toString().contains("· conectado"));
        QVERIFY(!phantom["manualAvailable"].toBool());
    }
    void beepPreview() {
        AnalysisController c;
        QCOMPARE(c.beepPreview(43,2,-45,3,2)["seconds"].toInt(),6);
        QCOMPARE(c.beepPreview(43,2,-60,1,1)["seconds"].toInt(),4);
        for (int id : {20,42,87,88,89}) QVERIFY(c.beepPreview(id,2,-40,1,2).isEmpty());
        QVERIFY(c.beepPreview(43,0,-40,1,2).isEmpty());
        QVERIFY(c.beepPreview(43,probeBudget+1,-40,1,2).isEmpty());
        for (const auto options : QList<Beeps>{{-19,1,2},{-45,0,2},{-45,3,6}}) {
            const auto info=c.beepPreview(43,2,options.levelDb,options.plays,options.pauseSeconds);
            QVERIFY(!info["reason"].toString().isEmpty());
            QVERIFY(!info.contains("seconds"));
        }
        QVERIFY(!c.beepPreview(28,2,-45,4,3)["reason"].toString().isEmpty());
    }
    void liveBeepsDuringPoll() {
        Fixture f;
        f.prepare();
        std::atomic_int heard{0};
        AnalysisController c(AlsaInventory(f.files.path()),[&](Hardware h,Request req,std::atomic_bool &stop,QList<PcmFormat> *) {
            f.calls << req.id;
            f.invalidRequest=req.beeps!=Beeps{-45,3,2} || !req.liveLevel;
            while (req.liveLevel && !stop) {
                heard=req.liveLevel->load();
                QThread::msleep(2);
            }
            return QVariantList{observation(h,req.id,Cancelled,Unknown,"ALSA","cancelled","single")};
        });
        c.activate(true);
        QTRY_VERIFY(!c.reading());
        const auto info=c.review(43);
        QVERIFY(info["beeps"].toBool());
        QVERIFY(!c.review(42)["beeps"].toBool());
        const auto pcms=info["pcms"].toList();
        QCOMPARE(pcms.size(),1);
        QSignalSpy levels(&c,&AnalysisController::beepLevelChanged);
        c.update({});
        QVERIFY(c.reading() && !c.refreshing());
        c.start(43,info["token"].toString(),{pcms.first().toMap()["index"]},{},{},48000,false,-45,3,2);
        QVERIFY(c.testing() && !c.beeping());
        QTRY_COMPARE(heard.load(),-45);
        QVERIFY(c.beeping());
        QCOMPARE(c.beepLevel(),-45);
        c.setBeepLevel(-19);
        QCOMPARE(c.beepLevel(),-45);
        c.setBeepLevel(-30);
        QTRY_COMPARE(heard.load(),-30);
        QCOMPARE(c.beepLevel(),-30);
        c.stop();
        QTRY_VERIFY(!c.testing() && !c.reading());
        QVERIFY(!c.beeping());
        c.setBeepLevel(-20);
        QCOMPARE(c.beepLevel(),Beeps{}.levelDb);
        QCOMPARE(levels.count(),3);
        QCOMPARE(f.calls,QList<int>{43});
        QVERIFY(!f.invalidRequest);
    }
    void cancelAndResume() {
        Fixture f;
        f.prepare();
        f.pauseAt=50;
        AnalysisController c(AlsaInventory(f.files.path()),f.runner());
        c.activate(true);
        QTRY_VERIFY(!c.reading());
        c.startBatch(c.previewBatch(true,false,{})["token"].toString(),true,false,{});
        QTRY_COMPARE(f.current.load(),50);
        c.activate(false);
        QVERIFY(c.testing() && c.batchProgress()>0 && !c.progress().isEmpty());
        c.stop();
        QTRY_VERIFY(!c.testing());
        QVERIFY(c.batchResult()["cancelled"].toBool());
        QCOMPARE(f.calls,QList<int>({53,50}));
        QCOMPARE(c.previewBatch(true,false,{})["reused"].toInt(),4);
        QCOMPARE(c.previewBatch(true,false,{})["active"].toInt(),4);
        f.pauseAt=0;
        c.startBatch(c.previewBatch(true,false,{})["token"].toString(),true,false,{});
        QTRY_VERIFY(!c.testing());
        QCOMPARE(f.calls,QList<int>({53,50,50,55,59,88}));
        QVERIFY(!f.invalidRequest);
    }
    void failures() {
        for (int scenario : {0,1,2}) {
            Fixture f;
            f.prepare();
            if (scenario==0) f.failAt=50;
            if (scenario==1) f.blockedAt=50;
            if (scenario==2) f.noFormat=true;
            AnalysisController c(AlsaInventory(f.files.path()),f.runner());
            c.activate(true);
            QTRY_VERIFY(!c.reading());
            c.startBatch(c.previewBatch(true,false,{})["token"].toString(),true,false,{});
            QTRY_VERIFY(!c.testing() && !c.reading());
            if (scenario==0) QCOMPARE(f.calls,QList<int>({53,50,55,59,88}));
            if (scenario==1) QCOMPARE(f.calls,QList<int>({53,50}));
            if (scenario==2) QCOMPARE(f.calls,QList<int>({53}));
            QVERIFY(!c.batchResult().isEmpty());
        }
    }
    void resolveBeforeProfile() {
        for (bool resolved : {false,true}) {
            Fixture f;
            f.prepare();
            f.write("/proc/asound/card0/pcm2p/info","name: Alt");
            f.write("/proc/asound/card0/pcm2p/sub0/status","closed");
            QByteArray codec="Address: 1\n";
            for (int i=0;i<3;++i) {
                const auto dac="0x0"+QByteArray::number(i+2);
                codec+="Node "+dac+" [Audio Output] wcaps 0x41d: Stereo\n";
                if (i!=1) codec+=" Device: name=Analog, device="+QByteArray::number(i)+"\n";
                codec+=" Converter: stream=0, channel=0\n";
                codec+="Node 0x1"+QByteArray::number(i+4)+" [Pin Complex] wcaps 0x1: Stereo\n";
                codec+=" Pincap 0x10: OUT\n Pin Default 0x0: [Jack] Line Out at Ext Rear\n";
                codec+=" Pin-ctls: 0x40: OUT\n Connection: 1\n "+dac+"\n";
            }
            f.write("/proc/asound/card0/codec#1",codec);
            AnalysisController c(AlsaInventory(f.files.path()),[&](Hardware h,Request req,std::atomic_bool &,QList<PcmFormat> *formats) {
                f.calls << req.id;
                f.invalidRequest |= !req.batch || req.capture;
                for (int i : req.selected) {
                    f.invalidRequest |= h.pcms[i].capture;
                    if (req.id==53) *formats << PcmFormat{i,req.widths[i],48000,"S16_LE"};
                }
                auto m=observation(h,req.id,Done,Observed,"ALSA","test","session");
                if (req.id==54) {
                    m["board"]=h.key;
                    m["testedOutputs"]=true;
                    if (resolved) m["pcmMap"]=encodeBindings({{"1/0x02",{0,1,0,2,4,false}},{"1/0x03",{0,1,2,2,4,false}}});
                    else { m["state"]=Partial; m["proof"]=Unknown; }
                }
                return QVariantList{m};
            });
            c.activate(true);
            QTRY_VERIFY(!c.reading());
            const auto i=c.retask()["outputs"].toStringList().indexOf("Surround 5.1");
            QVERIFY(i>0);
            c.choose(i,0);
            const auto key=c.retask()["key"].toString();
            auto preview=c.previewBatch(false,false,key);
            QVERIFY(preview["resolving"].toBool() && preview["reason"].toString().isEmpty());
            c.startBatch(preview["token"].toString(),false,false,key);
            QTRY_VERIFY(!c.testing() && !c.reading());
            QVERIFY(!f.invalidRequest);
            if (resolved) {
                QCOMPARE(f.calls,QList<int>({54,53,55,59,88}));
                QVERIFY(!c.retask()["pending"].toList().contains(54));
                QVERIFY(c.reviewProfile(82)["reason"].toString().isEmpty());
                QCOMPARE(c.batchResult()["scopeKey"],c.retask()["key"]);
            } else {
                QCOMPARE(f.calls,QList<int>{54});
                QVERIFY(c.retask()["pending"].toList().contains(54));
            }
        }
    }
    void profileOnly() {
        Fixture f;
        f.prepare();
        AnalysisController c(AlsaInventory(f.files.path()),f.runner());
        c.activate(true);
        QTRY_VERIFY(!c.reading());
        const auto key=c.retask()["key"].toString();
        QVERIFY(!key.isEmpty());
        auto initial=c.previewBatch(false,false,key);
        c.choose(1,1);
        c.startBatch(initial["token"].toString(),false,false,key);
        QVERIFY(!c.testing());
        const auto combined=c.retask()["key"].toString();
        QVERIFY(!combined.isEmpty() && combined!=key);
        QVERIFY(!c.previewBatch(false,false,combined)["reason"].toString().isEmpty());
        c.startBatch(c.previewBatch(true,false,combined)["token"].toString(),true,false,combined);
        QTRY_VERIFY(!c.testing() && !c.reading());
        QCOMPARE(f.calls,QList<int>({53,50,88}));
        QVERIFY(!f.invalidRequest);
        QCOMPARE(c.previewBatch(true,false,combined)["active"].toInt(),0);
        QVERIFY(c.retask()["pending"].toList().contains(82));
        QVERIFY(!c.retask()["pending"].toList().contains(88));
        QCOMPARE(c.previewBatch(true,false,{})["reused"].toInt(),0);
        QCOMPARE(c.previewBatch(true,true,combined)["active"].toInt(),6);
    }
};
QTEST_GUILESS_MAIN(BatchTest)
#include "batch.moc"
