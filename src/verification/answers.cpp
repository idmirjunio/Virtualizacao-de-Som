#include "answers.h"
#include "probe.h"
#include <KLocalizedString>

namespace Kvirt {
namespace {
// Only positive channel numbers, counts and frequencies can match a measurement.
enum Observation { Silent=-1, Mixed=-2, Unsure=-3, Other=-4 };
bool integer(const QVariant &value)
{
    const auto type=value.typeId();
    return type==QMetaType::Int || (type==QMetaType::Double && value.toDouble()==value.toInt());
}
}

AnswerForm answerForm(int id,const QVariantMap &sample)
{
    AnswerForm form;
    const int channels=sample.value("channels").toInt();
    auto option=[&](int value,QString label) {
        form.values << value;
        form.options << label;
    };
    if (id==15) {
        form.rows << i18n("Quantos conectores físicos você conferiu?");
        for (int i=1;i<=256;++i) option(i,QString::number(i));
        return form;
    }
    if (id==29) {
        form.rows << i18n("Que sinal você aplicou às entradas?");
        option(1,i18n("Tom de teste"));
        option(2,i18n("Voz ou música"));
        option(Silent,i18n("Nenhum sinal"));
        option(Other,i18n("Outro sinal"));
        option(Unsure,i18n("Não sei"));
        form.radio=true;
        return form;
    }
    if (id==87 || id==89) {
        form.rows << i18n("Como você ligou as saídas às entradas?");
        option(1,i18n("Uma saída por entrada, na mesma ordem"));
        option(2,i18n("Em outra ordem"));
        option(Other,i18n("Ligação incompleta ou sem retorno"));
        option(Unsure,i18n("Não sei"));
        form.radio=true;
        return form;
    }
    if (channels<1 || channels>probeBudget) return {};
    if (id==49 || id==81 || id==82)
        form.contacts={i18n("Ponta (Tip)"),i18n("Anel (Ring)"),i18n("Segundo anel (Ring 2)"),i18n("Corpo (Sleeve)")};
    if (id==42 || id==49 || id==81 || id==85) {
        form.prompt=i18n("Qual frequência você aplicou em cada entrada?");
        for (int i=1;i<=channels;++i) form.rows << i18n("Entrada %1",i);
        for (int hz=400;hz<=1100;hz+=100) option(hz,i18n("%1 Hz",QString::number(hz)));
        option(Silent,i18n("Sem sinal"));
        option(Other,i18n("Outra frequência"));
    } else if (isolatedBeeps(id)) {
        form.prompt=i18n("Onde você ouviu cada bipe? Marque na ordem em que ouviu.");
        for (int i=1;i<=channels;++i) form.rows << i18n("Bipe %1",i);
        if (channels==2) {
            option(1,i18n("Esquerda"));
            option(2,i18n("Direita"));
            option(Mixed,i18n("Ambos os lados"));
            form.radio=true;
        } else {
            for (int i=1;i<=channels;++i) option(i,i18n("Canal %1",i));
            if (channels>1) option(Mixed,i18n("Vários canais"));
        }
        option(Silent,i18n("Silêncio"));
    } else if (hasBeeps(id)) {
        form.prompt=i18n("Quantos bipes você ouviu em cada saída?");
        form.rows=sample.value("slotsByJack").toStringList();
        if (form.rows.isEmpty()) {
            const auto targets=sample.value("targets").toStringList();
            for (int i=0;i<channels;++i) {
                const auto side=i%2 ? i18n("Direita") : i18n("Esquerda");
                if (targets.size()==channels) form.rows << i18n("Saída %1 · %2",i+1,targets[i]);
                else if (targets.size()*2==channels) form.rows << targets[i/2]+" · "+side;
                else form.rows << (channels==2?side:i18n("Canal %1",i+1));
            }
        }
        for (int i=1;i<=channels;++i) option(i,i18np("%1 bipe","%1 bipes",i));
        option(Silent,i18n("Silêncio"));
        option(Mixed,i18n("Sinais misturados"));
        option(Other,i18n("Outra quantidade"));
    } else return {};
    option(Unsure,i18n("Não sei"));
    return form;
}

QVariantMap AnswerForm::view() const
{
    return {{"prompt",prompt},{"rows",rows},{"options",options},{"values",values},
            {"radio",radio},{"contacts",contacts}};
}

bool AnswerForm::record(QVariantMap &sample,const QVariantList &choices,const QVariantList &pins,QString &notice) const
{
    if (rows.isEmpty() || choices.size()!=rows.size()) return false;
    const int id=sample.value("id").toInt();
    const int channels=sample.value("channels").toInt();
    const auto expected=sample.value("expected").toList();
    QVariantList selected;
    QStringList observed, selectedPins;
    for (const auto &value : choices) {
        if (!integer(value)) return false;
        const int index=values.indexOf(value.toInt());
        if (index<0) return false;
        observed << options[index];
        selected << value.toInt();
    }
    if (!pins.isEmpty()) {
        if (contacts.isEmpty() || pins.size()!=channels) return false;
        for (const auto &pin : pins) {
            if (!integer(pin) || pin.toInt()<0 || pin.toInt()>=contacts.size()) return false;
            selectedPins << contacts.at(pin.toInt());
        }
    }
    sample["choices"]=selected;
    sample["manual"]=true;
    if (id==15) {
        sample["count"]=selected.first();
        sample["answer"]=observed.first();
        sample["state"]=Done;
        sample["proof"]=Physical;
        notice=i18n("Contagem registrada.");
        return true;
    }
    sample["measurement"]=sample["answer"];
    sample.remove("expected");
    sample.remove("slotsByJack");
    const bool match=!expected.isEmpty() && expected==selected;
    const bool sufficient=(id==21 || id==43) ? channels==2 :
        id==82 ? channels>=1 : id==84 ? channels>=2 : sample.value("verified").toInt()>0;
    if (match && sufficient) {
        sample["count"]=sample.value("verified");
        sample["state"]=Done;
        sample["proof"]=Physical;
        if (!selectedPins.isEmpty()) sample["contacts"]=selectedPins;
        notice=i18n("Resposta confirmada.");
    } else if (expected.isEmpty()) notice=i18n("Resposta registrada. A medição continua parcial.");
    else if (isolatedBeeps(id) && channels==2 && expected.size()==2 && !match &&
             selected[0]==expected[1] && selected[1]==expected[0])
        notice=i18n("Você identificou os dois lados na ordem inversa.");
    else if (!match) notice=i18n("A resposta não confirmou o padrão do teste.");
    else notice=i18n("O padrão coincide. Faltam evidências para concluir o teste.");
    QStringList details{sample["measurement"].toString()};
    details << sample.value("targets").toStringList();
    for (int i=0;i<rows.size();++i) {
        const int index=values.indexOf(expected.value(i));
        details << (index<0 ? i18n("%1 · %2",rows[i],observed[i]) :
            i18n("%1 · resposta %2 · esperado %3",rows[i],observed[i],options[index]));
    }
    details << notice;
    sample["answer"]=details.join("\n");
    return true;
}
}
