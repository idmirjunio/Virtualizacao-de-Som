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
    property bool responding: false
    property bool writing: responding || !!info.manual
    function begin(id) {
        const data = kcm.analysis.review(id)
        if (!data.id) return
        info = data
        selected = []
        targets = []
        widths = ({})
        consent.checked = false
        authorize.checked = false
        response.clear()
        responding = false
        body.contentItem.contentY = 0
        open()
    }
    function respond(id, token) {
        begin(id)
        responding = true
        info.token = token
        response.forceActiveFocus()
    }
    modal: true
    anchors.centerIn: parent
    width: Math.min(parent.width - 16, 560)
    height: Math.min(parent.height - 16, fields.implicitHeight + implicitHeaderHeight + implicitFooterHeight +
                     topPadding + bottomPadding + 2 * spacing + Kirigami.Units.largeSpacing)
    title: info.name || ""
    component Note: C.Label {
        Layout.fillWidth: true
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
            Note { text: dialog.info.criterion || "" }
            Note { text: dialog.info.pins || "" }
            Note { text: dialog.info.id === 20 ? kcm.analysis.sensors : "" }
            C.Button {
                visible: dialog.info.id === 20
                enabled: !kcm.analysis.reading
                text: i18n("Ler sensores")
                onClicked: kcm.analysis.refresh()
            }
            Note { text: dialog.responding ? "" : dialog.info.impact || "" }
            Note { text: dialog.responding ? "" : dialog.info.reason || ""; font.bold: true }
            Repeater {
                model: !dialog.writing && dialog.info.pcm ? dialog.info.pcms : []
                delegate: RowLayout {
                    id: pcm
                    required property var modelData
                    Layout.fillWidth: true
                    C.CheckBox {
                        id: usePcm
                        Layout.fillWidth: true
                        text: pcm.modelData.name
                        onToggled: dialog.selected = checked ? dialog.selected.concat([pcm.modelData.index]) :
                            dialog.selected.filter(x => x !== pcm.modelData.index)
                    }
                    C.ComboBox {
                        model: [1,2,3,4,5,6,7,8]
                        currentIndex: 1
                        visible: !dialog.negotiate
                        enabled: usePcm.checked
                        displayText: i18n("%1 canais", currentText)
                        Accessible.name: i18n("Canais de %1", pcm.modelData.name)
                        onActivated: dialog.widths[pcm.modelData.index] = Number(currentText)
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
                    text: modelData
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
            Note {
                text: !dialog.writing ? "" : dialog.info.id === 15 ? i18n("Quantos jacks físicos você conferiu?") :
                    [42,49,81,85].includes(dialog.info.id) ? i18n("Informe as frequências em Hz que você aplicou, separadas por vírgulas.") :
                    dialog.info.manual || dialog.info.capture ? i18n("Descreva a fonte, o equipamento e a observação.") :
                    [21,43,79,80,82].includes(dialog.info.id) ?
                        i18n("Informe a ordem ouvida, usando 1 para esquerda e 2 para direita. Separe por vírgulas. Você também pode indicar mistura, silêncio ou dúvida.") :
                        i18n("Informe a quantidade de bipes de cada canal, em ordem, separada por vírgulas. Anote também desvios e dúvidas.")
            }
            C.TextField {
                id: response
                Layout.fillWidth: true
                visible: dialog.writing
                Accessible.name: i18n("Observação")
                maximumLength: 1000
                onAccepted: if (submit.enabled) submit.click()
            }
        }
    }
    footer: C.DialogButtonBox {
        C.Button {
            id: submit
            text: dialog.writing ? i18n("Registrar") : i18n("Iniciar")
            enabled: dialog.writing ? response.text.trim().length > 0 :
                !dialog.info.reason && !kcm.analysis.reading && authorize.checked &&
                (!consent.visible || consent.checked) && (!dialog.info.pcm || dialog.selected.length > 0) &&
                (!dialog.info.nodes?.length || dialog.targets.length > 0)
            onClicked: {
                if (dialog.writing) kcm.analysis.answer(dialog.info.id, dialog.info.token, response.text, false)
                else kcm.analysis.start(dialog.info.id, dialog.info.token, dialog.selected, dialog.targets,
                                        dialog.widths, Number(rate.currentText), consent.checked)
                dialog.close()
            }
        }
        C.Button {
            text: i18n("Pular")
            onClicked: {
                kcm.analysis.answer(dialog.info.id, dialog.info.token, "", true)
                dialog.close()
            }
        }
        C.Button { text: i18n("Cancelar"); onClicked: dialog.close() }
    }
}
