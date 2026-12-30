#include <KPluginFactory>
#include <KQuickConfigModule>
#include <QApplication>
#include <QAbstractButton>
#include <QMessageBox>
#include <QQuickWindow>
#include <QQuickItem>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QDir>
#include <QDebug>

#define CHECK(expr) do { if (!(expr)) { qCritical() << "Falha na linha" << __LINE__ << #expr; return 1; } } while (false)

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
    deviceSearch->setProperty("text","Sala");
    for (int width : {720,390}) {
        win.resize(width,610);
        ui->setSize(win.size());
        CHECK(click("analysisTab"));
        wait();
        for (int i=0;i<100 && analysis->property("reading").toBool();++i) QTest::qWait(25);
        auto cards = analysis->property("cards").toStringList();
        if (!cards.isEmpty()) {
            CHECK(analysis->property("checks").toList().size()==108);
            for (int i=0;i<cards.size();++i) {
                if (!cards[i].contains("PCH")) continue;
                CHECK(QMetaObject::invokeMethod(analysis,"select",Q_ARG(int,i)));
                QTest::qWait(350);
            }
        }
        CHECK(!analysis->property("testing").toBool());
        if (qEnvironmentVariableIsSet("KVIRT_UI_CAPTURE"))
            win.grabWindow().save(qEnvironmentVariable("KVIRT_UI_CAPTURE")+QString("/analysis%1.png").arg(width));
        if (!cards.isEmpty()) {
            auto dialog = ui->findChild<QObject *>("verification");
            CHECK(dialog);
            for (int id : {15,50,53,28}) {
                CHECK(QMetaObject::invokeMethod(dialog,"begin",Q_ARG(QVariant,QVariant(id))));
                QTest::qWait(70);
                CHECK(dialog->property("visible").toBool());
                if (id==50 && qEnvironmentVariableIsSet("KVIRT_UI_CAPTURE"))
                    win.grabWindow().save(qEnvironmentVariable("KVIRT_UI_CAPTURE")+QString("/review%1.png").arg(width));
                CHECK(QMetaObject::invokeMethod(dialog,"close"));
                CHECK(!analysis->property("testing").toBool());
            }
        }
        CHECK(click("retaskTab"));
        QTest::qWait(250);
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
            CHECK(click("returnToRetask"));
            CHECK(analysis->property("retask").toMap().value("key")==key);
        }
        CHECK(!analysis->property("testing").toBool());
        CHECK(click("analysisTab"));
        search->setProperty("text","PCM");
        QTest::qWait(100);
        CHECK(click("devicesTab"));
        CHECK(kcm->needsSave() && rows().size()==1 && deviceSearch->property("text")=="Sala");
        CHECK(click("analysisTab") && search->property("text")=="PCM");
        search->setProperty("text","");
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
