import QtQuick
import QtQuick.Controls as C
import QtQuick.Dialogs as Dialogs
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

ColumnLayout {
    id: view
    signal verify(int id)
    signal profileTest(int id)
    signal returnToMap()
    property string scopeKey: ""
    readonly property var plan: backend.retask
    readonly property bool scoped: scopeKey.length > 0 && plan.key === scopeKey
    onScopedChanged: if (!scoped) scopeKey = ""
    Layout.minimumWidth: 0
    Layout.minimumHeight: 0
    Layout.leftMargin: Kirigami.Units.smallSpacing
    Layout.rightMargin: Kirigami.Units.smallSpacing
    function countText(value) { return Number(value) > 0 ? value : "—" }
    readonly property var backend: kcm.analysis
    readonly property bool compact: width < 590
    readonly property bool ready: backend.index >= 0 && !backend.testing
    readonly property var results: backend.checks
    readonly property var matching: results.filter(function(row) {
        const term = search.text.trim().toLowerCase()
        return (!mode.currentIndex || row.mode === mode.currentText)
            && (!group.currentIndex || row.group === group.currentIndex)
            && (!state.currentIndex || row.status === state.currentText)
            && (!term || [row.title, row.answer, row.criterion].join(" ").toLowerCase().includes(term))
    })
    function choose(guided) {
        const list = results.filter(r => r.mode === backend.modes[guided ? 2 : 1])
        choice.ids = list.map(r => r.id)
        choices.model = list.map(r => r.title)
        choices.currentIndex = 0
        choice.open()
    }
    function exportTo(json) {
        file.json = json
        file.nameFilters = json ? ["JSON (*.json)"] : [i18n("Texto (*.txt)")]
        file.open()
    }
    component Paragraph: C.Label {
        Layout.fillWidth: true
        textFormat: Text.PlainText
        wrapMode: Text.Wrap
    }
    component ActionButton: C.ToolButton {
        display: C.AbstractButton.TextBesideIcon
        C.ToolTip.text: text
        C.ToolTip.visible: hovered
        Accessible.name: text
    }
    RowLayout {
        Layout.fillWidth: true
        C.ComboBox {
            id: cards
            objectName: "physicalCards"
            Layout.fillWidth: true
            Layout.minimumWidth: 60
            Accessible.name: i18n("Placa física")
            model: view.backend.cards
            currentIndex: view.backend.index
            enabled: !view.backend.testing && count > 0
            displayText: currentIndex < 0 ? i18n("Placa física") : currentText
            onActivated: index => view.backend.select(index)
        }
        ActionButton {
            text: view.compact ? i18n("Atualizar") : i18n("Atualizar análise")
            icon.name: "view-refresh"
            enabled: !view.backend.reading && !view.backend.testing
            onClicked: view.backend.refresh()
        }
        ActionButton {
            text: view.compact ? i18n("Exportar") : i18n("Exportar relatório")
            icon.name: "document-export"
            enabled: view.ready
            onClicked: menu.popup()
            C.Menu {
                id: menu
                C.MenuItem { text: i18n("Resumo em texto"); onTriggered: view.exportTo(false) }
                C.MenuItem { text: i18n("Relatório JSON"); onTriggered: view.exportTo(true) }
                C.MenuSeparator {}
                C.MenuItem { text: i18n("Apagar histórico…"); onTriggered: erase.open() }
            }
        }
    }
    C.ProgressBar {
        Layout.fillWidth: true
        Layout.preferredHeight: 3
        indeterminate: view.backend.reading
        opacity: indeterminate ? 1 : 0
    }
    Kirigami.PlaceholderMessage {
        visible: !view.results.length
        Layout.fillWidth: true
        Layout.fillHeight: true
        icon.name: "audio-card"
        text: view.backend.reading ? i18n("Lendo a placa…") : view.backend.cards.length ? i18n("Selecione uma placa física") : i18n("Nenhuma placa física")
        explanation: i18n("Conecte uma placa ALSA e atualize a análise.")
    }
    RowLayout {
        visible: view.scoped
        C.Button {
            objectName: "returnToRetask"
            icon.name: "go-previous"
            text: i18n("Voltar ao Retask")
            onClicked: view.returnToMap()
        }
        Paragraph {
            text: i18n("%1 pendências do perfil", view.plan.pending?.length || 0)
            font.bold: true
        }
    }
    Paragraph {
        visible: view.scoped
        text: view.backend.message || i18n("As leituras são automáticas. Revise cada ensaio antes de iniciar.")
    }
    ListView {
        objectName: "profileRequirements"
        visible: view.scoped
        Layout.fillWidth: true
        Layout.fillHeight: true
        clip: true
        reuseItems: true
        C.ScrollBar.vertical: C.ScrollBar {}
        model: view.scoped ? view.plan.pending || [] : []
        delegate: ColumnLayout {
            required property int modelData
            readonly property var entry: view.results[modelData - 1] || ({})
            readonly property bool passive: entry.mode === view.backend.modes[0]
            width: ListView.view.width - Kirigami.Units.largeSpacing
            RowLayout {
                Paragraph { font.bold: true; text: entry.title || "" }
                C.Button {
                    visible: !passive
                    enabled: view.ready && !view.backend.reading
                    text: i18n("Revisar…")
                    onClicked: view.profileTest(modelData)
                }
            }
            Paragraph {
                text: passive ? (entry.answer || "").slice(0,220) :
                    (view.plan.requirements?.[modelData] || i18n("Pendente")) +
                    " · " + (entry.criterion || "")
            }
            Kirigami.Separator { Layout.fillWidth: true }
        }
    }
    C.ScrollView {
        id: scroll
        objectName: "analysisScroll"
        visible: view.results.length > 0 && !view.scoped
        Layout.fillWidth: true
        Layout.fillHeight: true
        contentWidth: availableWidth
        ColumnLayout {
            width: scroll.availableWidth
            spacing: Kirigami.Units.smallSpacing
            Paragraph { text: view.backend.status }
            C.Button {
                text: i18n("Rever recuperação")
                icon.name: "dialog-warning"
                visible: view.backend.pending
                onClicked: view.verify(99)
            }
            Paragraph {
                visible: text.length > 0
                font.bold: true
                text: view.backend.message
            }
            C.Frame {
                Layout.fillWidth: true
                GridLayout {
                    anchors.fill: parent
                    columns: scroll.availableWidth < 360 ? 1 : 4
                    rowSpacing: 3
                    Repeater {
                        model: parent.columns === 1 ? [] : [i18n("Recurso"), i18n("Declarado"), i18n("Agora"), i18n("Confirmado")]
                        delegate: Paragraph {
                            required property string modelData
                            font.bold: true
                            text: modelData
                        }
                    }
                    Repeater {
                        model: parent.columns === 1 ? view.backend.metrics.length : view.backend.metrics.length * 4
                        delegate: Paragraph {
                            required property int index
                            readonly property bool stacked: scroll.availableWidth < 360
                            readonly property var metric: view.backend.metrics[stacked ? index : Math.floor(index / 4)]
                            font.bold: !stacked && index % 4 === 0
                            text: !metric ? "" : stacked ? metric.name + "  ·  " + metric.values :
                                [metric.name, view.countText(metric.declared), view.countText(metric.current), view.countText(metric.confirmed)][index % 4]
                        }
                    }
                }
            }
            Paragraph {
                text: i18n("— indica um dado desconhecido. A última coluna exige confirmação conjunta.")
                opacity: 0.8
            }
            Paragraph {
                opacity: 0.8
                text: view.results.length ? view.results[13].answer.split("\n")[0] : ""
            }
            GridLayout {
                columns: view.compact ? 1 : 2
                C.Button {
                    objectName: "runTests"
                    text: i18n("Executar testes…")
                    icon.name: "media-playback-start"
                    enabled: view.ready
                    onClicked: view.choose(false)
                }
                C.Button {
                    text: i18n("Iniciar verificação guiada…")
                    icon.name: "tools-wizard"
                    enabled: view.ready
                    onClicked: view.choose(true)
                }
            }
            Kirigami.Separator { Layout.fillWidth: true }
            RowLayout {
                Kirigami.SearchField {
                    id: search
                    objectName: "analysisSearch"
                    Layout.fillWidth: true
                    placeholderText: i18n("Buscar análise, pino, PCM ou canal")
                }
                C.Label { text: view.matching.length + " / 108" }
            }
            GridLayout {
                columns: view.compact ? 1 : 3
                Layout.fillWidth: true
                C.ComboBox {
                    id: mode
                    Layout.fillWidth: true
                    Accessible.name: i18n("Modo")
                    model: [i18n("Todos os modos")].concat(Array.from(view.backend.modes))
                }
                C.ComboBox {
                    id: group
                    Layout.fillWidth: true
                    Accessible.name: i18n("Grupo")
                    model: [i18n("Todos os grupos")].concat(Array.from(view.backend.groups))
                }
                C.ComboBox {
                    id: state
                    Layout.fillWidth: true
                    Accessible.name: i18n("Situação")
                    model: [i18n("Todas as situações")].concat(Array.from(view.backend.states))
                }
            }
            Paragraph { visible: !view.matching.length; text: i18n("Nenhum resultado para estes filtros.") }
            Repeater {
                model: view.backend.groups
                delegate: ColumnLayout {
                    id: section
                    required property int index
                    required property string modelData
                    readonly property var filtered: view.matching.filter(r => r.group === index + 1).map(r => r.id)
                    property var ids: []
                    onFilteredChanged: {
                        if (filtered.join() !== ids.join()) ids = filtered
                    }
                    Component.onCompleted: ids = filtered
                    Layout.fillWidth: true
                    visible: ids.length > 0
                    spacing: 0
                    C.ItemDelegate {
                        Layout.fillWidth: true
                        checkable: true
                        objectName: "section" + section.index
                        text: section.modelData + "  (" + section.ids.length + ")"
                        icon.name: checked ? "arrow-down" : "arrow-right"
                        highlighted: checked
                        font.bold: true
                        id: expand
                    }
                    Repeater {
                        model: expand.checked || search.text.trim().length > 0 ? section.ids : []
                        delegate: ColumnLayout {
                            id: line
                            required property int modelData
                            readonly property var row: view.results[modelData - 1] || ({})
                            Layout.fillWidth: true
                            Layout.leftMargin: Kirigami.Units.largeSpacing
                            C.ItemDelegate {
                                id: detail
                                Layout.fillWidth: true
                                checkable: true
                                contentItem: C.Label {
                                    textFormat: Text.PlainText
                                    wrapMode: Text.Wrap
                                    text: (line.row.title || "") + "  ·  " + (line.row.status || "") + "\n" +
                                          (line.row.answer || "").split("\n")[0].slice(0, 115)
                                }
                                Accessible.name: contentItem.text
                            }
                            Paragraph {
                                visible: detail.checked
                                text: [line.row.mode, line.row.evidence, line.row.source, line.row.date].join(" · ")
                            }
                            Paragraph { visible: detail.checked; text: line.row.answer || "" }
                            Paragraph { visible: detail.checked; text: line.row.criterion || ""; opacity: 0.8 }
                            C.Button {
                                visible: detail.checked && line.row.mode !== view.backend.modes[0]
                                enabled: view.ready
                                text: i18n("Revisar etapa…")
                                onClicked: view.verify(line.modelData)
                            }
                            Kirigami.Separator { Layout.fillWidth: true }
                        }
                    }
                }
            }
        }
    }
    C.Dialog {
        id: choice
        property var ids: []
        modal: true
        anchors.centerIn: parent
        width: Math.min(view.width - 12, 490)
        title: i18n("Escolha o objetivo")
        standardButtons: C.Dialog.Ok | C.Dialog.Cancel
        C.ComboBox { id: choices; width: parent.width; Accessible.name: choice.title }
        onAccepted: view.verify(ids[choices.currentIndex])
    }
    C.Dialog {
        id: erase
        modal: true
        anchors.centerIn: parent
        title: i18n("Apagar o histórico desta placa?")
        standardButtons: C.Dialog.Yes | C.Dialog.Cancel
        onAccepted: view.backend.clear()
    }
    Dialogs.FileDialog {
        id: file
        property bool json: true
        fileMode: Dialogs.FileDialog.SaveFile
        defaultSuffix: json ? "json" : "txt"
        onAccepted: view.backend.exportFile(selectedFile, json)
    }
}
