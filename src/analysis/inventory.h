#pragma once
#include "graph.h"
#include "topology.h"
#include <optional>

namespace Kvirt {
QString digest(const QString &value);
QString readText(const QString &path);
QMap<QString,std::optional<bool>> jackStates(const QStringList &controls);
struct Pcm {
    int device, sub;
    bool capture;
    QString name, status, params;
    bool advancing = false;
    QString label() const;
};
struct Hardware {
    int index = -1;
    QString id, name, bus, path, product, driver, serial, key, token, config, block;
    Card session;
    bool busy = false, ambiguous = false;
    QStringList usage, controls, usb, digital, initial, overrides, user, hints, patches, errors;
    QList<Pcm> pcms;
    Topology topology;
    Solution solution;
    QString label() const;
    QString pinSignature() const;
    bool sameDevice(const Hardware &other) const;
};
class AlsaInventory {
public:
    explicit AlsaInventory(QString root = {}) : base(root) {}
    QList<Hardware> cards(const Graph &graph) const;
    void inspect(Hardware &hardware, const std::atomic_bool *cancel = nullptr) const;
private:
    QString base;
};
}
