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
struct Widget;
struct JackInfo {
    QString function, location, color;
};
JackInfo jackInfo(const Widget &w);
QString jackDescription(const Widget &w);
const QList<Check> &catalog();
const Check *findCheck(int id);
QStringList groupNames();
}
