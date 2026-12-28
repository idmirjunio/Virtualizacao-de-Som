#pragma once
#include "store.h"
#include <QMap>
#include <QSet>

namespace Kvirt {
struct Node {
    uint id = 0;
    QString name, description, owner, uuid, mediaClass;
    int channels = 0;
    bool isVirtual = false, busy = false, failed = false;
    bool ownedBy(const Device &d) const;
};
struct Interface {
    QString label, direction;
    int expected = 0;
    QMap<int,QString> ports;
    QStringList positions;
    bool inconsistent = false;
    QStringList missing() const;
};
struct Card {
    QString key, name, current;
    QStringList profiles;
    bool supportsPro = false, locked = false, conflict = false, limited = false;
    QSet<QString> expectedInterfaces;
    QMap<QString,Interface> interfaces;
    QString problem() const;
    QString detail() const;
};
struct Graph {
    QString error;
    QList<Node> nodes;
    QMap<QString,Card> cards;
    QString status(const Device &d) const;
};
struct Delta {
    QList<Node> remove;
    Devices create;
    QStringList conflicts;
    bool empty() const { return create.isEmpty() && remove.isEmpty() && conflicts.isEmpty(); }
};
Delta reconcile(const Devices &desired, const Devices &previous, const Graph &graph);
QStringList linkErrors(const Devices &desired, const Graph &graph);
}
