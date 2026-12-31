#include "inventory.h"
#include <KLocalizedString>
#include <QCryptographicHash>
#include <QFile>
#include <QDir>
#include <QRegularExpression>
#include <QThread>
#include <sys/ioctl.h>
#include <sound/asound.h>

namespace Kvirt {
QString digest(const QString &value)
{
    return QCryptographicHash::hash(value.toUtf8(),QCryptographicHash::Sha256).toHex();
}
QString readText(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    return QString::fromUtf8(f.read(1024*1024)).trimmed();
}
QMap<QString,std::optional<bool>> jackStates(const QStringList &controls)
{
    // ALSA also exposes settings such as "Jack Mode" and "Jack Detect".
    static const QRegularExpression jackName(R"((?:^| )Jack(?: #\d+)?$)");
    QMap<QString,std::optional<bool>> states;
    for (const auto &line : controls) {
        const auto name = line.section(" = ",0,0).trimmed();
        if (!jackName.match(name).hasMatch()) continue;
        const auto value = line.section(" = ",1).trimmed();
        std::optional<bool> connected;
        // Phantom jacks represent fixed connections without a presence sensor.
        if (!name.contains("Phantom Jack") && (value=="0" || value=="1"))
            connected = value=="1";
        if (states.contains(name) && states.value(name)!=connected)
            connected.reset();
        states.insert(name,connected);
    }
    return states;
}
static QString field(const QString &data, const QString &key)
{
    for (auto line : data.split('\n'))
        if (line.startsWith(key)) return line.mid(key.size()).trimmed();
    return {};
}
QString Hardware::label() const
{
    return QString("%1 · %2 · %3 (#%4)").arg(name,bus,key.left(7)).arg(index);
}
QString Hardware::pinSignature() const
{
    QStringList values = initial+overrides+user+hints;
    for (const auto &w : topology.nodes)
        values << w.id+w.pin+w.caps+w.direction+QString::number(w.selected)+w.sources.join(",")+w.amps;
    return digest(values.join('|'));
}
bool Hardware::sameDevice(const Hardware &o) const
{
    return !ambiguous && !o.ambiguous && !token.isEmpty() && token==o.token && index==o.index && id==o.id;
}
QString Pcm::label() const
{
    return QString("PCM %1.%2 · %3 · %4").arg(device).arg(sub)
        .arg(capture?i18n("Captura"):i18n("Reprodução"),name);
}

QList<Hardware> AlsaInventory::cards(const Graph &graph) const
{
    QList<Hardware> result;
    const QString proc = base+"/proc/asound/";
    const QString sys = base+"/sys/class/sound/";
    const auto names = readText(proc+"cards");
    const auto modules = readText(proc+"modules");
    static const QRegularExpression cardPattern("^card([0-9]+)$");
    for (auto dir : QDir(sys).entryList({"card*"},QDir::Dirs)) {
        auto m = cardPattern.match(dir);
        if (!m.hasMatch()) continue;
        Hardware h;
        h.index = m.captured(1).toInt();
        QString device = QFileInfo(sys+dir+"/device").canonicalFilePath();
        if (device.isEmpty() || device.contains("/devices/virtual/")) continue;
        h.path = device.mid(base.size());
        h.id = readText(proc+dir+"/id");
        if (h.id.isEmpty()) h.id = readText(sys+dir+"/id");
        const auto event = readText(device+"/uevent");
        auto driver = field(event,"DRIVER=");
        for (auto line : modules.split('\n')) {
            line = line.simplified();
            if (line.section(' ',0,0)==m.captured(1)) h.driver = line.section(' ',1);
        }
        if (QStringList{"snd_dummy","snd_aloop","snd_virmidi"}.contains(h.driver)) continue;
        if (h.driver!=driver) h.driver += " "+driver;
        h.name = h.id;
        for (auto line : names.split('\n')) {
            if (line.simplified().section(' ',0,0)==m.captured(1) && line.contains(" - "))
                h.name = line.section(" - ",1).trimmed();
        }
        if (event.contains("DEVTYPE=usb_interface")) {
            h.bus = "USB";
            h.product = field(event,"PRODUCT=");
            h.serial = readText(device+"/../serial");
        } else if (event.contains("PCI_ID=")) {
            h.bus = QFileInfo::exists(device+"/current_link_speed")?"PCIe":"PCI";
            h.product = field(event,"PCI_ID=")+" / "+field(event,"PCI_SUBSYS_ID=")+" / "+readText(device+"/revision");
        } else {
            h.bus = h.path.contains("/platform/")?"Platform":i18n("Outro");
            h.product = field(event,"MODALIAS=");
        }
        auto codecDir = QDir(sys);
        QStringList codecs;
        for (auto hw : codecDir.entryList({QString("hwC%1D*").arg(h.index)},QDir::Dirs)) {
            auto prefix = sys+hw+"/";
            codecs << hw.section('D',-1)+":"+readText(prefix+"vendor_id")+":"+readText(prefix+"subsystem_id")+":"+readText(prefix+"revision_id");
        }
        const auto physical = h.serial.isEmpty()?h.path:h.serial;
        h.key = digest(physical+"|"+h.product+"|"+codecs.join(","));
        h.token = digest(h.key+h.path+h.id);
        h.ambiguous = h.id.isEmpty() || h.product.isEmpty();
        if (environmentError().isEmpty() && graph.error.isEmpty()) {
            for (const auto &card : graph.cards) {
                if (card.alsaIndex!=m.captured(1)) continue;
                const bool mismatch = (!card.alsaId.isEmpty() && card.alsaId!=h.id)
                    || (!card.sysPath.isEmpty() && !card.sysPath.contains(h.path.mid(4)+"/sound/"+dir));
                if (card.conflict || !h.session.key.isEmpty() || mismatch) h.ambiguous = true;
                else h.session = card;
            }
        } else if (!environmentError().isEmpty()) h.block = i18n("Servidor personalizado. Apenas ALSA local.");
        if (!graph.error.isEmpty() || h.session.key.isEmpty()) h.errors << i18n("Sem correlação com o WirePlumber local.");
        for (auto &previous : result)
            if (previous.key==h.key) previous.ambiguous = h.ambiguous = true;
        result << h;
    }
    for (auto &h : result) {
        if (h.ambiguous) {
            h.block = i18n("Identidade ausente ou em conflito. Confira o barramento e a placa.");
            h.session = {};
        }
    }
    return result;
}

// Use a read-only descriptor even on cards where a mixer would normally open read/write.
static void controls(Hardware &h)
{
    QFile file(QString("/dev/snd/controlC%1").arg(h.index));
    snd_ctl_elem_list list{};
    if (!file.open(QIODevice::ReadOnly|QIODevice::Unbuffered)
        || ioctl(file.handle(),SNDRV_CTL_IOCTL_ELEM_LIST,&list)<0 || list.count>8192) {
        h.errors << i18n("Controles ALSA inacessíveis.");
        return;
    }
    QList<snd_ctl_elem_id> ids(list.count);
    list.space = list.count;
    list.pids = ids.data();
    if (ioctl(file.handle(),SNDRV_CTL_IOCTL_ELEM_LIST,&list)<0) return;
    for (uint n=0; n<list.used; ++n) {
        auto id = ids[n];
        snd_ctl_elem_info info{};
        snd_ctl_elem_value v{};
        v.id = info.id = id;
        if (ioctl(file.handle(),SNDRV_CTL_IOCTL_ELEM_INFO,&info)<0 || info.count>128) continue;
        auto name = QString::fromLocal8Bit(reinterpret_cast<char *>(id.name),strnlen(reinterpret_cast<char *>(id.name),sizeof(id.name)));
        QStringList values;
        if (ioctl(file.handle(),SNDRV_CTL_IOCTL_ELEM_READ,&v)==0) {
            for (uint i=0; i<info.count; ++i) {
                if (info.type==SNDRV_CTL_ELEM_TYPE_ENUMERATED) {
                    info.value.enumerated.item = v.value.enumerated.item[i];
                    if (ioctl(file.handle(),SNDRV_CTL_IOCTL_ELEM_INFO,&info)==0)
                        values << QString::fromLocal8Bit(info.value.enumerated.name);
                } else if (info.type==SNDRV_CTL_ELEM_TYPE_INTEGER || info.type==SNDRV_CTL_ELEM_TYPE_BOOLEAN)
                    values << QString::number(v.value.integer.value[i]);
            }
        }
        if (values.isEmpty() && name.endsWith("Jack")) values << "?";
        if (!values.isEmpty()) h.controls << QString("%1 #%2 = %3").arg(name).arg(id.index).arg(values.join("/"));
    }
}

void AlsaInventory::inspect(Hardware &h, const std::atomic_bool *cancel) const
{
    auto stop = [&]{return cancel && cancel->load();};
    const auto dir = base+QString("/proc/asound/card%1/").arg(h.index);
    const auto sys = base+QString("/sys/class/sound/hwC%1D").arg(h.index);
    QDir d(dir);
    QStringList paths, positions;
    for (auto item : d.entryList({"pcm*p","pcm*c"},QDir::Dirs)) {
        const auto pcm = dir+item+"/";
        const auto name = field(readText(pcm+"info"),"name:");
        for (auto sub : QDir(pcm).entryList({"sub*"},QDir::Dirs)) {
            auto path = pcm+sub+"/";
            auto status = readText(path+"status");
            Pcm p{item.mid(3,item.size()-4).toInt(),sub.mid(3).toInt(),item.endsWith('c'),name,
                  status.section('\n',0,0),readText(path+"hw_params")};
            if (p.status!="closed") h.usage << p.label()+" "+p.status;
            paths << path;
            positions << field(status,"hw_ptr").section(':',1).trimmed();
            h.pcms << p;
        }
    }
    for (auto item : d.entryList({"codec#*"},QDir::Files)) {
        if (stop()) return;
        h.topology.parse(readText(dir+item));
        auto slot = item.section('#',1);
        auto prefix = sys+slot+"/";
        auto save = [&](QString name, QStringList &target) {
            if (!QFileInfo::exists(prefix+name)) return;
            auto value = readText(prefix+name);
            target << slot+"/"+name+"\n"+(value.isEmpty()?i18n("Sem dados legíveis"):value);
        };
        save("init_pin_configs",h.initial);
        save("driver_pin_configs",h.overrides);
        save("user_pin_configs",h.user);
        save("hints",h.hints);
    }
    if (!h.topology.codecs.isEmpty()) {
        auto patch = readText(base+"/sys/module/snd_hda_intel/parameters/patch");
        if (!patch.isEmpty()) {
            auto entries = patch.split(',');
            entries.removeDuplicates();
            entries.removeAll("(null)");
            h.patches = entries;
        }
    }
    for (auto item : d.entryList({"stream*"},QDir::Files)) {
        auto lines = readText(dir+item).section('\n',1).split('\n');
        lines.removeIf([](QString line){ return line.contains("Status:") || line.contains("Momentary") || line.contains("Packet Size"); });
        h.usb << item+"\n"+lines.join('\n').trimmed();
    }
    for (auto item : d.entryList({"eld#*"},QDir::Files)) {
        QStringList eld;
        for (auto line : readText(dir+item).split('\n'))
            if (line.startsWith("sad") || line.startsWith("eld_valid") || line.startsWith("monitor_present")
                || line.startsWith("connection_type") || line.startsWith("codec_")) eld << line.simplified();
        h.digital << item+" "+eld.join(", ");
    }
    if (stop()) return;
    if (base.isEmpty()) controls(h);
    for (const auto &iface : h.session.interfaces) {
        if (iface.busy) h.usage << iface.direction+" PCM "+iface.pcm;
    }
    h.busy = !h.usage.isEmpty();
    if (h.busy) QThread::msleep(35);
    for (int i=0;i<h.pcms.size();++i) {
        auto status = readText(paths[i]+"status");
        auto &p = h.pcms[i];
        p.advancing = p.status.contains("RUNNING") && status.contains("RUNNING") && !positions[i].isEmpty()
            && field(status,"hw_ptr").section(':',1).trimmed().toLongLong()>positions[i].toLongLong()
            && p.params==readText(paths[i]+"hw_params");
    }
    h.solution = solve(h.topology,cancel);
    QStringList config = h.initial+h.overrides+h.user+h.hints+h.usb+h.digital;
    config << h.session.current;
    config << h.pinSignature();
    for (const auto &p : h.pcms) config << p.label();
    for (const auto &i : h.session.interfaces) config << i.pcm+i.positions.join(",")+i.direction;
    h.config = digest(config.join('|'));
}
}
