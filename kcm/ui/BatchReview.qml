import QtQuick
import QtQuick.Controls as C
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

C.Dialog {
    id: review
    objectName: "batchReview"
    readonly property var backend: kcm.analysis
    property string scopeKey
    property string card
    property var info: ({})
    property bool waiting: false
    property bool invalidated: false

    function begin(key) {
        scopeKey = key
        card = backend.cards[backend.index] || ""
        waiting = true
        invalidated = false
        info = {}
        capture.checked = repeatAll.checked = details.checked = false
        body.contentItem.contentY = 0
        open()
        backend.refresh()
        checkPreview()
    }
    function preview() {
        return backend.previewBatch(capture.checked, repeatAll.checked, scopeKey)
    }
    function checkPreview() {
        if (!visible || invalidated || backend.reading) return
        const current = preview()
        // Never substitute a different board, route or set of tests under an open review.
        invalidated = card !== backend.cards[backend.index] ||
            (scopeKey.length > 0 && backend.retask.key !== scopeKey) ||
            (!waiting && current.token !== info.token)
        if (waiting && !invalidated) info = current
        waiting = false
    }
    Connections {
        target: review.backend
        function onChanged() { review.checkPreview() }
        function onRetaskChanged() { review.checkPreview() }
    }
    onClosed: {
        info = {}
        capture.checked = repeatAll.checked = false
    }
    modal: true
    anchors.centerIn: parent
    width: Math.min(parent.width - 16, 510)
    height: Math.min(parent.height - 16, fields.implicitHeight + implicitHeaderHeight + implicitFooterHeight +
        topPadding + bottomPadding + 2 * spacing + Kirigami.Units.largeSpacing)
    title: scopeKey.length ? i18n("Testar o perfil do Retask") : i18n("Testar a placa de som")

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
            spacing: Kirigami.Units.mediumSpacing
            Note { text: review.card; font.bold: true }
            Note {
                text: review.waiting ? i18n("Atualizando a análise…") :
                    review.invalidated ? i18n("A placa ou a seleção mudou. Feche e revise os testes novamente.") :
                    review.info.reason || ""
                font.bold: review.invalidated || !!review.info.reason
            }
            ColumnLayout {
                Layout.fillWidth: true
                visible: !review.waiting && !review.invalidated
                spacing: Kirigami.Units.mediumSpacing
                Note {
                    visible: !review.info.reason
                    text: i18n("Os testes usam fluxos de áudio silenciosos. A configuração da placa será mantida.")
                }
                Note {
                    visible: !!review.info.mapping && !review.info.reason
                    text: review.info.resolving ?
                        i18n("O item 054 vai testar os PCMs candidatos um por vez. Só as etapas compatíveis com a ligação identificada serão iniciadas.") :
                        i18n("O item 054 vai identificar os conversores testando um PCM por vez.")
                }
                C.CheckBox {
                    id: capture
                    objectName: "batchCapture"
                    text: i18n("Incluir testes de captura")
                    enabled: !!review.info.captureAvailable && !review.backend.refreshing
                    onToggled: review.info = review.preview()
                }
                Note {
                    visible: capture.checked
                    text: i18n("Ao iniciar, você autoriza a leitura das entradas de áudio neste lote. Nenhum áudio será salvo.")
                }
                C.CheckBox {
                    id: repeatAll
                    objectName: "batchRepeat"
                    text: i18n("Refazer todos os testes")
                    enabled: !!review.info.token && !review.info.reason && !review.backend.refreshing
                    onToggled: review.info = review.preview()
                }
                Kirigami.Separator { Layout.fillWidth: true; visible: !review.info.reason }
                GridLayout {
                    Layout.fillWidth: true
                    visible: !review.info.reason
                    columns: 2
                    Note { text: i18n("Testes compatíveis") }
                    C.Label { text: review.info.available || 0 }
                    Note { text: i18n("Resultados reaproveitados") }
                    C.Label { text: review.info.reused || 0 }
                    Note { text: i18n("Testes a executar"); font.bold: true }
                    C.Label { text: review.info.active || 0; font.bold: true }
                    Note { visible: !!review.info.seconds; text: i18n("Duração estimada") }
                    C.Label { visible: !!review.info.seconds; text: i18n("%1 s", review.info.seconds || 0) }
                }
                Note {
                    text: !review.info.reason && !review.info.active ?
                        (review.info.limitation || (review.info.reused ? i18n("Todos os resultados desta seleção estão em dia.") :
                         review.info.captureAvailable && !capture.checked ? i18n("Esta seleção requer a autorização de captura.") :
                         i18n("Nenhum teste automático disponível para esta seleção."))) : ""
                }
                C.ToolButton {
                    id: details
                    checkable: true
                    icon.name: checked ? "arrow-down" : "arrow-right"
                    text: i18n("Etapas e dispositivos")
                    visible: !!(review.info.steps?.length || review.info.targets?.length || review.info.excluded?.length)
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    visible: details.checked
                    Note { text: (review.info.steps || []).join("\n") }
                    Note { text: (review.info.targets || []).join("\n"); opacity: 0.8 }
                    Note { text: review.info.excluded?.length ? i18n("Fora deste lote") : ""; font.bold: true }
                    Note { text: (review.info.excluded || []).join("\n") }
                }
            }
        }
    }
    footer: C.DialogButtonBox {
        C.Button {
            objectName: "batchStart"
            text: i18n("Iniciar")
            highlighted: true
            enabled: !review.waiting && !review.invalidated && !!review.info.token &&
                !review.backend.refreshing && !review.backend.testing && !review.info.reason && review.info.active > 0
            onClicked: {
                review.backend.startBatch(review.info.token, capture.checked, repeatAll.checked, review.scopeKey)
                review.close()
            }
        }
        C.Button {
            objectName: "batchCancel"
            text: i18n("Cancelar")
            onClicked: review.close()
        }
    }
}
