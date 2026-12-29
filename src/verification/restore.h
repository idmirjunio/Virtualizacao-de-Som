#pragma once
#include <QList>
#include <QString>
#include <functional>

namespace Kvirt {
enum class Field { Direction, Left, Right };
struct Change {
    int nid;
    Field field;
    int original, temporary;
};
struct RestoreGuard {
    using Plan = QList<Change>;
    std::function<bool()> identity;
    std::function<int(const Change &)> read;
    std::function<bool(const Change &,int)> write;
    std::function<bool(const Plan &)> persist;
    std::function<bool()> clear;
    bool matches(const Plan &plan, int applied) const;
    bool apply(const Plan &plan, const std::function<bool()> &stop) const;
    bool restore(const Plan &plan) const;
    bool supervise(const Plan &plan,int input,int timeoutMs,const std::function<bool()> &interrupted) const;
};
inline QString journal(const QString &key) { return "/run/kvirt-hda-"+key+".json"; }
}
