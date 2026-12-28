#pragma once
#include "graph.h"

namespace Kvirt {
struct Result {
    Graph graph;
    QString message;
    bool pending = false;
    bool confirmation = false;
};
Result inspect(const Revision &revision, bool apply, bool confirmed = false);
}
