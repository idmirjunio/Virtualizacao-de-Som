#pragma once
#include <QJsonObject>
#include <QList>
#include <QStringList>

namespace Kvirt {
struct Device {
    QString uuid;
    QString name;
    bool mic = false;
    int channels = 2;
    bool enabled = true;
    QStringList cards;
    bool operator==(const Device &) const = default;
    QString nodeName() const;
    QString mediaClass() const;
    QJsonObject args() const;
};
using Devices = QList<Device>;
struct Revision {
    Devices devices;
    QByteArray bytes;
};
QString validate(const Devices &devices);
QByteArray encode(const Devices &devices);
Revision decode(const QByteArray &bytes);
QString environmentError();

// File errors are reported as QString, including the path when applicable.
class DeviceStore {
public:
    explicit DeviceStore(QString configRoot = {});
    QString path() const;
    QString lockPath() const;
    Revision read() const;
    Revision backup() const;
    Devices pending() const;
    Revision save(const Revision &base, const Devices &next) const;
    void confirm(const Revision &revision) const;
private:
    QString root;
    QString recovery() const;
};
}
