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
    property string section: "summary"
    readonly property var plan: backend.retask
    readonly property bool scoped: scopeKey.length > 0 && plan.key === scopeKey
    onPlanChanged: {
        // Resolving the PCMs changes the scope key of the same selected wiring.
        if (scopeKey && scopeKey !== plan.key) scopeKey = backend.testing && plan.key ? plan.key : ""
    }
    readonly property bool general: view.results.length > 0 && !scoped
    Layout.minimumWidth: 0
    Layout.minimumHeight: 0
    Layout.leftMargin: Kirigami.Units.smallSpacing
    Layout.rightMargin: Kirigami.Units.smallSpacing
    function countText(value) { return Number(value) > 0 ? value : "—" }
    readonly property var backend: kcm.analysis
    readonly property bool compact: width < 590
    readonly property bool ready: backend.index >= 0 && !backend.testing
    readonly property var results: backend.checks
    // Retired checks leave gaps in the IDs used by history and Retask.
    readonly property var byId: {
        const rows = {}
        for (const row of results) rows[row.id] = row
        return rows
    }
    // The catalogue exposes numeric State values along with the localized labels.
    readonly property int completed: 2
    readonly property var manual: results.filter(r => r.manualAvailable)
    readonly property int manualCount: manual.filter(r => r.state !== completed).length
    readonly property var batch: backend.batch
    readonly property var lastBatch: backend.batchResult
    readonly property string searchTerm: search.text.trim().toLowerCase()
    // A three-digit catalog number can also occur inside a hexadecimal pin address.
    readonly property bool searchById: /^\d{3}$/.test(searchTerm) && Number(searchTerm) > 0
            && Number(searchTerm) <= (results[results.length - 1]?.id || 0)
    readonly property var matching: results.filter(function(row) {
        return (!mode.currentIndex || row.mode === mode.currentText)
            && (!group.currentIndex || row.group === group.currentIndex)
            && (!state.currentIndex || row.status === state.currentText)
            && (!searchTerm || (searchById ? row.id === Number(searchTerm) :
                [row.title, row.answer, row.criterion].join(" ").toLowerCase().includes(searchTerm)))
    })
    function navigate(destination) {
        section = destination
        if (section === "manual") manualSearch.forceActiveFocus()
        else if (section === "details") search.forceActiveFocus()
        else runTests.forceActiveFocus()
    }
    function exportTo(json) {
        file.json = json
        file.nameFilters = json ? ["JSON (*.json)"] : [i18n("Texto (*.txt)")]
        file.open()
    }
    component Paragraph: C.Label {
        Layout.fillWidth: true
        Layout.minimumWidth: 0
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
            objectName: "updateAnalysis"
            icon.name: "view-refresh"
            enabled: !view.backend.refreshing && !view.backend.testing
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
        indeterminate: view.backend.refreshing
        opacity: indeterminate ? 1 : 0
    }
    Kirigami.PlaceholderMessage {
        visible: !view.results.length
        Layout.fillWidth: true
        Layout.fillHeight: true
        icon.name: "audio-card"
        text: view.backend.refreshing ? i18n("Lendo a placa…") : view.backend.cards.length ? i18n("Selecione uma placa física") : i18n("Nenhuma placa física")
        explanation: i18n("Conecte uma placa ALSA e atualize a análise.")
    }
    C.Button {
        text: i18n("Rever recuperação")
        icon.name: "dialog-warning"
        visible: view.backend.pending
        enabled: view.ready
        onClicked: view.verify(99)
    }
    Paragraph {
        visible: !!text && !view.backend.testing
        font.bold: true
        text: view.backend.message
        maximumLineCount: 3
        elide: Text.ElideRight
        C.ToolTip.text: text
        C.ToolTip.visible: truncated && noticeHover.hovered
        HoverHandler { id: noticeHover }
    }
    RowLayout {
        visible: view.scoped
        C.Button {
            objectName: "returnToRetask"
            icon.name: "go-previous"
            text: i18n("Voltar ao Retask")
            onClicked: view.returnToMap()
        }
        Item { Layout.fillWidth: true }
        C.Button {
            objectName: "runProfileTests"
            text: i18n("Testar tudo")
            icon.name: "media-playback-start"
            highlighted: true
            enabled: view.ready
            onClicked: review.begin(view.scopeKey)
        }
    }
    Paragraph {
        visible: view.scoped
        text: i18n("%1 pendências do perfil", view.plan.pending?.length || 0)
        font.bold: true
    }
    Paragraph {
        visible: view.scoped && !view.backend.testing
        text: view.lastBatch.scopeKey === view.scopeKey && view.lastBatch.summary ||
            i18n("O lote cobre apenas as pendências automáticas desta ligação.")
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
            readonly property var entry: view.byId[modelData] || ({})
            readonly property bool passive: entry.mode === view.backend.modes[0]
            width: ListView.view.width - Kirigami.Units.largeSpacing
            RowLayout {
                Paragraph { font.bold: true; text: entry.title || "" }
                C.Button {
                    visible: !passive
                    enabled: view.ready && !view.backend.refreshing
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
        id: summary
        objectName: "analysisSummary"
        visible: view.general && view.section === "summary"
        Layout.fillWidth: true
        Layout.fillHeight: true
        leftPadding: Kirigami.Units.largeSpacing
        rightPadding: Kirigami.Units.largeSpacing
        bottomPadding: Kirigami.Units.largeSpacing
        contentWidth: availableWidth
        ColumnLayout {
            width: summary.availableWidth
            spacing: Kirigami.Units.largeSpacing
            Kirigami.Heading {
                level: 2
                font.bold: true
                text: i18n("Resumo da placa")
            }
            C.Frame {
                Layout.fillWidth: true
                verticalPadding: Kirigami.Units.largeSpacing
                GridLayout {
                    anchors.fill: parent
                    columns: summary.availableWidth < 330 ? 1 : 3
                    columnSpacing: Kirigami.Units.mediumSpacing
                    Repeater {
                        model: [i18n("Canais de saída"), i18n("Canais de entrada"), i18n("Pares estéreo")]
                        delegate: ColumnLayout {
                            id: metric
                            required property int index
                            required property string modelData
                            readonly property var dataRow: view.backend.metrics[[3, 4, 6][index]] || ({})
                            readonly property bool stereo: index === 2
                            readonly property bool now: Number(dataRow.current) > 0
                            readonly property string value: view.countText(stereo ? dataRow.confirmed :
                                now ? dataRow.current : dataRow.declared)
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            Layout.preferredWidth: 1
                            spacing: Kirigami.Units.smallSpacing
                            Paragraph {
                                text: metric.modelData
                                horizontalAlignment: Text.AlignHCenter
                                font.bold: true
                            }
                            Kirigami.Heading {
                                Layout.alignment: Qt.AlignHCenter
                                level: 1
                                font.bold: true
                                text: metric.value
                            }
                            Paragraph {
                                horizontalAlignment: Text.AlignHCenter
                                opacity: 0.8
                                text: metric.value === "—" ? i18n("A confirmar") :
                                    metric.stereo ? i18n("Confirmados") : metric.now ?
                                    i18n("Disponíveis") : i18n("Declarados")
                            }
                        }
                    }
                }
            }
            C.Button {
                id: runTests
                objectName: "runTests"
                Layout.alignment: Qt.AlignHCenter
                Layout.minimumWidth: 10 * Kirigami.Units.gridUnit
                Layout.minimumHeight: 2 * Kirigami.Units.gridUnit
                Layout.topMargin: Kirigami.Units.mediumSpacing
                text: i18n("Testar tudo")
                font.bold: true
                icon.name: "media-playback-start"
                highlighted: true
                enabled: view.ready
                onClicked: review.begin("")
            }
            Paragraph {
                horizontalAlignment: Text.AlignHCenter
                visible: !view.backend.testing
                text: view.batch.reason || view.batch.limitation || (view.batch.active ?
                    i18n("Revise os testes pendentes e autorize todos de uma vez.") :
                    i18n("Os testes desta seleção estão em dia. Você pode refazê-los se quiser."))
            }
            Kirigami.Separator { Layout.fillWidth: true }
            Kirigami.Heading {
                level: 2
                font.bold: true
                text: i18n("Resultados")
            }
            Paragraph {
                visible: !!text && !view.backend.testing
                font.bold: true
                text: !view.lastBatch.scopeKey && view.lastBatch.summary || ""
            }
            GridLayout {
                Layout.fillWidth: true
                columns: 2
                rowSpacing: Kirigami.Units.mediumSpacing
                Paragraph { text: i18n("Análises concluídas") }
                C.Label { text: view.results.filter(r => r.state === view.completed).length; font.bold: true }
                Paragraph { text: i18n("Testes automáticos pendentes") }
                C.Label { text: view.batch.reason ? "—" : (view.batch.active || 0); font.bold: true }
                Paragraph { text: i18n("Verificações manuais pendentes") }
                C.Label { text: view.manualCount; font.bold: true }
            }
            GridLayout {
                Layout.fillWidth: true
                Layout.topMargin: Kirigami.Units.mediumSpacing
                columns: summary.availableWidth < 345 ? 1 : 2
                C.Button {
                    objectName: "manualTests"
                    Layout.fillWidth: true
                    text: i18n("Verificações manuais")
                    icon.name: "tools-wizard"
                    onClicked: view.navigate("manual")
                }
                C.Button {
                    objectName: "analysisDetails"
                    Layout.fillWidth: true
                    text: i18n("Ver detalhes")
                    icon.name: "view-list-details"
                    onClicked: view.navigate("details")
                }
            }
        }
    }
    RowLayout {
        visible: view.general && view.section !== "summary"
        C.Button {
            objectName: "analysisBack"
            text: i18n("Voltar ao resumo")
            icon.name: "go-previous"
            onClicked: view.navigate("summary")
        }
        Item { Layout.fillWidth: true }
        C.ToolButton {
            text: view.section === "manual" ? i18n("Ver detalhes") : i18n("Verificações manuais")
            onClicked: view.navigate(view.section === "manual" ? "details" : "manual")
        }
    }
    ColumnLayout {
        visible: view.general && view.section === "manual"
        Layout.fillWidth: true
        Layout.fillHeight: true
        Kirigami.Heading {
            level: 3
            text: i18n("Verificações manuais")
        }
        Paragraph { text: i18n("Escolha uma etapa para conferir os cabos, ouvir sinais ou revisar alterações temporárias.") }
        Kirigami.SearchField {
            id: manualSearch
            objectName: "manualSearch"
            Layout.fillWidth: true
            placeholderText: i18n("Buscar verificação por nome ou número")
        }
        ListView {
            id: manualList
            objectName: "manualList"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            reuseItems: true
            C.ScrollBar.vertical: C.ScrollBar {}
            readonly property string term: manualSearch.text.trim().toLowerCase()
            readonly property var matches: view.manual.filter(r => !term ||
                [r.title, r.criterion].join(" ").toLowerCase().includes(term))
            readonly property var orderedIds: matches.filter(r => r.state !== view.completed)
                .concat(matches.filter(r => r.state === view.completed)).map(r => r.id)
            onOrderedIdsChanged: if (orderedIds.join() !== (model || []).join()) model = orderedIds
            model: []
            delegate: ColumnLayout {
                id: task
                required property int modelData
                readonly property var entry: view.byId[modelData] || ({})
                width: ListView.view.width - Kirigami.Units.largeSpacing
                RowLayout {
                    Layout.fillWidth: true
                    Paragraph {
                        font.bold: true
                        text: task.entry.title || ""
                    }
                    C.Button {
                        objectName: "manualStep" + task.modelData
                        enabled: view.ready && !view.backend.refreshing
                        text: i18n("Revisar…")
                        Accessible.name: i18n("Revisar %1", task.entry.title || "")
                        onClicked: view.verify(task.modelData)
                    }
                }
                Paragraph {
                    opacity: 0.8
                    text: [task.entry.status, task.entry.criterion].join(" · ")
                }
                Kirigami.Separator { Layout.fillWidth: true }
            }
            Kirigami.PlaceholderMessage {
                visible: manualList.count === 0
                anchors.centerIn: parent
                width: parent.width
                text: i18n("Nenhuma verificação encontrada")
            }
        }
    }
    C.ScrollView {
        id: scroll
        objectName: "analysisScroll"
        visible: view.general && view.section === "details"
        Layout.fillWidth: true
        Layout.fillHeight: true
        contentWidth: availableWidth
        ColumnLayout {
            width: scroll.availableWidth
            spacing: Kirigami.Units.smallSpacing
            RowLayout {
                Kirigami.SearchField {
                    id: search
                    objectName: "analysisSearch"
                    Layout.fillWidth: true
                    placeholderText: i18n("Buscar análise, pino, PCM ou canal")
                }
                C.Label {
                    objectName: "analysisMatchCount"
                    text: view.matching.length + " / " + view.results.length
                }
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
            ColumnLayout {
                Layout.fillWidth: true
                visible: !search.text.trim() && !mode.currentIndex && !group.currentIndex && !state.currentIndex
                Paragraph { text: view.backend.status }
                Paragraph {
                    visible: !!text && !view.backend.testing
                    font.bold: true
                    text: view.lastBatch.summary || ""
                }
                Paragraph { visible: !!text && !view.backend.testing; text: (view.lastBatch.details || []).join("\n") }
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
                    text: (view.byId[14]?.answer || "").split("\n")[0]
                }
                Kirigami.Separator { Layout.fillWidth: true }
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
                            readonly property var row: view.byId[modelData] || ({})
                            Layout.fillWidth: true
                            Layout.leftMargin: Kirigami.Units.largeSpacing
                            C.ItemDelegate {
                                id: detail
                                objectName: "checkDetail" + line.modelData
                                Layout.fillWidth: true
                                checkable: true
                                contentItem: C.Label {
                                    textFormat: Text.PlainText
                                    wrapMode: Text.Wrap
                                    text: (line.row.title || "") + "  ·  " + (line.row.status || "") +
                                          (detail.checked ? "" : "\n" + (line.row.answer || "").split("\n")[0].slice(0, 115))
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
                                objectName: "reviewCheck" + line.modelData
                                visible: detail.checked && (!!line.row.interactive || !!line.row.batchable)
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
    BatchReview { id: review }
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
