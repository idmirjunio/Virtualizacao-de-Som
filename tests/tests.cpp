#include <QtTest>
#include "client.h"
using namespace Kvirt;

static Device sample()
{
    return {QUuid::createUuid().toString(QUuid::WithoutBraces),"Saída \"Gravação\" 🎙",false,2,true,{}};
}
static Node node(const Device &d)
{
    return {20,d.nodeName(),d.name,"kcm_virtualizacao",d.uuid,d.mediaClass(),d.channels,true,false,false};
}
class Tests : public QObject {
    Q_OBJECT
private Q_SLOTS:
    void cardinality()
    {
        for (bool mic : {false,true}) {
            Device d = sample();
            d.mic = mic;
            for (int i=0;i<4;++i) {
                const auto decoded = decode(encode({d}));
                QCOMPARE(decoded.devices.first().cards.size(),i);
                QVERIFY(decoded.devices.first()==d);
                QCOMPARE(reconcile({d},{},{}).create.size(),1);
                d.cards << "path:pci-" + QString::number(i);
            }
            d.cards << d.cards.first();
            QVERIFY_EXCEPTION_THROWN(encode({d}),QString);
        }
    }
    void validation()
    {
        auto d = sample(), other = sample();
        QVERIFY(validate({d,other}).isEmpty());
        QVERIFY_EXCEPTION_THROWN(encode({d,d}),QString);
        QVERIFY_EXCEPTION_THROWN(decode("{}"),QString);
        QVERIFY_EXCEPTION_THROWN(decode(encode({d}).replace("adapter","unknown")),QString);
        QVERIFY_EXCEPTION_THROWN(decode(encode({d}).replace("\"version\": 1","\"version\": 9")),QString);
        d.channels = 8;
        QVERIFY_EXCEPTION_THROWN(encode({d}),QString);
        d.channels = 1;
        d.name = " ";
        QVERIFY_EXCEPTION_THROWN(encode({d}),QString);
    }
    void revisions()
    {
        QTemporaryDir dir;
        DeviceStore a(dir.path()), b(dir.path());
        auto initial = a.read();
        auto d = sample();
        const auto v1 = a.save(initial,{d});
        QVERIFY_EXCEPTION_THROWN(b.save(initial,{}),QString);
        auto off = d;
        off.enabled = false;
        const auto v2 = b.save(v1,{off});
        QCOMPARE(QJsonDocument::fromJson(v2.bytes).object()["context.objects"].toArray().size(),0);
        QCOMPARE(a.backup().bytes,v1.bytes);
        auto v3 = a.save(v2,{});
        QCOMPARE(a.pending().size(),1);
        a.confirm(v1);
        QCOMPARE(a.pending().size(),1);
        a.confirm(v3);
        QVERIFY(a.pending().isEmpty());
        QFile bad(a.path());
        QVERIFY(bad.open(QIODevice::WriteOnly));
        bad.write("unexpected");
        bad.close();
        QVERIFY_EXCEPTION_THROWN(a.save(v3,{d}),QString);
        QVERIFY(bad.open(QIODevice::ReadOnly));
        QCOMPARE(bad.readAll(),"unexpected");
        DeviceStore impossible(a.path()+"/not-a-directory");
        QVERIFY_EXCEPTION_THROWN(impossible.save({},{d}),QString);
    }
    void reconcileSafely()
    {
        auto d = sample();
        Graph g;
        g.nodes << node(d);
        QVERIFY(reconcile({d},{},g).empty());
        QCOMPARE(g.status(d),"Disponível");
        g.nodes[0].busy = true;
        QCOMPARE(g.status(d),"Em uso");
        auto renamed = d;
        renamed.name = "Novo";
        auto delta = reconcile({renamed},{d},g);
        QCOMPARE(delta.remove.size(),1);
        QCOMPARE(delta.create.first().uuid,d.uuid);
        QCOMPARE(reconcile({},{d},g).remove.size(),1);
        QVERIFY(reconcile({},{},g).empty());
        g.nodes << node(d);
        QVERIFY(reconcile({},{d},g).remove.isEmpty());
        g.nodes.removeLast();
        g.nodes[0].owner = "outro";
        delta = reconcile({d},{},g);
        QVERIFY(delta.remove.isEmpty() && delta.create.isEmpty());
        QCOMPARE(delta.conflicts.size(),1);
        QCOMPARE(g.status(d),"Conflito");
        g.nodes[0].name = "som31.external";
        QVERIFY(reconcile({},{d},g).remove.isEmpty());
    }
    void rawChannels()
    {
        auto d = sample();
        d.channels = 1;
        d.cards = {"serial:ABC"};
        Graph g;
        g.nodes << node(d);
        auto &c = g.cards[d.cards.first()];
        c.key = d.cards.first();
        c.current = "pro-audio";
        c.supportsPro = c.locked = true;
        c.expectedInterfaces = {"0","8"};
        for (auto id : c.expectedInterfaces) {
            auto &iface = c.interfaces[id];
            iface.label = "pcm"+id;
            iface.expected = 8;
            for (int i=0;i<8;++i) iface.ports.insert(i,"AUX"+QString::number(i));
        }
        QCOMPARE(g.status(d),"Disponível");
        c.interfaces["0"].ports.remove(6);
        QCOMPARE(c.interfaces["0"].missing(),QStringList{"7"});
        QCOMPARE(g.status(d),"Pendente");
        c.interfaces["0"].ports.insert(6,"AUX6");
        c.locked = false;
        QCOMPARE(g.status(d),"Pendente");
        c.locked = true;
        c.conflict = true;
        QCOMPARE(g.status(d),"Conflito");
        g.cards.clear();
        QCOMPARE(g.status(d),"Pendente");
        d.cards.clear();
        QCOMPARE(g.status(d),"Disponível");
    }
    void pipewireConfig()
    {
        if (QStandardPaths::findExecutable("pw-config").isEmpty()) QSKIP("pw-config indisponível");
        QTemporaryDir dir;
        auto d = sample(), mic = sample();
        mic.mic = true;
        mic.channels = 1;
        mic.cards = {"serial:A","path:B"};
        DeviceStore store(dir.path());
        store.save({},{d,mic});
        auto env = QProcessEnvironment::systemEnvironment();
        env.insert("XDG_CONFIG_HOME",dir.path());
        env.insert("HOME",dir.path());
        QProcess command;
        command.setProcessEnvironment(env);
        command.start("pw-config",{"-n","pipewire.conf","merge","context.objects"});
        QVERIFY(command.waitForFinished());
        QCOMPARE(command.exitCode(),0);
        auto bytes = command.readAllStandardOutput();
        QVERIFY2(bytes.contains(d.uuid.toUtf8()) && bytes.contains(mic.uuid.toUtf8()),bytes.constData());
    }
};
QTEST_GUILESS_MAIN(Tests)
#include "tests.moc"
