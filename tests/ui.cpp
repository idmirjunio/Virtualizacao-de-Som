#include "verification/answers.h"
#include <KPluginFactory>
#include <KQuickConfigModule>
#include <QApplication>
#include <QAbstractButton>
#include <QMessageBox>
#include <QQuickWindow>
#include <QQuickItem>
#include <QJSValue>
#include <QPointer>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QDir>
#include <QDebug>

#define CHECK(expr) do { if (!(expr)) { qCritical() << "Falha na linha" << __LINE__ << #expr; return 1; } } while (false)

// ListView delegates and popup controls can have a different QObject parent.
static QQuickItem *visibleItem(QQuickItem *parent, const QString &name)
{
    if (!parent->isVisible()) return nullptr;
    if (parent->objectName()==name) return parent;
    for (auto child : parent->childItems())
        if (auto found=visibleItem(child,name)) return found;
    return nullptr;
}

static QVariantMap dialogInfo(QObject *dialog)
{
    const auto info=dialog->property("info");
    return info.metaType()==QMetaType::fromType<QJSValue>() ? info.value<QJSValue>().toVariant().toMap() : info.toMap();
}

// A passive scan can start and finish within one turn of the event loop.
// Observe each notification so a brief disabled state cannot escape the test.
class RefreshWatch final : public QObject {
    Q_OBJECT
public:
    bool reading=false, refreshing=false;
    QStringList toggled;
public Q_SLOTS:
    void sample() {
        reading |= sender()->property("reading").toBool();
        refreshing |= sender()->property("refreshing").toBool();
    }
};

