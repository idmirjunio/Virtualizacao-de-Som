#include "wpapi.h"
#include "client.h"
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLockFile>
#include <QRegularExpression>
#include <QThread>
#include <memory>
#include <mutex>

namespace Kvirt {
namespace {
using Obj = gpointer;
QString prop(Obj o, const char *key)
{
    return QString::fromUtf8(wp_pipewire_object_get_property(static_cast<WpPipewireObject *>(o),key));
}

template<class F> void each(WpIterator *it, F fn)
{
    if (!it) return;
    GValue item = G_VALUE_INIT;
    while (wp_iterator_next(it,&item)) {
        fn(&item);
        g_value_unset(&item);
    }
    wp_iterator_unref(it);
}

QString cardKey(Obj o)
{
    const auto serial = prop(o,"device.serial");
    if (!serial.isEmpty()) return "serial:" + serial;
    auto path = prop(o,"device.bus-path");
    if (path.isEmpty()) path = prop(o,"device.bus-id");
    return path.isEmpty() ? QString() : "path:" + path;
}

Card describeCard(Obj o)
{
    Card card;
    card.key = cardKey(o);
    card.alsaIndex = prop(o,"api.alsa.card");
    if (card.alsaIndex.isEmpty()) card.alsaIndex = prop(o,"alsa.card");
    card.alsaId = prop(o,"api.alsa.card.id");
    card.busPath = prop(o,"device.bus-path");
    card.sysPath = prop(o,"device.sysfs.path");
    card.serial = prop(o,"device.serial");
    card.name = prop(o,"device.description");
    if (card.name.isEmpty()) card.name = prop(o,"device.name");
    card.limited = prop(o,"api.acp.pro-channels").toInt() > 0;
    for (const char *param : {"EnumProfile","Profile"}) {
        auto it = wp_pipewire_object_enum_params_sync(static_cast<WpPipewireObject *>(o),param,nullptr);
        each(it,[&](GValue *v){
            auto pod = static_cast<WpSpaPod *>(g_value_get_boxed(v));
            const char *id = nullptr, *name = nullptr;
            guint avail = 0;
            if (!wp_spa_pod_get_object(pod,&id,"name","s",&name,nullptr) || !name) return;
            if (qstrcmp(param,"Profile")==0) {
                card.current = QString::fromUtf8(name);
                return;
            }
            wp_spa_pod_get_object(pod,&id,"available","I",&avail,nullptr);
            const auto profile = QString::fromUtf8(name);
            card.availability.insert(profile,avail);
            card.profiles << profile + (avail==1 ? " (indisponível)" : avail==2 ? " (disponível)" : " (não informado)");
            if (profile=="pro-audio" && avail!=1) card.supportsPro = true;
        });
    }
    return card;
}

class Session {
    GMainContext *context = g_main_context_new();
    WpCore *core = nullptr;
    WpObjectManager *manager = nullptr;
    QList<WpNode *> created;
    QMap<uint,Obj> proxies;
    template<class F> bool until(F ready, int timeout = 1300)
    {
        QElapsedTimer timer;
        timer.start();
        while (!ready()) {
            if (timer.elapsed() > timeout) return false;
            if (!g_main_context_iteration(context,FALSE)) QThread::msleep(3);
        }
        return true;
    }
public:
    Session()
    {
        static std::once_flag once;
        std::call_once(once,[]{ wp_init(static_cast<WpInitFlags>(WP_INIT_PIPEWIRE|WP_INIT_SPA_TYPES)); });
        g_main_context_push_thread_default(context);
        core = wp_core_new(context,nullptr,nullptr);
        manager = wp_object_manager_new();
    }
    ~Session()
    {
        for (auto o : created) g_object_unref(o);
        g_object_unref(manager);
        if (core) {
            wp_core_disconnect(core);
            g_object_unref(core);
        }
        g_main_context_pop_thread_default(context);
        g_main_context_unref(context);
    }
    bool connect()
    {
        if (!core) return false;
        for (GType t : {wp_device_get_type(),wp_node_get_type(),wp_port_get_type(),
                        wp_link_get_type(),wp_metadata_get_type()}) {
            wp_object_manager_add_interest(manager,t,0);
            guint flags = WP_PIPEWIRE_OBJECT_FEATURES_MINIMAL;
            if (t==wp_device_get_type()) flags |= WP_PIPEWIRE_OBJECT_FEATURE_PARAM_PROFILE;
            if (t==wp_metadata_get_type()) flags = WP_PROXY_FEATURE_BOUND | WP_METADATA_FEATURE_DATA;
            wp_object_manager_request_object_features(manager,t,flags);
        }
        wp_core_install_object_manager(core,manager);
        return wp_core_connect(core) && until([&]{ return wp_core_is_connected(core)
            && wp_object_manager_is_installed(manager); });
    }
    bool sync()
    {
        struct Reply { bool done = false, ok = false; };
        using Ref = std::shared_ptr<Reply>;
        auto reply = std::make_shared<Reply>();
        auto data = new Ref(reply);
        wp_core_sync(core,nullptr,[](GObject *o,GAsyncResult *r,gpointer p){
            std::unique_ptr<Ref> ref(static_cast<Ref *>(p));
            (*ref)->ok = wp_core_sync_finish(reinterpret_cast<WpCore *>(o),r,nullptr);
            (*ref)->done = true;
        },data);
        return until([&]{return reply->done;}) && reply->ok && wp_core_is_connected(core);
    }

