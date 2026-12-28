#include "store.h"
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLockFile>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QUuid>

namespace Kvirt {
QString Device::nodeName() const { return (mic ? "kvirt.source." : "kvirt.sink.") + uuid; }
QString Device::mediaClass() const { return mic ? "Audio/Source/Virtual" : "Audio/Sink"; }

QJsonObject Device::args() const
{
    QJsonObject out{{"factory.name", "support.null-audio-sink"}, {"node.name", nodeName()},
        {"node.description", name}, {"media.class", mediaClass()}, {"node.virtual", true},
        {"priority.session", 1}, {"audio.channels", channels},
        {"audio.position", channels == 1 ? "[MONO]" : "[FL, FR]"},
        {"kvirt.owner", "kcm_virtualizacao"}, {"kvirt.uuid", uuid}};
    if (mic)
        out.insert("monitor.passthrough", true);
    return out;
}

QString validate(const Devices &devices)
{
    QSet<QString> seen;
    static const QRegularExpression controls("[\\x00-\\x1f\\x7f]");
    for (const auto &d : devices) {
        const QUuid id(d.uuid);
        if (id.isNull() || id.toString(QUuid::WithoutBraces) != d.uuid || seen.contains(d.uuid))
            return "Identificador virtual inválido ou repetido.";
        seen.insert(d.uuid);
        if (d.name.trimmed().isEmpty() || d.name.size() > 120 || d.name.contains(controls))
            return "Use um nome de 1 a 120 caracteres, sem quebras de linha.";
        if (d.channels != 1 && d.channels != 2)
            return "Escolha mono ou estéreo para o virtual.";
        QSet<QString> cards;
        for (const auto &key : d.cards) {
            if ((!key.startsWith("serial:") && !key.startsWith("path:"))
                || key.section(':',1).isEmpty() || key.size() > 512
                || key.contains(controls) || cards.contains(key))
                return "Identificação física inválida ou repetida.";
            cards.insert(key);
        }
    }
    return {};
}

static QJsonObject configuration(const Devices &devices)
{
    const auto error = validate(devices);
    if (!error.isEmpty())
        throw error;
    QJsonArray active, disabled;
    QJsonObject bindings;
    for (const auto &d : devices) {
        if (d.enabled)
            active.append(QJsonObject{{"factory","adapter"}, {"flags",QJsonArray{"nofail"}}, {"args",d.args()}});
        else
            disabled.append(d.args());
        if (!d.cards.isEmpty())
            bindings.insert(d.uuid, QJsonArray::fromStringList(d.cards));
    }
    return {{"context.objects",active},
            {"kcm.virtualizacao",QJsonObject{{"version",1},{"disabled",disabled},{"bindings",bindings}}}};
}

QByteArray encode(const Devices &devices)
{
    return QJsonDocument(configuration(devices)).toJson();
}

Revision decode(const QByteArray &bytes)
{
    const auto root = QJsonDocument::fromJson(bytes).object();
    auto priv = root.value("kcm.virtualizacao").toObject();
    if (priv.value("version").toInt() != 1)
        throw QString("Arquivo desconhecido ou incompatível. O original foi preservado.");
    QJsonObject links = priv.value("bindings").toObject();
    Devices devices;
    auto append = [&](QJsonObject args, bool enabled) {
        Device d{args.value("kvirt.uuid").toString(), args.value("node.description").toString(),
                 args.value("media.class") == "Audio/Source/Virtual", args.value("audio.channels").toInt(), enabled, {}};
        for (auto key : links.value(d.uuid).toArray())
            d.cards.append(key.toString());
        devices.append(d);
    };
    for (auto obj : root.value("context.objects").toArray())
        append(obj.toObject().value("args").toObject(), true);
    for (auto args : priv.value("disabled").toArray())
        append(args.toObject(), false);
    // A whitelist by construction also rejects injected factories and stale links.
    QJsonObject normalized = root;
    if (!priv.contains("bindings") || priv.value("bindings").isObject()) {
        for (const auto &d : devices)
            if (links.value(d.uuid) == QJsonArray{})
                links.remove(d.uuid);
        priv.insert("bindings",links);
        normalized.insert("kcm.virtualizacao",priv);
    }
    if (normalized != configuration(devices))
        throw QString("O arquivo contém objetos ou propriedades não reconhecidos.");
    return {devices, bytes};
}

QString environmentError()
{
    auto remote = qEnvironmentVariable("PIPEWIRE_REMOTE");
    if ((!remote.isEmpty() && remote != "pipewire-0") || !qEnvironmentVariableIsEmpty("PIPEWIRE_CONFIG_DIR")
        || !qEnvironmentVariableIsEmpty("PIPEWIRE_CONFIG_PREFIX") || !qEnvironmentVariableIsEmpty("PIPEWIRE_CONFIG_NAME"))
        return "Servidor ou diretório PipeWire personalizado. Verifique a sessão local antes de salvar.";
    return {};
}

DeviceStore::DeviceStore(QString configRoot)
    : root(configRoot.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) : configRoot) {}
