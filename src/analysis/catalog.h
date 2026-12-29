#pragma once
#include <QStringList>

namespace Kvirt {
enum class Mode { Automatic, Authorized, Guided };
struct Check {
    int id, group;
    Mode mode;
    int stage;
    QString name, criterion;
};
const QList<Check> &catalog();
QStringList groupNames();
}
