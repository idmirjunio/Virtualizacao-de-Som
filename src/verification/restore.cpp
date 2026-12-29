#include "restore.h"
#include <QElapsedTimer>
#include <poll.h>

namespace Kvirt {
bool RestoreGuard::matches(const Plan &plan, int applied) const
{
    if (!identity()) return false;
    for (const auto &change : plan) {
        const int expected = applied>0 ? change.temporary : change.original;
        if (expected<0 || read(change)!=expected) return false;
        --applied;
    }
    return true;
}
bool RestoreGuard::apply(const Plan &plan, const std::function<bool()> &stop) const
{
    if (plan.isEmpty() || stop() || !matches(plan,0) || !persist(plan)) return false;
    int applied = 0;
    for (const auto &change : plan) {
        if (stop() || !matches(plan,applied) || (change.original!=change.temporary && !write(change,change.temporary))
            || !matches(plan,++applied)) {
            restore(plan);
            return false;
        }
    }
    return true;
}
bool RestoreGuard::restore(const Plan &plan) const
{
    if (plan.isEmpty()) return false;
    bool ok = true;
    for (auto it=plan.crbegin(); it!=plan.crend(); ++it) {
        if (!identity()) return false;
        const int current = read(*it);
        if (current==it->original) continue;
        if (current!=it->temporary) continue; // Preserve a concurrent edit.
        if (!write(*it,it->original) || read(*it)!=it->original) ok=false;
    }
    return ok && matches(plan,0) && clear();
}
bool RestoreGuard::supervise(const Plan &plan,int input,int timeoutMs,const std::function<bool()> &interrupted) const
{
    QElapsedTimer timer;
    timer.start();
    pollfd pipe{input,POLLIN,0};
    bool completed = false;
    while (!interrupted() && matches(plan,plan.size())) {
        const int left = timeoutMs-int(timer.elapsed());
        if (left<=0) break;
        const int state = poll(&pipe,1,qMin(100,left));
        if (state!=0) {
            completed = state>0 && (pipe.revents & POLLHUP) && !interrupted();
            break;
        }
    }
    return restore(plan) && completed;
}
}
