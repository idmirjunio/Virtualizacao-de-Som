#include "store.h"
#include <QCoreApplication>
#include <QFile>
#include <QTemporaryDir>
#include <QMap>
#include <QDebug>

// Exercise an embedded PipeWire graph without a protocol socket, D-Bus or
// devices. The only loaded modules are the two local node factories.
extern "C" {
struct pw_context;
struct pw_global;
struct pw_impl_node;
struct pw_properties;
struct pw_main_loop;
struct pw_loop;
void pw_init(int *,char ***);
pw_main_loop *pw_main_loop_new(const void *);
pw_loop *pw_main_loop_get_loop(pw_main_loop *);
void pw_main_loop_destroy(pw_main_loop *);
pw_context *pw_context_new(pw_loop *,pw_properties *,size_t);
void pw_context_destroy(pw_context *);
int pw_context_for_each_global(pw_context *,int (*)(void *, pw_global *),void *);
const char *pw_global_get_type(pw_global *);
void *pw_global_get_object(pw_global *);
const pw_properties *pw_impl_node_get_properties(pw_impl_node *);
const char *pw_properties_get(const pw_properties *,const char *);
}

static int visit(void *data,pw_global *global)
{
    if (qstrcmp(pw_global_get_type(global),"PipeWire:Interface:Node")!=0) return 0;
    auto props=pw_impl_node_get_properties(static_cast<pw_impl_node *>(pw_global_get_object(global)));
    if (qstrcmp(pw_properties_get(props,"kvirt.owner"),"kcm_virtualizacao")!=0) return 0;
    auto &nodes=*static_cast<QMultiMap<QString,QString> *>(data);
    nodes.insert(QString::fromUtf8(pw_properties_get(props,"node.name")),
                 QString::fromUtf8(pw_properties_get(props,"media.class")));
    return 0;
}
int main(int argc,char **argv)
{
    QCoreApplication app(argc,argv);
    QTemporaryDir root;
    if (!root.isValid()) return 1;
    qputenv("XDG_CONFIG_HOME",root.path().toUtf8());
    qputenv("XDG_RUNTIME_DIR",root.path().toUtf8());
    qputenv("PIPEWIRE_CONFIG_DIR",root.filePath("pipewire").toUtf8());
    qputenv("PIPEWIRE_CONFIG_NAME","pipewire.conf");
    qunsetenv("PIPEWIRE_CONFIG_PREFIX");
    Kvirt::DeviceStore store(root.path());
    Kvirt::Device a{"676813b1-bb4f-4697-a9d2-09b23dd93ad0","Sala",false,2,true,{}};
    Kvirt::Device b{"b11b1873-a666-41a7-9adc-f89971aa2ece","Voz",true,1,true,{}};
    auto rev=store.save({},{a,b});
    QFile cfg(root.filePath("pipewire/pipewire.conf"));
    if (!cfg.open(QIODevice::WriteOnly)) return 1;
    cfg.write(R"(
context.properties = { core.daemon = false support.dbus = false }
context.spa-libs = {
  audio.convert.* = audioconvert/libspa-audioconvert
  support.* = support/libspa-support
}
context.modules = [
  { name = libpipewire-module-spa-node-factory }
  { name = libpipewire-module-adapter }
]
)");
    cfg.close();
    pw_init(nullptr,nullptr);
    for (int step=0;step<5;++step) {
        if (step==2) { b.enabled=false; rev=store.save(rev,{a,b}); }
        if (step==3) rev=store.save(rev,{});
        if (step==4) { b.enabled=true; rev=store.save(rev,{a,b}); }
        auto loop=pw_main_loop_new(nullptr);
        if (!loop) return 1;
        auto ctx=pw_context_new(pw_main_loop_get_loop(loop),nullptr,0);
        if (!ctx) return 1;
        QMultiMap<QString,QString> nodes, expected;
        pw_context_for_each_global(ctx,visit,&nodes);
        for (const auto &d : rev.devices) if (d.enabled) expected.insert(d.nodeName(),d.mediaClass());
        qInfo()<<"Sessão isolada"<<step<<nodes;
        pw_context_destroy(ctx);
        pw_main_loop_destroy(loop);
        if (nodes != expected) return 1;
    }
}
