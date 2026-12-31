#include "evidence.h"
#include <KLocalizedString>
#include <QDateTime>
#include <QDir>
#include <QJsonDocument>
#include <QSaveFile>
#include <QStandardPaths>
#include <QRegularExpression>
#include <QLockFile>
#include <algorithm>

namespace Kvirt {
QStringList states()
{
    return {i18n("Aguardando"),i18n("Em curso"),i18n("Concluído"),i18n("Parcial"),i18n("Pulado"),
        i18n("Não aplicável"),i18n("Bloqueado"),i18n("Cancelado"),i18n("Falhou"),i18n("Desatualizado")};
}
QStringList modes() { return {i18n("Automática"),i18n("Após autorização"),i18n("Guiada")}; }
QString timestamp() { return QDateTime::currentDateTime().toString(Qt::ISODate); }

EvidenceStore::EvidenceStore(const Hardware &h)
{
    if (h.ambiguous || h.key.isEmpty()) return;
    path = QStandardPaths::writableLocation(QStandardPaths::GenericStateLocation)
        +"/kcm_virtualizacao/analyses/"+h.key+".json";
    if (!QFileInfo::exists(path)) return;
    QFile f(path);
    if (f.open(QIODevice::ReadOnly) && f.size()<=16*1024*1024) {
        auto data = QJsonDocument::fromJson(f.readAll()).toVariant().toMap();
        if (data.value("version")==1) {
            history = data.value("history").toList();
            profiles = data.value("profiles").toMap();
            return;
        }
    }
    error = i18n("Histórico ilegível ou de outra versão. Arquivo preservado.");
}
bool EvidenceStore::save()
{
    if (!error.isEmpty() || path.isEmpty() || !QDir().mkpath(QFileInfo(path).absolutePath())) return false;
    QLockFile lock(path+".lock");
    if (!lock.tryLock()) return false;
    QSaveFile f(path);
    if (history.size()>1500) history = history.last(1500);
    auto bytes = QJsonDocument::fromVariant(QVariantMap{{"version",1},{"history",history},{"profiles",profiles}})
                     .toJson(QJsonDocument::Compact);
    return bytes.size()<=16*1024*1024 && f.open(QIODevice::WriteOnly)
        && f.setPermissions(QFile::ReadOwner|QFile::WriteOwner) && f.write(bytes)==bytes.size() && f.commit();
}
bool EvidenceStore::clear()
{
    if (path.isEmpty()) return false;
    QLockFile lock(path+".lock");
    if (!lock.tryLock() || (QFileInfo::exists(path) && !QFile::remove(path))) return false;
    history.clear();
    profiles.clear();
    error.clear();
    return true;
}
static QString dependency(const Hardware &h, int id)
{
    if (id==15) return h.key;
    return h.config;
}
QVariantMap observation(const Hardware &h, int id, State state, Proof proof, QString source, QString text, QString session)
{
    return {{"id",id},{"state",int(state)},{"proof",int(proof)},{"source",source},{"answer",text},
            {"session",session},{"date",timestamp()},{"config",dependency(h,id)},{"profile",h.session.current},
            {"version",1},{"codecs",h.topology.codecs}};
}
QVariantMap Report::row(int id) const
{
    // Rows follow the catalog's ID order, including gaps left by retired checks.
    auto it = std::lower_bound(rows.cbegin(), rows.cend(), id, [](const QVariant &item, int key) {
        return item.toMap().value("id").toInt() < key;
    });
    if (it == rows.cend()) return {};
    const auto result = it->toMap();
    return result.value("id").toInt() == id ? result : QVariantMap{};
}
QByteArray Report::serialize(const Hardware &h, bool json) const
{
    const auto redact = [&](QString value) {
        for (auto secret : {h.session.serial,h.serial,h.path,QDir::homePath()})
            if (!secret.isEmpty() && secret!="/") value.replace(secret,"[…]");
        static const QRegularExpression home(R"(/(?:home|Users)/[^\s]+)");
        value.replace(home,"[…]");
        return value;
    };
    QVariantList clean;
    QString summary = i18n("Análises e Verificações")+" · "+h.bus+" · "+date+"\n"+redact(status)+"\n";
    for (auto metric : metrics) {
        auto m = metric.toMap();
        summary += m["name"].toString()+" — "+m["values"].toString()+"\n";
    }
    for (auto row : rows) {
        auto m = row.toMap();
        const int id = m.value("id").toInt();
        const auto *check = findCheck(id);
        if (!check) continue;
        // Free text can contain names, serial numbers and private paths.
        if (m.value("manual").toBool())
            m["answer"] = m.value("measurement").toString()+" "+i18n("Resposta pessoal omitida");
        for (auto key : {"config","session","manual","codecs","measurement","expected","choices","slotsByJack","targets","board","route","contacts",
                         "pcmSelection","batchKey","manualAvailable","batchable","interactive"}) m.remove(key);
        for (auto key : {"answer","profile","source","condition"}) m[key] = redact(m.value(key).toString());
        clean << m;
        if (id<95 && (check->mode==Mode::Automatic || m["state"].toInt()==Waiting)) continue;
        summary += "\n"+m["title"].toString()+" · "+m["status"].toString()+" · "+m["evidence"].toString()+"\n"
            +m["answer"].toString()+"\n"+m["source"].toString()+" · "+m["date"].toString()+"\n";
    }
    auto data = QVariantMap{{"version",1},{"bus",h.bus},{"date",date},{"status",redact(status)},{"metrics",metrics},{"checks",clean}};
    if (json) return QJsonDocument::fromVariant(data).toJson();
    return summary.toUtf8();
}
}
