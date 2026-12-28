#include "wpapi.h"
#include "store.h"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <QFile>
#include <QDebug>
#if !WP_HEADERS
extern "C" {
struct WpSpaJson;
void wp_core_load_component(WpCore *,const char *,const char *,WpSpaJson *,const char *,GCancellable *,GAsyncReadyCallback,gpointer);
gboolean wp_core_load_component_finish(WpCore *,GAsyncResult *,GError **);
}
#endif

static QByteArray read(const QString &name)
{
    QFile f(QString(SOURCE_ROOT)+"/"+name);
    if (!f.open(QIODevice::ReadOnly)) qFatal("Não foi possível ler %s",qPrintable(name));
    return f.readAll();
}

int main(int argc,char **argv)
{
    QCoreApplication app(argc,argv);
    QTemporaryDir tmp;
    for (auto key : {"HOME","XDG_CONFIG_HOME","XDG_STATE_HOME","XDG_RUNTIME_DIR","WIREPLUMBER_STATE_DIR"})
        qputenv(key,tmp.path().toUtf8());
    Kvirt::Device a{"676813b1-bb4f-4697-a9d2-09b23dd93ad0","Microfone",true,1,true,{"serial:A","serial:B"}};
    Kvirt::Device b{"b11b1873-a666-41a7-9adc-f89971aa2ece","Sala",false,2,true,{"serial:A"}};
    Kvirt::DeviceStore store(tmp.path());
    auto rev = store.save({},{a,b});
    wp_init(static_cast<WpInitFlags>(WP_INIT_PIPEWIRE|WP_INIT_SPA_TYPES));
    auto core=wp_core_new(nullptr,nullptr,nullptr);
    auto load = [core](const char *name,const char *type) {
        int state=0;
        wp_core_load_component(core,name,type,nullptr,nullptr,nullptr,[](GObject *o,GAsyncResult *r,gpointer p){
            GError *error=nullptr;
            bool ok=wp_core_load_component_finish(reinterpret_cast<WpCore *>(o),r,&error);
            if (error) { qWarning()<<error->message; g_error_free(error); }
            *static_cast<int *>(p)=ok ? 1 : -1;
        },&state);
        while (!state) g_main_context_iteration(nullptr,true);
        return state==1;
    };
    if (!load("libwireplumber-module-lua-scripting","module")) return 1;
    for (int step=0;step<4;++step) {
        if (step==1) { a.enabled=false; rev=store.save(rev,{a,b}); }
        if (step==2) rev=store.save(rev,{});
        if (step==3) { a.enabled=true; rev=store.save(rev,{a}); }
        QFile f(tmp.filePath(QString("test%1.lua").arg(step)));
        if (!f.open(QIODevice::WriteOnly)) return 1;
        f.write("local step = "+QByteArray::number(step)+"\n");
        f.write(read("tests/fixture.lua"));
        f.write(read("wireplumber/kvirt.lua"));
        f.write(read("tests/expect.lua"));
        f.close();
        if (!load(f.fileName().toUtf8(),"script/lua")) return 1;
    }
    g_object_unref(core);
    return 0;
}
