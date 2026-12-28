#include "client.h"
#include <QCoreApplication>
#include <QDebug>
#include <QFile>
#include <QThread>
int main(int argc, char **argv)
{
    QCoreApplication app(argc,argv);
    if (argc!=2 || !QFile::exists(qEnvironmentVariable("XDG_RUNTIME_DIR")+"/kvirt-test-session")) return 1;
    Kvirt::DeviceStore store;
    auto rev = store.read();
    const auto command=app.arguments().at(1);
    const Kvirt::Device sink{"676813b1-bb4f-4697-a9d2-09b23dd93ad0","Sala",false,2,true,{}};
    const Kvirt::Device mic{"b11b1873-a666-41a7-9adc-f89971aa2ece","Voz",true,2,true,{}};
    if (command=="create") rev=store.save(rev,{sink,mic});
    else if (command=="remove") rev=store.save(rev,{});
    else if (command!="inspect") return 1;
    auto r=Kvirt::inspect(rev,command!="inspect");
    for (int i=0;i<10 && r.pending;++i) {
        QThread::msleep(120);
        r=Kvirt::inspect(rev,false);
    }
    if (r.pending || r.graph.nodes.size()!=rev.devices.size()) {
        qWarning()<<command<<r.message<<r.graph.nodes.size();
        return 1;
    }
    return 0;
}