QString DeviceStore::path() const { return root + "/pipewire/pipewire.conf.d/80-kcm-virtualizacao.conf"; }
QString DeviceStore::recovery() const { return root + "/kcm_virtualizacao/"; }

QString DeviceStore::lockPath() const { return recovery()+"store.lock"; }

static Revision readFile(const QString &path, bool missingOk = true)
{
    QFile file(path);
    if (QFileInfo(path).isSymLink())
        throw QString("Link simbólico recusado em %1").arg(path);
    if (missingOk && !file.exists())
        return {};
    if (!file.open(QIODevice::ReadOnly) || file.size() > 4*1024*1024)
        throw QString("Não foi possível ler %1").arg(path);
    const auto data = file.readAll();
    if (file.error() != QFile::NoError)
        throw file.errorString();
    return decode(data);
}

static void writeFile(const QString &path, const QByteArray &data)
{
    QSaveFile file(path);
    if (data.size() > 4*1024*1024 || !file.open(QIODevice::WriteOnly)
        || file.write(data) != data.size() || !file.commit())
        throw QString("Falha ao gravar %1. %2").arg(path, file.errorString());
}
Revision DeviceStore::read() const { return readFile(path()); }
Revision DeviceStore::backup() const { return readFile(recovery()+"previous.json",false); }
Devices DeviceStore::pending() const { return readFile(recovery()+"pending.json").devices; }

Revision DeviceStore::save(const Revision &base, const Devices &next) const
{
    const auto bytes = encode(next);
    if (!QDir().mkpath(QFileInfo(path()).absolutePath()) || !QDir().mkpath(recovery()))
        throw QString("Não foi possível criar o diretório de configuração.");
    QLockFile lock(lockPath());
    if (!lock.tryLock(0) || read().bytes != base.bytes)
        throw QString("A configuração mudou ou está em uso. Recarregue antes de salvar.");
    // Retain identities of old nodes across multiple offline saves.
    QMap<QString,Device> known;
    for (const auto &d : pending())
        known.insert(d.uuid,d);
    for (const auto &d : base.devices)
        if (d.enabled)
            known.insert(d.uuid,d);
    writeFile(recovery()+"previous.json",base.bytes.isEmpty() ? encode({}) : base.bytes);
    writeFile(recovery()+"pending.json",encode(known.values()));
    writeFile(path(),bytes);
    return decode(bytes);
}

void DeviceStore::confirm(const Revision &revision) const
{
    QLockFile lock(lockPath());
    const auto file = recovery()+"pending.json";
    if (lock.tryLock(0) && read().bytes == revision.bytes && QFile::exists(file) && !QFile::remove(file))
        throw QString("Falha ao finalizar o registro de operações.");
}
}
