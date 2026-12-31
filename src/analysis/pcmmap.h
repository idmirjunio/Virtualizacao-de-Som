#pragma once
#include "inventory.h"
#include <QVariant>

namespace Kvirt {
// One observed ALSA subdevice and its channel interval on a codec converter.
struct PcmBinding {
    int device, stream, offset, width, channels;
    bool capture;
};
using PcmMap = QMap<QString,PcmBinding>;
QVariantMap encodeBindings(const PcmMap &map);
PcmMap measuredPcms(const Hardware &hw,const QVariantList &history);
QString pcmFor(const Hardware &hw,const Widget &converter,const PcmMap &measured);
int preferredWidth(const Hardware &h,const Pcm &pcm);
}