    Graph snapshot()
    {
        Graph graph;
        proxies.clear();
        QMap<uint,QString> cardIds;
        QMap<uint,QList<Obj>> ports;
        QSet<uint> busy;
        WpMetadata *policy = nullptr;
        each(wp_object_manager_new_iterator(manager),[&](GValue *v){
            Obj o = g_value_get_object(v);
            const uint id = wp_proxy_get_bound_id(static_cast<WpProxy *>(o));
            const auto type = G_OBJECT_TYPE(o);
            if (type==wp_metadata_get_type()) {
                auto p = wp_global_proxy_get_global_properties(static_cast<WpGlobalProxy *>(o));
                if (p && qstrcmp(wp_properties_get(p,"metadata.name"),"kvirt.policy")==0)
                    policy = static_cast<WpMetadata *>(o);
                if (p) wp_properties_unref(p);
            } else if (type==wp_device_get_type() && prop(o,"device.api")=="alsa") {
                auto card = describeCard(o);
                if (card.key.isEmpty()) return;
                card.sessionId = id;
                cardIds[id] = card.key;
                if (graph.cards.contains(card.key)) graph.cards[card.key].conflict = true;
                else graph.cards.insert(card.key,card);
            } else if (type==wp_port_get_type()) {
                ports[prop(o,"node.id").toUInt()] << o;
            } else if (type==wp_node_get_type()) {
                proxies.insert(id,o);
            } else if (type==wp_link_get_type()) {
                busy.insert(prop(o,"link.input.node").toUInt());
                busy.insert(prop(o,"link.output.node").toUInt());
            }
        });
        for (auto i=cardIds.cbegin(); policy && i!=cardIds.cend(); ++i) {
            auto &card = graph.cards[i.value()];
            card.policyKnown = true;
            const auto value = wp_metadata_find(policy,i.key(),"kvirt.lock",nullptr);
            if (!value) continue;
            const auto data = QJsonDocument::fromJson(value).object();
            card.locked = data.value("key")==card.key && data.value("active").toBool();
            for (auto id : data.value("interfaces").toArray())
                card.expectedInterfaces.insert(id.toString());
        }
        for (auto it=proxies.cbegin(); it!=proxies.cend(); ++it) {
            Obj o = it.value();
            const QString name = prop(o,"node.name"), media = prop(o,"media.class");
            const int count = prop(o,"audio.channels").toInt();
            if (name.startsWith("kvirt.")) {
                int state = 0;
                g_object_get(o,"state",&state,nullptr);
                graph.nodes.append({it.key(),name,prop(o,"node.description"),prop(o,"kvirt.owner"),
                    prop(o,"kvirt.uuid"),media,count,prop(o,"node.virtual")=="true",
                    busy.contains(it.key()) || state==3,state<0});
            }
            const auto key = cardIds.value(prop(o,"device.id").toUInt());
            if (key.isEmpty() || (media!="Audio/Source" && media!="Audio/Sink")) continue;
            if (prop(o,"node.virtual")=="true" || prop(o,"stream.monitor")=="true"
                || name.startsWith("kvirt.")) continue;
            const bool input = media=="Audio/Source";
            auto &card = graph.cards[key];
            const auto profileDevice = prop(o,"card.profile.device");
            auto &iface = card.interfaces[profileDevice];
            iface.inconsistent = !iface.label.isEmpty() || profileDevice.isEmpty() || count>1024;
            iface.label = name;
            iface.capture = input;
            iface.pcm = prop(o,"api.alsa.pcm.device");
            if (iface.pcm.isEmpty()) iface.pcm = prop(o,"alsa.device");
            iface.subdevice = prop(o,"alsa.subdevice");
            iface.sessionId = it.key();
            int state = 0;
            g_object_get(o,"state",&state,nullptr);
            iface.busy = busy.contains(it.key()) || state==3;
            iface.direction = input ? "Entradas" : "Saídas";
            iface.expected = count>1024 ? 0 : count;
            static const QRegularExpression separators("[,\\s\\[\\]\\\"]+");
            iface.positions = prop(o,"audio.position").split(separators,Qt::SkipEmptyParts);
            if (!iface.positions.isEmpty() && iface.positions.size()!=count) iface.inconsistent = true;
            const auto physicalPorts = ports.value(it.key());
            for (auto port : physicalPorts) {
                if (prop(port,"port.monitor")=="true" || prop(port,"port.direction")!=(input?"out":"in")) continue;
                if (prop(port,"port.physical")=="false") continue;
                bool ok = false;
                auto idx = prop(port,"port.id").toInt(&ok);
                const auto channel = prop(port,"audio.channel");
                if (!ok || idx<0 || idx>=count || iface.ports.contains(idx)
                    || (!iface.positions.isEmpty() && iface.positions.value(idx)!=channel)) iface.inconsistent = true;
                iface.ports[idx] = prop(port,"port.name") + " " + channel;
            }
        }
        if (!wp_core_is_connected(core)) graph.error = "Conexão com o PipeWire perdida.";
        return graph;
    }

