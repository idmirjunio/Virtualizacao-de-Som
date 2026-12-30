#pragma once

#include "verification/probe.h"

namespace Kvirt {
bool batchable(int id);
int coveredChecks(int id);
QString stepName(int id);

// One authorization fixes the set of endpoints. Only the negotiated PCM parameters
// may be filled in later, using the results of the first step.
struct BatchPlan {
    Request negotiation, flow;
    QList<int> stages;
    QStringList excluded, targets;
    QString reason, limitation;
    bool captureAvailable = false;
    int reused = 0;

    int seconds(int stage) const;
    int count(int first = 0) const;
    QVariantMap preview(const QString &ticket, bool capture, bool repeat) const;
};

BatchPlan planBatch(const Hardware &h, const QVariantList &history, const Retask &profile,
                    bool capture, bool repeat, const QString &scope);
Request selectFormats(const Hardware &h, const Request &base, const QList<PcmFormat> &supported);
Request storedFormats(const Hardware &h, const Request &base, const QVariantMap &record);
void tagResults(const Hardware &h, const Request &request, const QList<PcmFormat> &supported,
                QVariantList &records);
}
