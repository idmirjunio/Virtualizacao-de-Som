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