    bool update(const Delta &delta)
    {
        for (const auto &node : delta.remove) {
            const auto o = proxies.value(node.id);
            if (!o || prop(o,"node.name")!=node.name || prop(o,"kvirt.uuid")!=node.uuid
                || prop(o,"kvirt.owner")!="kcm_virtualizacao" || prop(o,"media.class")!=node.mediaClass
                || prop(o,"node.virtual")!="true") return false;
            wp_global_proxy_request_destroy(static_cast<WpGlobalProxy *>(o));
        }
        if (!delta.remove.isEmpty() && !sync()) return false;
        auto after = snapshot();
        if (!after.error.isEmpty()) return false;
        // A core sync can complete before asynchronous activations have even
        // submitted the new nodes. Keep the session alive until each is bound.
        struct Activation { int pending=0; bool ok=true; };
        using Ref = std::shared_ptr<Activation>;
        auto activation=std::make_shared<Activation>();
        for (const auto &d : delta.create) {
            for (const auto &n : after.nodes)
                if (n.name == d.nodeName()) return false;
            auto props = wp_properties_new_empty();
            const auto args = d.args();
            for (auto it = args.begin(); it!=args.end(); ++it)
                wp_properties_set(props,it.key().toUtf8(),it.value().toVariant().toString().toUtf8());
            wp_properties_set(props,"object.linger","true");
            auto *node = wp_node_new_from_factory(core,"adapter",props);
            if (!node) return false;
            created.append(node);
            ++activation->pending;
            wp_object_activate(reinterpret_cast<WpObject *>(node),WP_PROXY_FEATURE_BOUND,nullptr,
                [](GObject *o,GAsyncResult *r,gpointer data){
                    std::unique_ptr<Ref> ref(static_cast<Ref *>(data));
                    if (!wp_object_activate_finish(reinterpret_cast<WpObject *>(o),r,nullptr)) (*ref)->ok=false;
                    --(*ref)->pending;
                },new Ref(activation));
        }
        return until([&]{return !activation->pending;}) && activation->ok && sync();
    }
};
}

Graph readGraph()
{
    Graph g;
    g.error = environmentError();
    if (!g.error.isEmpty()) return g;
    Session session;
    if (session.connect() && session.sync()) return session.snapshot();
    g.error = "Sem conexão com o PipeWire.";
    return g;
}

Result inspect(const Revision &revision, bool apply, bool confirmed)
{
    Result result;
    try {
        DeviceStore store;
        auto env = environmentError();
        if (!env.isEmpty()) throw env;
        Session session;
        if (!session.connect() || !session.sync())
            throw QString("Sem conexão com o PipeWire. A configuração local continua disponível.");
        auto &graph = result.graph;
        graph = session.snapshot();
        if (!graph.error.isEmpty()) throw graph.error;
        const auto old = store.pending();
        auto delta = reconcile(revision.devices,old,graph);
        if (apply && (!delta.create.isEmpty() || !delta.remove.isEmpty())) {
            QLockFile guard(store.lockPath());
            if (!guard.tryLock(0) || store.read().bytes != revision.bytes)
                throw QString("A configuração mudou durante a aplicação. Recarregue.");
            for (const auto &n : delta.remove)
                if (n.busy && !confirmed) {
                    result.confirmation = result.pending = true;
                    result.message = "Há um dispositivo em uso. Confirme para interromper as conexões.";
                    return result;
                }
            if (!session.update(delta)) throw QString("O servidor recusou a alteração ou perdeu a conexão.");
            graph = session.snapshot();
            delta = reconcile(revision.devices,old,graph);
        }
        if (!graph.error.isEmpty()) throw graph.error;
        QStringList issues = linkErrors(revision.devices,graph);
        if (!delta.conflicts.isEmpty()) issues << "Conflito de identidade: "+delta.conflicts.join(", ");
        if (!delta.create.isEmpty() || !delta.remove.isEmpty()) issues << "Nós aguardando sincronização.";
        for (const auto &n : graph.nodes)
            if (n.failed && n.owner=="kcm_virtualizacao") issues << n.name+" em erro.";
        if (delta.empty() && !old.isEmpty()) store.confirm(revision);
        result.pending = !issues.isEmpty();
        result.message = issues.join('\n');
    } catch (const QString &e) {
        result.graph.error = result.message = e;
        result.pending = true;
    }
    return result;
}
}
