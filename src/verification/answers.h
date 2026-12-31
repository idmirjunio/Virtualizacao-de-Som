#pragma once
#include <QVariant>

namespace Kvirt {
// The UI gets the alternatives, never the order measured by the probe.
struct AnswerForm {
    QString prompt;
    QStringList rows, options, contacts;
    QVariantList values;
    bool radio=false;

    QVariantMap view() const;
    bool record(QVariantMap &sample,const QVariantList &choices,const QVariantList &pins,QString &notice) const;
};
AnswerForm answerForm(int id,const QVariantMap &sample = {});
}
