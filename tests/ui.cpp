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
        auto info=review->property("info");
        if (info.metaType()==QMetaType::fromType<QJSValue>()) info=info.value<QJSValue>().toVariant();
        const auto preview=info.toMap();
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
            CHECK(analysis->property("checks").toList().size()==108);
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
            CHECK(QMetaObject::invokeMethod(dialog,"close"));
            CHECK(manual->setProperty("text",""));
            CHECK(visible("analysisBack") && click("analysisBack"));
            CHECK(visible("analysisDetails") && click("analysisDetails"));
            CHECK(visible("analysisSearch") && !visible("manualList"));
            snapshot("details");
            for (int id : {50,53,28}) {
                CHECK(QMetaObject::invokeMethod(dialog,"begin",Q_ARG(QVariant,QVariant(id))));
                QTest::qWait(70);
                CHECK(dialog->property("visible").toBool());
                if (id==50 && qEnvironmentVariableIsSet("KVIRT_UI_CAPTURE"))
                    win.grabWindow().save(qEnvironmentVariable("KVIRT_UI_CAPTURE")+QString("/review%1.png").arg(width));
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
