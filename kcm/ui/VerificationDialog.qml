import QtQuick
import QtQuick.Controls as C
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

C.Dialog {
    id: dialog
    objectName: "verification"
    property var info: ({})
    property var selected: []
    property var targets: []
    property var widths: ({})
    readonly property bool negotiate: [53,56,57,58].includes(info.id)
    readonly property bool capturing: !!info.capture || (!!info.optionalCapture &&
        info.pcms.some(p => p.capture && selected.includes(p.index)))
    property var form: null
    property bool responding: false
    readonly property int outputChannels: (info.pcms || []).reduce((sum, p) =>
        sum + (!p.capture && selected.includes(p.index) ? (widths[p.index] || 2) : 0), 0)
    readonly property int inputChannels: (info.pcms || []).reduce((sum, p) =>
        sum + (p.capture && selected.includes(p.index) ? (widths[p.index] || 2) : 0), 0)
    readonly property bool overLimit: Math.max(outputChannels, inputChannels) > (info.probeBudget || 0)
    readonly property bool writing: form !== null
    readonly property bool listening: !writing && !!info.beeps
    readonly property int levelDb: listening ? Math.round(volume.value) : -40
    readonly property int plays: listening && repeatBeeps.checked ? beepPlays.value : 1
    readonly property int pauseSeconds: plays > 1 ? beepPause.value : 2
    readonly property var beepPlan: listening ?
        kcm.analysis.beepPreview(info.id, outputChannels, levelDb, plays, pauseSeconds) : ({})
    function begin(id) { openReview(id, false) }
    function openReview(id, scoped) { showReview(id, scoped, null, "") }
    function showReview(id, scoped, replyForm, token) {
        const data = scoped ? kcm.analysis.reviewProfile(id) : kcm.analysis.review(id)
        if (!data.id) return
        form = null
        responding = !!replyForm
        if (responding) data.token = token
        info = data
        selected = Array.from(data.indices || [])
        targets = data.scoped ? Array.from(data.nodes || []) : []
        widths = data.widths || ({})
        rate.currentIndex = 1
        consent.checked = false
        authorize.checked = false
        volume.value = -40
        repeatBeeps.checked = false
        beepPlays.value = 3
        beepPause.value = 2
        form = replyForm || (data.manual ? data.form : null)
        body.contentItem.contentY = 0
        open()
    }
    function respond(id, token, replyForm) {
        showReview(id, false, replyForm, token)
    }
    modal: true
    anchors.centerIn: parent
    width: Math.min(parent.width - 16, 560)
    height: Math.min(parent.height - 16, fields.implicitHeight + implicitHeaderHeight + implicitFooterHeight +
                     topPadding + bottomPadding + 2 * spacing + Kirigami.Units.largeSpacing)
    title: info.name || ""
    component Note: C.Label {
        Layout.fillWidth: true
        Layout.minimumWidth: 0
        wrapMode: Text.Wrap
        textFormat: Text.PlainText
        visible: text.length > 0
    }
    contentItem: C.ScrollView {
        id: body
        contentWidth: availableWidth
        ColumnLayout {
            id: fields
            width: body.availableWidth
            Note { text: kcm.analysis.cards[kcm.analysis.index] || ""; font.bold: true }
            Note { text: dialog.responding ? "" : dialog.info.criterion || "" }
            Note { text: dialog.info.pins ? i18n("Conectores declarados pela placa") + "\n" + dialog.info.pins : "" }
            Note { text: dialog.responding ? "" : dialog.info.impact || "" }
            Note { text: dialog.responding ? "" : dialog.info.reason || ""; font.bold: true }
            BeepVolume {
                id: volume
                sliderName: "beepVolume"
                visible: dialog.listening
            }
            C.CheckBox {
                id: repeatBeeps
                objectName: "repeatBeeps"
                visible: dialog.listening
                text: i18n("Repetir a sequência com pausas")
            }
            GridLayout {
                visible: dialog.listening && repeatBeeps.checked
                Layout.fillWidth: true
                columns: body.availableWidth < 425 ? 2 : 4
                C.Label { id: playsLabel; text: i18n("Total de execuções") }
                C.SpinBox {
                    id: beepPlays
                    objectName: "beepPlays"
                    Accessible.name: playsLabel.text
                    from: 2
                    to: 10
                    value: 3
                }
                C.Label { text: i18n("Pausa (s)") }
                C.SpinBox {
                    id: beepPause
                    objectName: "beepPause"
                    Accessible.name: i18n("Pausa entre sequências em segundos")
                    from: 1
                    to: 5
                    value: 2
                }
            }
            Note {
                text: dialog.beepPlan.reason || (dialog.beepPlan.seconds ?
                    i18n("Duração aproximada de %1 s.", dialog.beepPlan.seconds) : "")
                font.bold: !!dialog.beepPlan.reason
                color: dialog.beepPlan.reason ? Kirigami.Theme.negativeTextColor : Kirigami.Theme.textColor
            }
            Note {
                text: dialog.plays > 1 ? i18n("Considere apenas uma sequência na resposta. A ordem dos bipes é a mesma em todas as repetições.") : ""
            }
            Note {
                text: dialog.writing || !dialog.info.pcm ? "" : dialog.overLimit ?
                    i18n("Teste indisponível · limite da sonda excedido.") :
                    i18n("Canais por PCM · %1 de saída e %2 de entrada", dialog.outputChannels, dialog.inputChannels)
            }
            Repeater {
                model: !dialog.writing && dialog.info.pcm ? dialog.info.pcms : []
                delegate: RowLayout {
                    id: pcm
                    required property var modelData
                    Layout.fillWidth: true
                    C.CheckBox {
                        id: usePcm
                        objectName: "testPcm" + pcm.modelData.index
                        Layout.fillWidth: true
                        text: pcm.modelData.name
                        enabled: !dialog.info.scoped
                        checked: dialog.selected.includes(pcm.modelData.index)
                        onToggled: dialog.selected = checked ? dialog.selected.concat([pcm.modelData.index]) :
                            dialog.selected.filter(x => x !== pcm.modelData.index)
                    }
                    C.SpinBox {
                        from: 1
                        to: Math.max(dialog.info.probeBudget || 1,dialog.widths[pcm.modelData.index] || 2)
                        editable: true
                        value: dialog.widths[pcm.modelData.index] || 2
                        enabled: usePcm.checked && !dialog.info.scoped
                        Accessible.name: i18n("Canais de %1", pcm.modelData.name)
                        onValueModified: {
                            const map = Object.assign({}, dialog.widths)
                            map[pcm.modelData.index] = value
                            dialog.widths = map
                        }
                    }
                }
            }
            RowLayout {
                visible: !dialog.writing && !!dialog.info.pcm && !dialog.negotiate
                C.ComboBox {
                    id: rate
                    model: [44100,48000,96000]
                    currentIndex: 1
                    displayText: currentText + " Hz"
                    Accessible.name: i18n("Taxa")
                    Layout.fillWidth: true
                }
            }
            Repeater {
                model: dialog.writing ? [] : dialog.info.nodes || []
                delegate: C.CheckBox {
                    required property string modelData
                    text: modelData.replace("=in", i18n(" · entrada")).replace("=out", i18n(" · saída"))
                    checked: dialog.targets.includes(modelData)
                    enabled: !dialog.info.scoped
                    onToggled: dialog.targets = checked ? dialog.targets.concat([modelData]) :
                        dialog.targets.filter(x => x !== modelData)
                }
            }
            C.CheckBox {
                id: consent
                visible: !dialog.writing && dialog.capturing
                text: i18n("Autorizo a captura neste lote")
            }
            C.CheckBox {
                id: authorize
                visible: !dialog.writing
                text: i18n("Autorizo este ensaio temporário")
            }
            Loader {
                id: answers
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                active: dialog.writing
                visible: active
                sourceComponent: AnswerChoices { form: dialog.form }
            }
        }
    }
    footer: C.DialogButtonBox {
        C.Button {
            id: submit
            objectName: "verificationSubmit"
            text: dialog.writing ? i18n("Registrar") : i18n("Iniciar")
            enabled: dialog.writing ? !!answers.item?.complete :
                !dialog.info.reason && !dialog.beepPlan.reason && !dialog.overLimit && !kcm.analysis.refreshing && authorize.checked &&
                (!consent.visible || consent.checked) && (!dialog.info.pcm || dialog.selected.length > 0) &&
                (!dialog.info.nodes?.length || dialog.targets.length > 0)
            onClicked: {
                if (dialog.writing) kcm.analysis.answer(dialog.info.id, dialog.info.token, answers.item.choices, false, answers.item.contacts)
                else kcm.analysis.start(dialog.info.id, dialog.info.token, dialog.selected, dialog.targets,
                                        dialog.widths, Number(rate.currentText), consent.checked,
                                        dialog.levelDb, dialog.plays, dialog.pauseSeconds)
                dialog.close()
            }
        }
        C.Button {
            text: i18n("Pular")
            onClicked: {
                kcm.analysis.answer(dialog.info.id, dialog.info.token, [], true)
                dialog.close()
            }
        }
        C.Button { text: i18n("Cancelar"); onClicked: dialog.close() }
    }
}
