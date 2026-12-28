#include "graph.h"

namespace Kvirt {
bool Node::ownedBy(const Device &d) const
{
    return name == d.nodeName() && uuid == d.uuid && owner == "kcm_virtualizacao"
        && mediaClass == d.mediaClass() && isVirtual;
}

QStringList Interface::missing() const
{
    QStringList result;
    for (int i = 0; i < expected; ++i)
        if (!ports.contains(i))
            result << QString::number(i+1);
    return result;
}

QString Card::problem() const
{
    if (conflict) return "Identificação ambígua";
    if (!supportsPro) return "Pro Áudio indisponível";
    if (current != "pro-audio") return "Aguardando Pro Áudio";
    if (!locked) return "Trava do WirePlumber não confirmada";
    if (limited) return "Limite de canais detectado na placa";
    if (expectedInterfaces.isEmpty()) return "Mapa do perfil não informado";
    for (const auto &id : expectedInterfaces)
        if (!interfaces.contains(id)) return "Interface ausente (" + id + ")";
    for (const auto &dev : interfaces) {
        if (dev.inconsistent || dev.expected < 1 || dev.ports.size() != dev.expected || !dev.missing().isEmpty())
            return "Mapa de canais incompleto ou divergente em " + dev.label;
    }
    return {};
}

QString Card::detail() const
{
    QStringList lines;
    lines << "Perfis: " + profiles.join(", ") << "Ativo: " + current;
    const auto issue = problem();
    lines << (issue.isEmpty() ? "Pro Áudio travado" : issue);
    for (const auto &dev : interfaces) {
        lines << QString("%1 · %2 (%3/%4)").arg(dev.direction,dev.label).arg(dev.ports.size()).arg(dev.expected);
        for (auto it=dev.ports.cbegin(); it!=dev.ports.cend(); ++it)
            lines << QString("  %1. %2").arg(it.key()+1).arg(it.value());
        if (!dev.missing().isEmpty())
            lines << "Ausentes: " + dev.missing().join(", ");
    }
    return lines.join('\n');
}

QString Graph::status(const Device &d) const
{
    if (!d.enabled) return "Desativado";
    if (!error.isEmpty()) return "Pendente";
    const Node *match = nullptr;
    for (const auto &node : nodes) {
        if (node.name != d.nodeName()) continue;
        if (match || !node.ownedBy(d)) return "Conflito";
        match = &node;
    }
    for (const auto &id : d.cards)
        if (cards.value(id).conflict) return "Conflito";
    if (!match || match->failed || match->description != d.name || match->channels != d.channels
        || !linkErrors({d},*this).isEmpty())
        return "Pendente";
    return match->busy ? "Em uso" : "Disponível";
}

Delta reconcile(const Devices &desired, const Devices &previous, const Graph &graph)
{
    QMap<QString,Device> known, target;
    for (const auto &d : previous)
        known.insert(d.nodeName(),d);
    for (const auto &d : desired) {
        known.insert(d.nodeName(),d);
        if (d.enabled) target.insert(d.nodeName(),d);
    }
    Delta delta;
    for (const auto &d : known) {
        QList<Node> matches;
        for (const auto &n : graph.nodes)
            if (n.name == d.nodeName()) matches.append(n);
        if (matches.size()>1 || (!matches.isEmpty() && !matches.first().ownedBy(d))) {
            delta.conflicts.append(d.nodeName());
            continue;
        }
        const bool wanted = target.contains(d.nodeName());
        if (!matches.isEmpty()) {
            const auto &n = matches.first();
            if (wanted && n.channels == d.channels && n.description == d.name)
                continue;
            delta.remove.append(n);
        }
        if (wanted) delta.create.append(d);
    }
    return delta;
}

QStringList linkErrors(const Devices &desired, const Graph &graph)
{
    QStringList result;
    QSet<QString> checked;
    for (const auto &d : desired) {
        if (!d.enabled) continue;
        for (const auto &id : d.cards) {
            if (checked.contains(id)) continue;
            checked.insert(id);
            auto card = graph.cards.constFind(id);
            if (card == graph.cards.cend())
                result << id + " — placa desconectada";
            else if (!card->problem().isEmpty())
                result << card->name + " — " + card->problem();
        }
    }
    return result;
}
}
