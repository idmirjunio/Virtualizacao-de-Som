import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

ColumnLayout {
    id: page
    spacing: 0
    RowLayout {
        Layout.fillWidth: true
        Layout.bottomMargin: Kirigami.Units.smallSpacing
        Kirigami.SearchField {
            objectName: "deviceSearch"
            id: search
            Layout.fillWidth: true
            placeholderText: i18n("Buscar dispositivos")
        }
        QQC2.ToolButton {
            objectName: "refreshDevices"
            icon.name: "view-refresh"
            text: i18n("Atualizar")
            display: page.width < 610 ? QQC2.AbstractButton.IconOnly : QQC2.AbstractButton.TextBesideIcon
            QQC2.ToolTip.text: text
            QQC2.ToolTip.visible: hovered
            enabled: !kcm.applying
            onClicked: kcm.refresh()
        }
        QQC2.Button {
            objectName: "addDevice"
            display: page.width < 500 ? QQC2.AbstractButton.IconOnly : QQC2.AbstractButton.TextBesideIcon
            QQC2.ToolTip.text: text
            QQC2.ToolTip.visible: hovered
            icon.name: "list-add"
            text: i18n("Adicionar dispositivo")
            enabled: kcm.writable && !kcm.applying
            onClicked: editor.begin(null)
        }
    }

    ColumnLayout {
        Layout.fillWidth: true
        Layout.fillHeight: true
        spacing: 0
        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: kcm.notice.length > 0
            type: kcm.writable ? Kirigami.MessageType.Warning : Kirigami.MessageType.Error
            text: kcm.notice.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;")
        }
        RowLayout {
            visible: kcm.pending && kcm.writable
            Layout.alignment: Qt.AlignHCenter
            enabled: !kcm.applying && !kcm.needsSave && !kcm.analysis.testing
            QQC2.Button {
                text: i18n("Tentar novamente")
                onClicked: kcm.retry()
            }
            QQC2.Button {
                text: i18n("Restaurar versão anterior")
                onClicked: kcm.restore()
            }
        }
        QQC2.ScrollView {
            id: scroll
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentWidth: availableWidth
            ColumnLayout {
                width: scroll.availableWidth
                spacing: 0
                Repeater {
                    model: kcm.devices
                    delegate: ColumnLayout {
                        id: row
                        required property var modelData
                        visible: modelData.name.toLowerCase().includes(search.text.trim().toLowerCase())
                        Layout.fillWidth: true
                        spacing: 0
                        RowLayout {
                            Layout.margins: Kirigami.Units.smallSpacing
                            Kirigami.Icon {
                                source: row.modelData.mic ? "audio-input-microphone" : "audio-speakers"
                                implicitWidth: Kirigami.Units.iconSizes.medium
                                implicitHeight: implicitWidth
                            }
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 1
                                QQC2.Label {
                                    Layout.fillWidth: true
                                    font.bold: true
                                    text: row.modelData.name
                                    textFormat: Text.PlainText
                                    elide: Text.ElideRight
                                }
                                QQC2.Label {
                                    Layout.fillWidth: true
                                    wrapMode: Text.Wrap
                                    text: [row.modelData.mic ? i18n("Microfone") : i18n("Saída"),
                                           row.modelData.channels === 1 ? i18n("Mono") : i18n("Estéreo"),
                                           row.modelData.status].join(" · ")
                                }
                                QQC2.Label {
                                    Layout.fillWidth: true
                                    textFormat: Text.PlainText
                                    text: row.modelData.labels || i18n("Sem vínculo físico")
                                    opacity: 0.7
                                    elide: Text.ElideRight
                                }
                            }
                            QQC2.Switch {
                                checked: row.modelData.active
                                enabled: kcm.writable && !kcm.applying
                                Accessible.name: i18n("Ativar %1", row.modelData.name)
                                onClicked: kcm.enable(row.modelData.uuid, checked)
                            }
                            QQC2.ToolButton {
                                icon.name: "document-edit"
                                text: i18n("Editar")
                                display: page.width < 610 ? QQC2.AbstractButton.IconOnly : QQC2.AbstractButton.TextBesideIcon
                                QQC2.ToolTip.text: text
                                QQC2.ToolTip.visible: hovered
                                enabled: !kcm.applying
                                onClicked: editor.begin(row.modelData)
                            }
                            QQC2.ToolButton {
                                icon.name: "edit-delete"
                                text: i18n("Excluir")
                                display: page.width < 610 ? QQC2.AbstractButton.IconOnly : QQC2.AbstractButton.TextBesideIcon
                                QQC2.ToolTip.text: text
                                QQC2.ToolTip.visible: hovered
                                enabled: kcm.writable && !kcm.applying
                                onClicked: {
                                    removeDialog.uuid = row.modelData.uuid
                                    removeDialog.open()
                                }
                            }
                        }
                        Kirigami.Separator { Layout.fillWidth: true }
                    }
                }
            }
            Kirigami.PlaceholderMessage {
                anchors.centerIn: parent
                width: parent.width - Kirigami.Units.gridUnit * 2
                visible: kcm.devices.length === 0
                icon.name: "audio-card"
                text: i18n("Nenhum dispositivo virtual")
                explanation: i18n("Adicione uma saída ou um microfone. A seleção de placas físicas é opcional.")
            }
        }
    }
    QQC2.Label {
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        text: kcm.needsSave ? i18n("Mudanças no rascunho. Clique em Aplicar para salvar.") :
              i18n("Associar uma placa disponibiliza os canais. A ligação dos sinais é feita separadamente.")
    }
    QQC2.Dialog {
        id: removeDialog
        property string uuid
        anchors.centerIn: parent
        modal: true
        title: i18n("Excluir o dispositivo virtual?")
        standardButtons: QQC2.Dialog.Yes | QQC2.Dialog.Cancel
        onAccepted: kcm.removeDevice(uuid)
        QQC2.Label { text: i18n("A exclusão só terá efeito ao aplicar as mudanças.") }
    }
    QQC2.Dialog {
        id: editor
        property string uuid
        property var selected: []
        function begin(device) {
            uuid = device ? device.uuid : ""
            nameField.text = device ? device.name : ""
            kind.currentIndex = device && device.mic ? 1 : 0
            channels.currentIndex = device ? device.channels - 1 : 1
            selected = device ? Array.from(device.cards) : []
            invalid.text = ""
            open()
            nameField.forceActiveFocus()
        }
        objectName: "editor"
        anchors.centerIn: parent
        modal: true
        width: Math.min(page.width - 12, Kirigami.Units.gridUnit * 30)
        height: Math.min(page.height - 12, formBody.implicitHeight + implicitHeaderHeight + implicitFooterHeight + topPadding + bottomPadding + 2 * spacing + Kirigami.Units.largeSpacing)
        title: uuid ? i18n("Editar dispositivo") : i18n("Adicionar dispositivo")
        contentItem: QQC2.ScrollView {
            id: form
            contentWidth: availableWidth
            ColumnLayout {
                id: formBody
                width: form.availableWidth
                QQC2.Label { text: i18n("Nome") }
                QQC2.TextField {
                    id: nameField
                    objectName: "nameField"
                    Layout.fillWidth: true
                    placeholderText: i18n("Exemplo: Gravação")
                    Accessible.name: i18n("Nome do dispositivo")
                    maximumLength: 120
                }
                RowLayout {
                    QQC2.ComboBox {
                        id: kind
                        Layout.fillWidth: true
                        Accessible.name: i18n("Tipo")
                        enabled: !editor.uuid
                        model: [i18n("Saída virtual"), i18n("Microfone virtual")]
                    }
                    QQC2.ComboBox {
                        id: channels
                        Layout.fillWidth: true
                        Accessible.name: i18n("Canais virtuais")
                        model: [i18n("Mono"), i18n("Estéreo")]
                    }
                }
                QQC2.Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    text: kind.currentIndex === 0 ? i18n("Os aplicativos enviam áudio à saída. Use as portas de monitor para captá-lo.") :
                        i18n("O microfone fornece silêncio até receber um sinal pelas portas de entrada.")
                }
                Kirigami.Separator { Layout.fillWidth: true }
                Kirigami.Heading { level: 3; text: i18n("Dispositivos físicos") }
                QQC2.Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    text: i18n("Você pode deixar a lista vazia ou selecionar várias placas. Ao aplicar, o perfil das placas selecionadas será travado em Pro Áudio. A troca pode interromper o som.")
                }
                QQC2.Label {
                    visible: !kcm.cards.length
                    text: i18n("Nenhuma placa identificada.")
                }
                Repeater {
                    model: kcm.cards
                    delegate: ColumnLayout {
                        id: card
                        required property var modelData
                        Layout.fillWidth: true
                        QQC2.CheckBox {
                            Layout.fillWidth: true
                            text: card.modelData.name
                            checked: editor.selected.includes(card.modelData.key)
                            enabled: !card.modelData.conflict || checked
                            onClicked: {
                                const key = card.modelData.key
                                editor.selected = checked ? editor.selected.concat([key]) :
                                    editor.selected.filter(item => item !== key)
                            }
                        }
                        QQC2.Label {
                            Layout.fillWidth: true
                            Layout.leftMargin: Kirigami.Units.gridUnit
                            wrapMode: Text.Wrap
                            textFormat: Text.PlainText
                            text: card.modelData.key + "\n" + card.modelData.details
                        }
                    }
                }
                QQC2.Label {
                    id: invalid
                    Layout.fillWidth: true
                    visible: text.length > 0
                    wrapMode: Text.Wrap
                    color: Kirigami.Theme.negativeTextColor
                }
            }
        }
        footer: QQC2.DialogButtonBox {
            QQC2.Button {
                text: i18n("Concluir")
                objectName: "saveDraft"
                enabled: kcm.writable && nameField.text.trim().length > 0
                onClicked: {
                    invalid.text = kcm.edit(editor.uuid, nameField.text, kind.currentIndex === 1,
                                            channels.currentIndex + 1, editor.selected)
                    if (!invalid.text) editor.close()
                }
            }
            QQC2.Button { text: i18n("Cancelar"); onClicked: editor.close() }
        }
    }
}
