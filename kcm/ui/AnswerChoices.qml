import QtQuick
import QtQuick.Controls as C
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

ColumnLayout {
    id: answers
    required property var form
    property var choices: Array(form.rows.length).fill(0)
    property var pins: Array(form.rows.length).fill(-1)
    readonly property var contacts: mapContacts.checked ? pins : []
    readonly property bool complete: choices.length > 0 && !choices.includes(0) && !contacts.includes(-1)

    function select(row, value) {
        const next = choices.slice()
        next[row] = value
        choices = next
    }

    component Caption: C.Label {
        Layout.fillWidth: true
        Layout.minimumWidth: 0
        wrapMode: Text.Wrap
        textFormat: Text.PlainText
    }
    component Selector: C.ComboBox {
        Layout.fillWidth: true
        Layout.minimumWidth: 0
        editable: false
        displayText: currentIndex < 0 ? i18n("Selecione…") : currentText
    }

    Caption {
        visible: !!text
        text: answers.form.prompt
    }
    Repeater {
        model: answers.form.rows
        delegate: ColumnLayout {
            id: question
            required property int index
            required property string modelData
            Layout.fillWidth: true
            Caption { text: question.modelData; font.bold: true }
            C.ButtonGroup { id: group }
            Flow {
                Layout.fillWidth: true
                visible: answers.form.radio
                spacing: Kirigami.Units.smallSpacing
                Repeater {
                    model: answers.form.radio ? answers.form.options : []
                    delegate: C.RadioButton {
                        required property int index
                        required property string modelData
                        objectName: "answerOption" + question.index + "_" + index
                        text: modelData
                        Accessible.name: question.modelData + " · " + text
                        C.ButtonGroup.group: group
                        checked: answers.choices[question.index] === answers.form.values[index]
                        onClicked: answers.select(question.index, answers.form.values[index])
                    }
                }
            }
            Selector {
                objectName: "answerChoice" + question.index
                visible: !answers.form.radio
                Accessible.name: question.modelData
                model: answers.form.radio ? [] : answers.form.options
                currentIndex: answers.form.values.indexOf(answers.choices[question.index])
                onActivated: index => answers.select(question.index, answers.form.values[index])
            }
        }
    }
    C.CheckBox {
        id: mapContacts
        objectName: "mapContacts"
        visible: answers.form.contacts.length > 0
        text: i18n("Identificar contatos físicos (opcional)")
    }
    Caption {
        visible: mapContacts.checked
        text: i18n("Selecione o contato de cada canal na ordem da placa.")
    }
    Repeater {
        model: mapContacts.checked ? answers.pins.length : 0
        delegate: RowLayout {
            id: pin
            required property int index
            Layout.fillWidth: true
            C.Label { id: channel; text: i18n("Canal %1", pin.index + 1) }
            Selector {
                objectName: "contactChoice" + pin.index
                Accessible.name: i18n("Contato do canal %1", pin.index + 1)
                model: answers.form.contacts
                currentIndex: answers.pins[pin.index]
                onActivated: index => {
                    const next = answers.pins.slice()
                    next[pin.index] = index
                    answers.pins = next
                }
            }
        }
    }
}
