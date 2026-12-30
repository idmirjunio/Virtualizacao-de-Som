#include "retask.h"
#include "verification/probe.h"
#include <QFile>
#include "verification/restore.h"
#include <KLocalizedString>
#include <QRegularExpression>

namespace Kvirt {
QString validityName(Validity state)
{
    switch (state) {
    case Validity::Verified: return i18n("Verificado");
    case Validity::Pending: return i18n("Pendente");
    case Validity::Incompatible: return i18n("Incompatível");
    case Validity::Stale: return i18n("Desatualizado");
    default: return i18n("Desconhecido");
    }
}

namespace {
QStringList layout(int n)
{
    static const QStringList named{"","MONO","FL FR","FL FR LFE","FL FR RL RR","FL FR FC RL RR",
        "FL FR FC LFE RL RR","FL FR FC LFE RC SL SR","FL FR FC LFE RL RR SL SR"};
    return named.value(n).split(' ',Qt::SkipEmptyParts);
}
QStringList names(const QList<Arrangement> &arrangements)
{
    QStringList result;
    for (auto &a : arrangements) result << a.label;
    return result;
}
QString pcmFor(const Hardware &hw,const Route &route)
{
    const auto w = hw.topology.nodes.value(route.converter);
    if (!w.pcm.isEmpty()) return w.pcm;
    if (w.stream<=0) return {};
    QSet<QString> possible;
    for (auto &other : hw.topology.nodes)
        if (other.id.section('/',0,0)==w.id.section('/',0,0) && other.type==w.type && other.stream==w.stream
            && !other.pcm.isEmpty()) possible.insert(other.pcm);
    if (possible.size()!=1) return {};
    for (auto &p : hw.pcms)
        if (p.advancing && p.capture==route.capture && QString::number(p.device)==*possible.begin()) return *possible.begin();
    return {};
}
QString location(const Widget &w)
{
    auto name = w.pin.section("] ",1);
    name.replace(" at Ext Rear",i18n(" · traseira")).replace(" at Ext Front",i18n(" · frontal"));
    name.replace("Line Out",i18n("Saída de linha")).replace("Line In",i18n("Entrada de linha"))
        .replace("HP Out",i18n("Fone")).replace("Mic",i18n("Microfone"));
    static const QMap<QString,QString> colors{{"Blue",i18n("Azul")},{"Pink",i18n("Rosa")},{"Green",i18n("Verde")},
        {"Black",i18n("Preto")},{"Orange",i18n("Laranja")},{"Red",i18n("Vermelho")},{"Grey",i18n("Cinza")}};
    const auto raw = w.color.section("Color = ",1);
    const auto color = colors.value(raw,raw);
    return QStringList{w.id,name,color}.filter(QRegularExpression(".+")).join(" · ");
}
}

void Retask::reset() { *this = Retask{}; }

void Retask::update(const Hardware &h,const Report &r,const QVariantList &records)
{
    if (h.index<0 || h.ambiguous || h.token.isEmpty() || h.config.isEmpty()) { reset(); return; }
    const bool changed = h.token!=hw.token || h.config!=hw.config || h.session.sessionId!=hw.session.sessionId;
    hw=h;
    report=r;
    history=records;
    if (changed) {
        layouts();
        choose(choices[0].size()>1?1:0,choices[0].size()==1 && choices[1].size()>1?1:0);
    } else render();
}

void Retask::layouts()
{
    candidates = hw.solution.routes;
    std::stable_sort(candidates.begin(),candidates.end(),[](const Route &a,const Route &b){
        if (a.converter!=b.converter) return a.converter<b.converter;
        return a.active>b.active;
    });
    for (int dir : {0,1}) {
        auto &list = choices[dir];
        list = {{dir?i18n("Sem captura"):i18n("Sem reprodução")}};
        int max = hw.solution.channels[dir];
        if (max>0) {
            const QString source = i18n("Calculado · HDA");
            if (!dir && max>=2) list << Arrangement{i18n("Estéreo 2.0"),source,layout(2),2};
            list << Arrangement{dir?i18n("1 entrada"):i18n("Mono"),source,dir?QStringList{}:layout(1),1};
            if (!dir && !hw.solution.mirrors.isEmpty())
                list << Arrangement{i18n("Mono repetido em vários jacks"),source,layout(1),1,true};
            QSet<QString> jacks,converters;
            for (auto &a : candidates) if (a.capture==dir) { jacks << a.jack; converters << a.converter; }
            if (!dir && max>=4 && !hw.solution.mirrors.isEmpty() && jacks.size()>hw.solution.best[0].size())
                list << Arrangement{i18n("%1 canais com cópias",max),source,{},max,true};
            for (int n=2;n<=max;++n) {
                if (dir) list << Arrangement{i18n("%1 canais de entrada",n),source,{},n};
                else {
                    if (n<=qMin(jacks.size(),converters.size()))
                        list << Arrangement{i18n("%1 saídas mono independentes",n),source,{},n,false,true};
                    if (n==2) continue;
                    const QStringList surround{"","","","2.1","4.0","5.0","5.1","6.1","7.1"};
                    list << Arrangement{n<=8?i18n("Surround %1",surround[n]):i18n("%1 canais de saída",n),source,layout(n),n};
                    if (n==3) list << Arrangement{i18n("Surround 3.0"),source,{"FL","FR","FC"},n};
                    if (n==4) list << Arrangement{i18n("Surround 3.1"),source,{"FL","FR","FC","LFE"},n};
                    if (n==5) list << Arrangement{i18n("Surround 4.1"),source,{"FL","FR","RL","RR","LFE"},n};
                    if (n==7) list << Arrangement{i18n("Surround 7.0"),source,{"FL","FR","FC","RL","RR","SL","SR"},n};
                }
            }
        }
    }
    auto logical = [&](bool input,int count,QStringList positions,QString pcm,QString iface,QString source){
        if (count<1 || count>65536) return;
        if (positions.size()!=count) positions.clear();
        auto &list = choices[input];
        for (auto &item : list)
            if (item.channels==count && item.positions==positions && item.interface==iface && item.pcm==pcm) return;
        QString name = i18n("%1 canais · %2",count,iface);
        if (count==1) name=i18n("Mono · %1",iface);
        list << Arrangement{name,source,positions,count,false,false,pcm,iface};
    };
    for (auto it=hw.session.interfaces.cbegin();it!=hw.session.interfaces.cend();++it) {
        const auto &p = it.value();
        if (p.inconsistent || !p.missing().isEmpty() || p.expected!=p.ports.size()) continue;
        logical(p.capture,p.expected,p.positions,p.pcm,i18n("Interface %1",it.key()),i18n("Anunciado · PipeWire"));
    }
    for (auto &stream : hw.usb) {
        bool input=false;
        QString iface;
        int n=0;
        QStringList positions;
        auto flush = [&]{
            if (n) logical(input,n,positions,{},stream.section('\n',0,0)+" / "+iface,i18n("Anunciado · USB"));
            n=0;
            positions.clear();
        };
        for (auto line : stream.split('\n')) {
            line=line.simplified();
            if (line=="Playback:" || line=="Capture:") { flush(); input=line=="Capture:"; }
            if (line.startsWith("Interface ")) { flush(); iface=line.section(' ',1); }
            if (line.startsWith("Altset ")) flush();
            if (line.startsWith("Channels:")) n=line.section(' ',1).toInt();
            if (line.startsWith("Channel map:")) positions=line.mid(12).simplified().split(' ',Qt::SkipEmptyParts);
        }
        flush();
    }
}

void Retask::choose(int out,int in)
{
    if (out<0 || in<0 || out>=choices[0].size() || in>=choices[1].size()) return;
    chosen[0]=out;
    chosen[1]=in;
    current=0;
    variants.clear();
    partial.clear();
    cursor.clear();
    seen.clear();
    if (out || in) cursor << 0;
    generate();
}
void Retask::generate()
{
    const auto &out = choices[0][chosen[0]], &in = choices[1][chosen[1]];
    const int required[2]{out.interface.isEmpty()?out.channels:0,in.interface.isEmpty()?in.channels:0};
    const int target=variants.size()+12;
    int budget=10000;
    while (!cursor.isEmpty() && variants.size()<target && --budget>0) {
        int used[2]{};
        for (auto &c : partial) used[c.route.capture]+=c.count;
        const bool input=used[0]>=required[0];
        auto back = [&]{cursor.removeLast(); if (!partial.isEmpty()) partial.removeLast();};
        if (input && used[1]>=required[1]) {
            Wiring wire=partial;
            if (out.mirror) {
                for (bool active : {true,false}) for (const auto &r : candidates) {
                    if (r.capture || r.active!=active) continue;
                    const auto source=std::find_if(partial.cbegin(),partial.cend(),[&](const Cable &c){
                        return !c.route.capture && c.route.converter==r.converter && c.count<=r.width;
                    });
                    if (source==partial.cend()) continue;
                    if (std::none_of(wire.cbegin(),wire.cend(),[&](const Cable &c){
                        return c.route.jack==r.jack || !c.route.compatible(r);
                    })) wire << Cable{r,source->first,source->count,source->pcm,out.origin};
                }
                if (wire.size()==partial.size()) { back(); continue; }
                std::sort(wire.begin(),wire.end(),[](const Cable &a,const Cable &b){
                    if (a.route.capture!=b.route.capture) return !a.route.capture;
                    if (a.first!=b.first) return a.first<b.first;
                    return a.route.jack<b.route.jack;
                });
            }
            for (int d : {0,1}) {
                const Arrangement &a = d?in:out;
                if (!a.interface.isEmpty()) {
                    Route r;
                    r.capture=d;
                    r.width=a.channels;
                    r.path << a.interface;
                    wire << Cable{r,0,a.channels,a.pcm,a.origin,Validity::Unknown};
                }
            }
            QStringList key;
            for (auto &c : wire) key << c.route.path.join(">")+QString::number(c.first);
            key.sort();
            if (!seen.contains(key.join("|"))) {
                seen << key.join("|");
                variants << wire;
            }
            back();
            continue;
        }
        if (cursor.last()>=candidates.size()) { back(); continue; }
        const auto &r=candidates[cursor.last()++];
        if (input!=r.capture || r.width<=0) continue;
        if (std::any_of(partial.cbegin(),partial.cend(),[&](const Cable &c){
            return c.route.jack==r.jack || (c.route.capture==input && c.route.converter>=r.converter) || !c.route.compatible(r);
        })) continue;
        const int width=qMin(!input && out.separate?1:r.width,required[input]-used[input]);
        partial << Cable{r,used[input],width,pcmFor(hw,r),input?in.origin:out.origin};
        cursor << 0;
    }
    render();
}
void Retask::variant(int index)
{
    if (index<0 || index>=variants.size()) return;
    current=index;
    render();
}
void Retask::more() { if (!cursor.isEmpty()) generate(); }
const Wiring &Retask::wiring() const
{
    static const Wiring empty;
    return variants.isEmpty()?empty:variants[current];
}

int Retask::direction(int id) const
{
    if (id==53 || id==50 || id==30 || id==88 || id==55 || id==59 || id==89) return 2;
    if (id==29 || id==42 || id==49 || id==81 || id==85) return 1;
    return chosen[0]?0:1;
}
QString Retask::scope(int id) const
{
    if (wiring().isEmpty()) return {};
    int d = direction(id);
    return d==2?digest(keys[0]+"|"+keys[1]):keys[d];
}
Wiring Retask::paths(int id) const
{
    Wiring result;
    int dir=direction(id);
    for (auto &c : wiring())
        if (!c.route.jack.isEmpty() && (dir==2 || dir==c.route.capture)) result << c;
    return result;
}

QStringList Retask::pins(int id) const
{
    QStringList result;
    const int dir=direction(id);
    for (auto &c : wiring()) {
        const auto &r=c.route;
        if (r.jack.isEmpty() || (dir!=2 && r.capture!=dir)) continue;
        if (id==30) result << r.jack+(r.capture?"=in":"=out");
        else result << r.jack;
    }
    return result;
}
QVariantMap Retask::defaults(int id) const
{
    QVariantList indices;
    QVariantMap widths;
    QSet<int> outputs;
    const int dir=direction(id);
    for (auto &c : wiring()) {
        if (dir!=2 && c.route.capture!=dir) continue;
        int index=-1;
        for (int i=0;i<hw.pcms.size();++i) {
            auto &p=hw.pcms[i];
            if (p.capture!=c.route.capture || p.sub!=0 || (!c.pcm.isEmpty() && c.pcm!=QString::number(p.device))) continue;
            if (index>=0) { index=-1; break; }
            index=i;
        }
        if (index<0) return {};
        if (!indices.contains(index)) indices << index;
        if (!c.route.capture) {
            if (outputs.contains(c.first)) continue;
            outputs << c.first;
        }
        auto key=QString::number(index);
        widths[key]=widths.value(key).toInt()+c.count;
    }
    return {{"indices",indices},{"widths",widths}};
}
bool Retask::accepts(int id,const QList<int> &selected,const QMap<int,int> &widths,const QStringList &nodes) const
{
    if (scope(id).isEmpty()) return false;
    if (id==99) return selected.isEmpty() && nodes.isEmpty();
    if (id==30) return !nodes.isEmpty() && nodes==pins(id);
    if (needsHelper(id) || manualOnly(id)) return false;
    auto plan=defaults(id);
    auto indices=plan["indices"].toList();
    if (indices.isEmpty() || indices.size()!=selected.size()) return false;
    for (int i=0;i<indices.size();++i)
        if (indices[i].toInt()!=selected[i] || widths.value(selected[i],2)!=plan["widths"].toMap().value(QString::number(selected[i])).toInt()) return false;
    return nodes.isEmpty() || nodes==pins(id);
}

void Retask::render()
{
    const auto &out=choices[0][chosen[0]], &in=choices[1][chosen[1]];
    QStringList variantNames;
    for (int i=0;i<variants.size();++i) {
        QStringList jacks;
        for (const auto &c : variants[i]) if (!c.route.jack.isEmpty()) jacks << c.route.jack;
        auto letter = i<26?QString(QChar('A'+i)):QString::number(i+1);
        variantNames << (jacks.isEmpty()?i18n("Mapa lógico"):i18n("Ligação %1 · %2",letter,jacks.join(" / ")));
    }
    data={{"outputs",names(choices[0])},{"inputs",names(choices[1])},{"out",chosen[0]},{"input",chosen[1]},
        {"variants",variantNames},{"index",current},{"more",!cursor.isEmpty()},
        {"physical",hw.session.current.isEmpty()?i18n("Perfil físico desconhecido"):hw.session.current},
        {"blocked",hw.block},{"outCount",out.channels},{"inCount",in.channels}};
    if (variants.isEmpty()) {
        data["status"]=validityName(!cursor.isEmpty() || hw.solution.truncated || (!chosen[0] && !chosen[1])?
                                    Validity::Unknown:Validity::Incompatible);
        data["summary"]=!chosen[0] && !chosen[1]?i18n("Escolha uma direção com canais anunciados ou calculados."):
            i18n("Nenhuma ligação compatível encontrada. Confira os pinos e seletores compartilhados.");
        return;
    }
    // A shared stream can stop without a change to the physical profile.
    for (auto &c : variants[current])
        if (!c.route.jack.isEmpty()) c.pcm=pcmFor(hw,c.route);
    QSet<QString> devices[2];
    bool unresolved[2]{}, physical=true;
    QStringList summary;
    for (int d : {0,1}) {
        const auto &a=d?in:out;
        QStringList parts{QString::number(d),QString::number(a.channels),a.positions.join(","),a.interface,
                          QString::number(a.mirror),QString::number(a.separate)};
        for (const auto &c : wiring()) {
            if (c.route.capture!=d) continue;
            parts << c.route.path.join(">") << c.pcm << QString::number(c.first) << QString::number(c.count);
            if (c.pcm.isEmpty()) unresolved[d]=true;
            else devices[d] << c.pcm;
            if (c.route.jack.isEmpty()) physical=false;
        }
        keys[d]=a.channels?digest(parts.join("|")):QString{};
        if (!a.channels) continue;
        const QString method = devices[d].size()>1?i18n("PCMs associados"):
            unresolved[d]?i18n("PCM a identificar"):i18n("Um PCM");
        summary << QString("%1 · %2 · %3").arg(d?i18n("Captura"):i18n("Reprodução"),a.origin,method);
    }
    const bool distributed=devices[0].size()>1 || devices[1].size()>1;
    if (out.mirror) summary << i18n("Sinal compartilhado. Espelhamento a confirmar.");
    if (!physical) summary << i18n("Sem mapa físico para todos os canais. Contatos a identificar.");
    if (hw.solution.truncated) summary << i18n("Busca parcial. Há rotas ainda não avaliadas.");
    data["summary"]=summary.join("\n");
    data["key"]=scope(30);
    data["pins"]=pins(30);
    data["mirror"]=out.mirror;
    data["positions"]=out.positions;
    data["inputPositions"]=in.positions;
    QVariantList pending;
    QVariantMap states;
    QVariantMap statuses;
    bool missingTest=false;
    auto require = [&](int id,bool physicalProof=false) {
        const auto row = report.rows.value(id-1).toMap();
        Validity v=Validity::Pending;
        const auto &check=catalog()[id-1];
        if (check.mode==Mode::Automatic) {
            if (row.isEmpty() || row.value("proof").toInt()==Unknown) v=Validity::Unknown;
            else if (row["state"].toInt()==Done && row["proof"].toInt()>=Declared) v=Validity::Verified;
        } else {
            const auto key=scope(id);
            for (auto it=history.crbegin();it!=history.crend();++it) {
                const auto record=it->toMap();
                if (record.value("id").toInt()!=id || record.value("board")!=hw.key ||
                    record.value("route")!=key || record.value("version").toInt()!=1) continue;
                if (record.value("config")!=hw.config) { if (v==Validity::Pending) v=Validity::Stale; continue; }
                if (record.contains("state") && record.value("state").toInt()==Done && record.value("proof").toInt()>=(physicalProof?Physical:Observed)
                    && !record.value("session").toString().isEmpty()) {
                    v=Validity::Verified;
                    const auto contacts=record.value("contacts").toStringList();
                    if (id==82 && contacts.size()==out.channels) data["contacts"]=contacts;
                    if (physical && id==82 && contacts.size()!=out.channels) v=Validity::Pending;
                    if (physical && (id==81 || id==49) && contacts.size()!=in.channels) v=Validity::Pending;
                    if ((id==81 || id==49) && contacts.size()==in.channels) data["inputContacts"]=contacts;
                }
                break;
            }
        }
        states[QString::number(id)]=int(v);
        statuses[QString::number(id)]=validityName(v);
        if (v!=Validity::Verified) {
            pending << id;
            if (check.mode!=Mode::Automatic) missingTest=true;
        }
        return v;
    };
    for (int id : {1,2,3,4,5,6,7,51,52,61,62,64,65}) require(id);
    if (physical) for (int id : {16,19,31,33,34,37,38,40,54,92,93,94}) require(id);
    if (out.channels) {
        if (physical) for (int id : {8,23,35}) require(id);
        if (!out.separate && out.channels>=2 && out.channels<=8) {
            const bool lfe=out.positions.contains("LFE");
            const int layoutId=out.channels==3 && !lfe?72:out.channels==4 && lfe && out.positions.contains("FC")?72:
                out.channels==5 && !out.positions.contains("FC")?73:out.channels==7 && !lfe?76:68+out.channels;
            require(layoutId);
        }
        require(82,true);
        if (out.mirror) require(83,true);
        else if (out.separate) require(47,true);
        else if (out.channels>=2) require(out.channels%2?84:48,true);
        if (out.channels==2) require(43,true);
    }
    if (in.channels) {
        if (physical) for (int id : {9,22,36}) require(id);
        require(in.channels==1?81:49,true);
    }
    if (out.channels && in.channels) require(50);
    if (distributed) { require(55); require(59); }
    require(53);
    require(88);
    const bool needsChange=std::any_of(wiring().cbegin(),wiring().cend(),[&](const Cable &c){
        return !c.route.jack.isEmpty() && !hw.topology.nodes.value(c.route.jack).direction.contains(c.route.capture?"IN":"OUT");
    });
    if (needsChange) require(30);
    if (QFile::exists(journal(hw.key))) require(99);
    auto stateOf = [&](int id){ return Validity(states.value(QString::number(id)).toInt()); };
    auto status = [&](int d){
        if (!chosen[d]) return Validity::Unknown;
        if (unresolved[d]) return Validity::Unknown;
        for (auto entry : pending) {
            int id=entry.toInt();
            if (catalog()[id-1].mode!=Mode::Automatic && direction(id)==d) return stateOf(id);
        }
        return Validity::Verified;
    };
    const auto output=status(0), input=status(1);
    data["outputStatus"]=validityName(output);
    data["inputStatus"]=validityName(input);
    Validity total=Validity::Verified;
    if (states.values().contains(int(Validity::Stale))) total=Validity::Stale;
    else if (!physical || unresolved[0] || unresolved[1]) total=Validity::Unknown;
    else if (missingTest || !hw.block.isEmpty() || report.rows.isEmpty() ||
             (out.channels && !data.contains("contacts")) || (in.channels && !data.contains("inputContacts"))) total=Validity::Pending;
    data["status"]=validityName(total);
    data["pending"]=pending;
    data["requirements"]=statuses;
    QVariantList cables;
    for (auto &c : variants[current]) {
        const auto &r=c.route;
        c.validity=r.jack.isEmpty()?Validity::Unknown:r.capture?input:output;
        const auto &w=hw.topology.nodes.value(r.jack);
        const QString name=r.jack.isEmpty()?i18n("Conector a identificar"):location(w);
        auto description = r.path.join(" → ");
        if (!c.pcm.isEmpty()) description = r.capture?description+" → PCM "+c.pcm:"PCM "+c.pcm+" → "+description;
        cables << QVariantMap{{"jack",r.jack},{"name",name},{"input",r.capture},{"origin",c.origin},
            {"path",description},{"active",r.active && !r.jack.isEmpty()},{"state",validityName(c.validity)},
            {"first",c.first+(r.capture?out.channels:0)},{"count",c.count},{"pcm",c.pcm}};
    }
    data["wires"]=cables;
}
}