int main(int argc, char **argv)
{
    QTemporaryDir root;
    CHECK(root.isValid());
    for (auto k : {"HOME","XDG_RUNTIME_DIR","XDG_CONFIG_HOME","XDG_CACHE_HOME","XDG_STATE_HOME","PIPEWIRE_RUNTIME_DIR"})
        qputenv(k,root.path().toUtf8());
    for (auto k : {"PIPEWIRE_REMOTE","PIPEWIRE_CONFIG_DIR","PIPEWIRE_CONFIG_PREFIX","PIPEWIRE_CONFIG_NAME"})
        qunsetenv(k);
    QApplication app(argc,argv);
    QIcon::setThemeName("breeze");
    auto result = KQuickConfigModuleLoader::loadModule(KPluginMetaData(argv[1]));
    CHECK(result.plugin);
    std::unique_ptr<KQuickConfigModule> kcm(result.plugin);
    QQuickWindow win;
    win.resize(720,610);
    auto ui = kcm->mainUi();
    CHECK(ui);
    ui->setParentItem(win.contentItem());
    ui->setSize(win.size());
    win.show();
    auto wait = [&](){
        QTest::qWait(90);
        for (int i=0; i<100 && kcm->property("busy").toBool(); ++i) QTest::qWait(25);
    };
    kcm->load();
    wait();
    auto rows = [&](){ return kcm->property("devices").toList(); };
    auto click = [&](const char *name){
        auto *item=ui->findChild<QObject *>(name);
        if (!item || !item->property("enabled").toBool()) return false;
        return QMetaObject::invokeMethod(item,"click");
    };
    CHECK(rows().isEmpty() && !kcm->needsSave());
    CHECK(click("addDevice"));
    QTest::qWait(250);
    auto field = ui->findChild<QObject *>("nameField");
    CHECK(field && field->setProperty("text","Sala de gravação"));
    if (qEnvironmentVariableIsSet("KVIRT_UI_CAPTURE")) win.grabWindow().save(qEnvironmentVariable("KVIRT_UI_CAPTURE")+"/editor.png");
    CHECK(click("saveDraft"));
    QTest::qWait(200);
    CHECK(kcm->needsSave() && rows().size()==1);
    auto search = ui->findChild<QObject *>("analysisSearch");
    auto deviceSearch = ui->findChild<QObject *>("deviceSearch");
    auto analysis = kcm->property("analysis").value<QObject *>();
    CHECK(search && deviceSearch && analysis && !analysis->property("testing").toBool());
    auto visible = [&](const char *name){ return visibleItem(win.contentItem(),name); };
    auto idle = [&]{ return !analysis->property("reading").toBool() && !kcm->property("busy").toBool(); };
    auto stableDuringRefresh = [&](const QStringList &buttons, bool scan=true){
        CHECK(QTest::qWaitFor(idle,2500));
        CHECK(analysis->property("refreshing").isValid());
        RefreshWatch watch;
        CHECK(QObject::connect(analysis,SIGNAL(changed()),&watch,SLOT(sample())));
        QSignalSpy status(kcm.get(),SIGNAL(statusChanged()));
        QList<QPointer<QQuickItem>> original;
        for (const auto &name : buttons) {
            auto item=visibleItem(win.contentItem(),name);
            CHECK(item && item->isEnabled());
            original << item;
            QObject::connect(item,&QQuickItem::enabledChanged,&watch,[&watch,name]{ watch.toggled << name; });
        }
        // Same entry point as the five-second timer. No user-initiated analysis or audio test.
        CHECK(QMetaObject::invokeMethod(kcm.get(),"refresh"));
        CHECK(QTest::qWaitFor([&]{return (scan ? watch.reading : status.size()>=2) && idle();},2500));
        CHECK(!watch.refreshing);
        if (!watch.toggled.isEmpty()) qCritical() << "Botões que piscaram" << watch.toggled;
        CHECK(watch.toggled.isEmpty());
        for (int i=0;i<buttons.size();++i)
            CHECK(original[i] && visibleItem(win.contentItem(),buttons[i])==original[i]);
        return 0;
    };
    CHECK(stableDuringRefresh({"refreshDevices","addDevice"},false)==0);
    auto snapshot = [&](const QString &name){
        if (!qEnvironmentVariableIsSet("KVIRT_UI_CAPTURE")) return;
        QTest::qWait(80);
        win.grabWindow().save(qEnvironmentVariable("KVIRT_UI_CAPTURE")+"/"+name+QString::number(win.width())+".png");
    };
    auto reviewBatch = [&](bool scoped, bool initial=false) {
        const char *button=scoped?"runProfileTests":"runTests";
        CHECK(visible(button) && click(button));
        auto review=ui->findChild<QObject *>("batchReview");
        CHECK(review && QTest::qWaitFor([&]{
            return review->property("opened").toBool() && !review->property("waiting").toBool() && idle();
        },2500));
        auto start=visible("batchStart"), cancel=visible("batchCancel");
        auto capture=visible("batchCapture"), repeat=visible("batchRepeat");
        CHECK(start && cancel && capture && repeat);
        CHECK(!capture->property("checked").toBool() && !repeat->property("checked").toBool());
        const auto preview=dialogInfo(review);
        CHECK(preview.contains("scoped") && preview.value("scoped").toBool()==scoped);
        CHECK(start->isEnabled()==(preview.value("active").toInt()>0 && preview.value("reason").toString().isEmpty()));
        if (!scoped && repeat->isEnabled()) CHECK(stableDuringRefresh({"batchRepeat"})==0);
        snapshot(initial?"batch-initial":scoped?"batch-profile":"batch");
        // Exercise opt-in and cancellation only. Opening another review must reset both boxes.
        for (auto option : {capture,repeat}) {
            if (!option->isEnabled()) continue;
            CHECK(QMetaObject::invokeMethod(option,"click") && option->property("checked").toBool());
        }
        CHECK(QMetaObject::invokeMethod(cancel,"click"));
        CHECK(QTest::qWaitFor([&]{return !review->property("visible").toBool();},1000));
        CHECK(!analysis->property("testing").toBool() && analysis->property("batchResult").toMap().isEmpty());
        return 0;
    };
    deviceSearch->setProperty("text","Sala");
    for (int width : {720,390}) {
        win.resize(width,610);
        ui->setSize(win.size());
        CHECK(click("analysisTab"));
        wait();
        CHECK(QTest::qWaitFor(idle,2500));
        auto cards = analysis->property("cards").toStringList();
        if (!cards.isEmpty()) {
            const auto checks=analysis->property("checks").toList();
            CHECK(checks.size()==106);
            for (const auto &check : checks) {
                const auto row=check.toMap();
                const auto id=row.value("id").toInt();
                CHECK(id!=90 && id!=91);
                if (id==17 || id==18 || id==20) {
                    CHECK(row.value("mode")==analysis->property("modes").toStringList().first());
                    CHECK(!row.value("manualAvailable").toBool() && !row.value("interactive").toBool());
                }
            }
            // The default card and the HDA card can have different availability.
            if (width==720 && cards.size()>1 && analysis->property("index").toInt()>=0) {
                snapshot("summary-initial");
                CHECK(reviewBatch(false,true)==0);
            }
            for (int i=0;i<cards.size();++i) {
                if (!cards[i].contains("PCH")) continue;
                CHECK(QMetaObject::invokeMethod(analysis,"select",Q_ARG(int,i)));
                CHECK(QTest::qWaitFor(idle,2500));
                break;
            }
        }
        CHECK(!analysis->property("testing").toBool());
        snapshot("analysis");
        if (!cards.isEmpty()) {
            CHECK(!visible("analysisSearch") && !visible("manualSearch"));
            CHECK(stableDuringRefresh({"runTests","updateAnalysis"})==0);
            CHECK(reviewBatch(false)==0);
            CHECK(visible("manualTests") && click("manualTests"));
            auto manual=visible("manualSearch"), list=visible("manualList");
            CHECK(manual && list && list->property("count").toInt()>1);
            snapshot("manual");
            CHECK(manual->setProperty("text","015"));
            CHECK(QTest::qWaitFor([&]{return list->property("count").toInt()==1 && visible("manualStep15") && idle();},2000));
            auto step=visible("manualStep15");
            step->forceActiveFocus();
            QSignalSpy focus(step,&QQuickItem::focusChanged);
            CHECK(stableDuringRefresh({"manualStep15","updateAnalysis"})==0);
            CHECK(step->hasFocus() && focus.isEmpty() && manual->property("text")=="015");
            CHECK(QMetaObject::invokeMethod(step,"click"));
            auto dialog = ui->findChild<QObject *>("verification");
            CHECK(dialog && dialog->property("visible").toBool() && dialog->property("writing").toBool());
            CHECK(dialogInfo(dialog)["id"].toInt()==15);
            auto selectChoice=[&](const char *name,int index) {
                auto box=visible(name);
                return box && !box->property("editable").toBool()
                    && QMetaObject::invokeMethod(box,"activated",Q_ARG(int,index))
                    && box->property("currentIndex").toInt()==index;
            };
            auto submit=visible("verificationSubmit");
            CHECK(submit && !submit->isEnabled());
            CHECK(selectChoice("answerChoice0",2) && submit->isEnabled());
            snapshot("count-015-");
            CHECK(QMetaObject::invokeMethod(submit,"click"));
            CHECK(QTest::qWaitFor([&]{return !dialog->property("visible").toBool();},1000));
            CHECK(analysis->property("metrics").toList().first().toMap()["confirmed"].toString()=="3");
            // Simulate the end of each probe without playing audio or opening an input.
            for (int id : {43,82,49,84,87,43}) {
                const auto form=Kvirt::answerForm(id,{{"channels",2}}).view();
                CHECK(QMetaObject::invokeMethod(analysis,"ask",Q_ARG(int,id),Q_ARG(QString,QString("fixture")),Q_ARG(QVariantMap,form)));
                CHECK(dialog->property("visible").toBool() && !submit->isEnabled());
                if (id==43 || id==82 || id==87) {
                    auto first=visible("answerOption0_1");
                    CHECK(first && QMetaObject::invokeMethod(first,"click"));
                    if (id!=87) {
                        CHECK(!submit->isEnabled());
                        auto second=visible("answerOption1_0");
                        CHECK(second && QMetaObject::invokeMethod(second,"click"));
                        CHECK(first->property("checked").toBool());
                    }
                } else {
                    CHECK(selectChoice("answerChoice0",0) && !submit->isEnabled());
                    CHECK(selectChoice("answerChoice1",1));
                }
                CHECK(submit->isEnabled());
                if (id==49 || id==82) {
                    auto map=visible("mapContacts");
                    CHECK(map && QMetaObject::invokeMethod(map,"click") && !submit->isEnabled());
                    CHECK(selectChoice("contactChoice0",0) && !submit->isEnabled());
                    CHECK(selectChoice("contactChoice1",1) && submit->isEnabled());
                } else CHECK(!visible("mapContacts"));
                if (id==82 || id==49 || id==84) snapshot("choices-"+QString::number(id)+"-");
                CHECK(QMetaObject::invokeMethod(dialog,"close"));
            }
            for (int id : {17,18,20,90,91}) {
                CHECK(manual->setProperty("text",QString::number(id).rightJustified(3,'0')));
                CHECK(QTest::qWaitFor([&]{return list->property("count").toInt()==0;},1000));
                CHECK(QMetaObject::invokeMethod(dialog,"begin",Q_ARG(QVariant,QVariant(id))));
                CHECK(!dialog->property("visible").toBool());
            }
            CHECK(manual->setProperty("text",""));
            CHECK(visible("analysisBack") && click("analysisBack"));
            CHECK(visible("analysisDetails") && click("analysisDetails"));
            CHECK(visible("analysisSearch") && !visible("manualList"));
            snapshot("details");
            auto count=visible("analysisMatchCount");
            CHECK(count);
            for (const auto &term : {"090","091"}) {
                CHECK(search->setProperty("text",term));
                CHECK(count->property("text")=="0 / 106");
            }
            // Check labels and actions on both sides of the gaps in the catalogue.
            for (int id : {17,18,20,92,96,108}) {
                const auto term=QString::number(id).rightJustified(3,'0');
                CHECK(search->setProperty("text",term));
                const auto name="checkDetail"+QByteArray::number(id);
                CHECK(QTest::qWaitFor([&]{return visible(name.constData());},1000));
                CHECK(count->property("text")=="1 / 106");
                auto detail=visible(name.constData());
                auto label=detail->property("contentItem").value<QQuickItem *>();
                CHECK(label && label->property("text").toString().startsWith(term));
                CHECK(QMetaObject::invokeMethod(detail,"click"));
                const auto action="reviewCheck"+QByteArray::number(id);
                CHECK(bool(visible(action.constData()))==(id==96));
                if (id==96) {
                    CHECK(stableDuringRefresh({QString::fromLatin1(action)})==0);
                    CHECK(QMetaObject::invokeMethod(visible(action.constData()),"click"));
                    CHECK(dialog->property("visible").toBool() && dialogInfo(dialog)["id"].toInt()==96);
                    CHECK(QMetaObject::invokeMethod(dialog,"close"));
                }
                if (id==17 || id==18 || id==20) snapshot("auto-"+term+"-");
            }
            CHECK(search->setProperty("text",""));
            // Configure the listening test twice to verify defaults are restored on reopen.
            for (int id : {50,53,28,21,43,43,82,49,87}) {
                CHECK(QMetaObject::invokeMethod(dialog,"begin",Q_ARG(QVariant,QVariant(id))));
                CHECK(dialog->property("visible").toBool() && dialogInfo(dialog).value("id").toInt()==id);
                const bool listening=QList<int>{21,28,43,82}.contains(id);
                auto volume=visible("beepVolume"), repeat=visible("repeatBeeps");
                CHECK(bool(volume)==listening && bool(repeat)==listening);
                CHECK(!visible("beepPlays") && !visible("beepPause"));
                if (listening) {
                    CHECK(volume->property("from").toInt()==-60 && volume->property("to").toInt()==-20);
                    CHECK(volume->property("value").toInt()==-40 && !repeat->property("checked").toBool());
                }
                if (id==43) {
                    CHECK(volume->setProperty("value",-50) && volume->property("value").toInt()==-50);
                    CHECK(QMetaObject::invokeMethod(repeat,"click") && repeat->property("checked").toBool());
                    auto plays=visible("beepPlays"), pause=visible("beepPause");
                    CHECK(plays && pause && plays->property("value").toInt()==3 && pause->property("value").toInt()==2);
                    CHECK(plays->setProperty("value",4) && pause->setProperty("value",1));
                    CHECK(dialog->property("levelDb").toInt()==-50 && dialog->property("plays").toInt()==4
                        && dialog->property("pauseSeconds").toInt()==1);
                    const auto pcms=dialogInfo(dialog)["pcms"].toList();
                    if (!pcms.isEmpty()) {
                        auto name="testPcm"+QByteArray::number(pcms.first().toMap()["index"].toInt());
                        auto output=visible(name.constData());
                        CHECK(output && QMetaObject::invokeMethod(output,"click"));
                        CHECK(dialog->property("outputChannels").toInt()==2);
                    }
                    snapshot("beeps-043-");
                    CHECK(QMetaObject::invokeMethod(repeat,"click") && dialog->property("plays").toInt()==1);
                }
                if (id==50) snapshot("review");
                CHECK(QMetaObject::invokeMethod(dialog,"close"));
                CHECK(!analysis->property("testing").toBool());
            }
            CHECK(click("analysisBack"));
        } else {
            CHECK(!visible("runTests") || !visible("runTests")->isEnabled());
        }
        CHECK(click("retaskTab"));
        QTest::qWait(250);
        CHECK(stableDuringRefresh({"updateRetask"})==0);
        auto plan=analysis->property("retask").toMap();
        if (!cards.isEmpty() && plan["outputs"].toStringList().contains("Surround 5.1")) {
            const int profile=plan["outputs"].toStringList().indexOf("Surround 5.1");
            CHECK(QMetaObject::invokeMethod(analysis,"choose",Q_ARG(int,profile),Q_ARG(int,0)));
            plan=analysis->property("retask").toMap();
            if (plan.value("variants").toStringList().size()>=2) {
                CHECK(QMetaObject::invokeMethod(analysis,"chooseVariant",Q_ARG(int,1)));
            }
        }
        QTest::qWait(150);
        if (qEnvironmentVariableIsSet("KVIRT_UI_CAPTURE"))
            win.grabWindow().save(qEnvironmentVariable("KVIRT_UI_CAPTURE")+QString("/retask%1.png").arg(width));
        auto key=analysis->property("retask").toMap().value("key");
        if (key.isValid()) {
            auto map = ui->findChild<QObject *>("retaskPage");
            CHECK(map);
            CHECK(QMetaObject::invokeMethod(map,"pickPlug",Q_ARG(QVariant,QVariant(0))));
            CHECK(map->property("byJack").toBool());
            CHECK(QMetaObject::invokeMethod(map,"pickChannel",Q_ARG(QVariant,QVariant(0))));
            CHECK(!map->property("byJack").toBool() && map->property("wireIndex").toInt()==0);
            auto dialog=ui->findChild<QObject *>("verification");
            for (int id : {30,82}) {
                if (!analysis->property("retask").toMap()["pending"].toList().contains(id)) continue;
                CHECK(QMetaObject::invokeMethod(dialog,"openReview",Q_ARG(QVariant,QVariant(id)),Q_ARG(QVariant,QVariant(true))));
                QTest::qWait(90);
                CHECK(dialog->property("visible").toBool());
                if (qEnvironmentVariableIsSet("KVIRT_UI_CAPTURE"))
                    win.grabWindow().save(qEnvironmentVariable("KVIRT_UI_CAPTURE")+QString("/retask-%1-%2.png").arg(id).arg(width));
                CHECK(QMetaObject::invokeMethod(dialog,"close"));
            }
            CHECK(click("retaskRequirements"));
            QTest::qWait(150);
            auto list=ui->findChild<QObject *>("profileRequirements");
            CHECK(list && list->property("visible").toBool() && list->property("count").toInt()>0);
            if (qEnvironmentVariableIsSet("KVIRT_UI_CAPTURE"))
                win.grabWindow().save(qEnvironmentVariable("KVIRT_UI_CAPTURE")+QString("/needed%1.png").arg(width));
            CHECK(reviewBatch(true)==0);
            CHECK(click("returnToRetask"));
            CHECK(analysis->property("retask").toMap().value("key")==key);
        }
        CHECK(!analysis->property("testing").toBool());
        CHECK(click("analysisTab"));
        if (!cards.isEmpty()) {
            CHECK(visible("analysisDetails") && click("analysisDetails"));
            CHECK(visible("analysisSearch") && search->setProperty("text","PCM"));
        }
        QTest::qWait(100);
        CHECK(click("devicesTab"));
        CHECK(kcm->needsSave() && rows().size()==1 && deviceSearch->property("text")=="Sala");
        CHECK(click("analysisTab"));
        if (!cards.isEmpty()) {
            CHECK(visible("analysisSearch") && search->property("text")=="PCM");
            CHECK(search->setProperty("text","") && click("analysisBack"));
        }
        CHECK(click("devicesTab"));
    }
    win.resize(720,610);
    ui->setSize(win.size());
    deviceSearch->setProperty("text","");
    kcm->load();
    wait();
    CHECK(rows().isEmpty() && !kcm->needsSave());
    QString error;
    CHECK(QMetaObject::invokeMethod(kcm.get(),"edit",Q_RETURN_ARG(QString,error),Q_ARG(QString,QString()),
        Q_ARG(QString,"Estúdio"),Q_ARG(bool,true),Q_ARG(int,1),Q_ARG(QStringList,QStringList{"serial:teste"})));
    CHECK(error.isEmpty() && kcm->needsSave());
    auto answer = [](QMessageBox::StandardButton choice){
        QTimer::singleShot(40,[choice]{
            if (auto *box=qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
                box->button(choice)->click();
        });
    };
    answer(QMessageBox::Cancel);
    kcm->save();
    CHECK(kcm->needsSave());
    answer(QMessageBox::Yes);
    kcm->save();
    wait();
    CHECK(!kcm->needsSave() && kcm->property("pending").toBool());
    kcm->load();
    wait();
    CHECK(rows().size()==1 && rows().first().toMap().value("mic").toBool());
    CHECK(kcm->property("cards").toList().size()==1);
    if (qEnvironmentVariableIsSet("KVIRT_UI_CAPTURE")) {
        QTest::qWait(350);
        win.grabWindow().save(qEnvironmentVariable("KVIRT_UI_CAPTURE")+"/list.png");
    }
    CHECK(QMetaObject::invokeMethod(kcm.get(),"restore"));
    CHECK(kcm->needsSave() && rows().isEmpty());
    ui->setParentItem(nullptr);
    return 0;
}

#include "ui.moc"
