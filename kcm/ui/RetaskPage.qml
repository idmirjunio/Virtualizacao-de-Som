import QtQuick
import QtQuick.Controls as C
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

Item {
    id: view
    objectName: "retaskPage"
    signal requirements()
    signal test(int id)
    Layout.minimumWidth: 0
    Layout.minimumHeight: 0
    readonly property var backend: kcm.analysis
    readonly property var plan: backend.retask
    readonly property var wires: plan.wires || []
    readonly property string identity: plan.key || ""
    readonly property bool compact: width < 540
    readonly property int linkWidth: compact ? 26 : 74
    readonly property bool hasMap: wires.length > 0
    readonly property var selected: wires[wireIndex]
    property int channel: 0
    property int wireIndex: 0
    property bool byJack: false
    onIdentityChanged: {
        channel = wireIndex = 0
        byJack = false
        channels.positionViewAtBeginning()
        plugs.positionViewAtBeginning()
    }
    function carries(w, i) {
        return w && i >= w.first && i < w.first + w.count
    }
    function pickChannel(i) {
        byJack = false
        channel = i
        wireIndex = wires.findIndex(w => carries(w, i))
        plugs.positionViewAtIndex(wireIndex, ListView.Contain)
    }
    function pickPlug(i) {
        byJack = true
        wireIndex = i
        channel = wires[i].first
        channels.positionViewAtIndex(channel, ListView.Beginning)
    }
    function range(w) {
        const n = 1 + w.first - (w.input ? plan.outCount : 0)
        return w.count > 1 ? n + "–" + (n + w.count - 1) : String(n)
    }
    function position(i) {
        const names = {FL:i18n("Frontal esquerda"), FR:i18n("Frontal direita"), FC:i18n("Central"),
                       LFE:i18n("Subwoofer"), RL:i18n("Traseira esquerda"), RR:i18n("Traseira direita"),
                       SL:i18n("Lateral esquerda"), SR:i18n("Lateral direita"), RC:i18n("Central traseira"),
                       MONO:i18n("Mono")}
        if (i >= plan.outCount) {
            const n = i - plan.outCount
            const p = plan.inputPositions?.[n]
            return i18n("Entrada %1", n+1) + (p ? " · " + p : "")
        }
        const p = plan.positions?.[i]
        return names[p] || p || i18n("Saída %1", i+1)
    }
    component Note: C.Label {
        Layout.fillWidth: true
        Layout.minimumWidth: 0
        textFormat: Text.PlainText
        wrapMode: Text.Wrap
    }
    component Selector: C.ComboBox {
        Layout.fillWidth: true
        Layout.minimumWidth: 0
        enabled: !view.backend.testing && count > 0
    }

    ColumnLayout {
        anchors.fill: parent
        RowLayout {
            Selector {
                objectName: "retaskCard"
                model: view.backend.cards
                currentIndex: view.backend.index
                displayText: currentIndex < 0 ? i18n("Selecione uma placa física") : currentText
                Accessible.name: i18n("Placa física")
                onActivated: index => view.backend.select(index)
            }
            C.ToolButton {
                objectName: "updateRetask"
                icon.name: "view-refresh"
                text: i18n("Atualizar")
                enabled: !view.backend.refreshing && !view.backend.testing
                onClicked: view.backend.refresh()
            }
        }
        Kirigami.PlaceholderMessage {
            visible: !view.plan.outputs
            Layout.fillWidth: true
            Layout.fillHeight: true
            icon.name: "audio-card"
            text: view.backend.refreshing ? i18n("Lendo a placa…") : view.backend.index >= 0 ?
                i18n("Identidade da placa em conflito") : i18n("Escolha uma placa física")
            explanation: view.backend.cards.length ? i18n("Confira o dispositivo e o barramento antes de continuar.") :
                i18n("Conecte uma placa ALSA e atualize o inventário.")
        }
        ColumnLayout {
            visible: !!view.plan.outputs
            Layout.fillHeight: true
            Layout.fillWidth: true
            spacing: Kirigami.Units.smallSpacing
            Note {
                text: view.backend.status.split("\n")[0]
                opacity: 0.85
            }
            RowLayout {
                Layout.fillWidth: true
                ColumnLayout {
                    Layout.preferredWidth: view.width / 2
                    spacing: 1
                    Note { font.bold: true; text: i18n("Reprodução") }
                    Selector {
                        objectName: "retaskOutput"
                        Accessible.name: i18n("Perfil de reprodução")
                        model: view.plan.outputs || []
                        currentIndex: view.plan.out ?? -1
                        onActivated: index => view.backend.choose(index, view.plan.input)
                    }
                }
                ColumnLayout {
                    Layout.preferredWidth: view.width / 2
                    spacing: 1
                    Note { font.bold: true; text: i18n("Captura") }
                    Selector {
                        objectName: "retaskInput"
                        Accessible.name: i18n("Perfil de captura")
                        model: view.plan.inputs || []
                        currentIndex: view.plan.input ?? -1
                        onActivated: index => view.backend.choose(view.plan.out, index)
                    }
                }
            }
            RowLayout {
                visible: view.hasMap || !!view.plan.more
                Selector {
                    objectName: "retaskVariant"
                    Accessible.name: i18n("Variante de ligação")
                    model: view.plan.variants || []
                    currentIndex: view.plan.index ?? -1
                    onActivated: index => view.backend.chooseVariant(index)
                }
                C.ToolButton {
                    visible: !!view.plan.more
                    text: i18n("Mais ligações")
                    enabled: !view.backend.testing
                    onClicked: view.backend.moreVariants()
                }
            }
            Note {
                text: [view.plan.status,view.plan.summary].filter(Boolean).join(" · ")
            }
            Note {
                visible: !!text
                text: view.plan.blocked || view.backend.message.slice(0,150)
                maximumLineCount: 2
                elide: Text.ElideRight
            }
            Kirigami.Separator { Layout.fillWidth: true }
            RowLayout {
                visible: view.hasMap
                Note { font.bold: true; text: i18n("Canais"); Layout.preferredWidth: (view.width - view.linkWidth) * 0.43 }
                Item { Layout.preferredWidth: view.linkWidth }
                Note { font.bold: true; text: i18n("Conectores"); Layout.preferredWidth: (view.width - view.linkWidth) * 0.57 }
            }
            RowLayout {
                Layout.fillHeight: true
                Layout.fillWidth: true
                spacing: Kirigami.Units.smallSpacing
                ListView {
                    id: channels
                    objectName: "retaskChannels"
                    Layout.preferredWidth: (view.width - view.linkWidth) * 0.43
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    reuseItems: true
                    model: view.hasMap ? view.plan.outCount + view.plan.inCount : 0
                    C.ScrollBar.vertical: C.ScrollBar {}
                    delegate: C.ItemDelegate {
                        id: channelRow
                        objectName: "retaskChannel" + index
                        required property int index
                        width: channels.width - Kirigami.Units.smallSpacing
                        implicitHeight: Math.max(implicitContentHeight + topPadding + bottomPadding, Kirigami.Units.gridUnit * 2)
                        highlighted: view.byJack ? !!view.carries(view.selected,index) : view.channel === index
                        Accessible.name: view.position(index)
                        onClicked: view.pickChannel(index)
                        contentItem: RowLayout {
                            C.Label {
                                text: (channelRow.index < view.plan.outCount ? "→ " : "← ") +
                                      (1 + channelRow.index - (channelRow.index < view.plan.outCount ? 0 : view.plan.outCount))
                                font.bold: true
                            }
                            Note { text: view.position(channelRow.index); font.bold: channelRow.highlighted }
                        }
                    }
                }
                Canvas {
                    id: links
                    Layout.preferredWidth: view.linkWidth
                    Layout.fillHeight: true
                    readonly property color active: Kirigami.Theme.highlightColor
                    readonly property color neutral: Kirigami.Theme.textColor
                    onActiveChanged: requestPaint()
                    onNeutralChanged: requestPaint()
                    onVisibleChanged: if (visible) requestPaint()
                    Connections {
                        target: view
                        function onWiresChanged() { Qt.callLater(links.requestPaint) }
                        function onChannelChanged() { links.requestPaint() }
                        function onWireIndexChanged() { links.requestPaint() }
                        function onByJackChanged() { links.requestPaint() }
                    }
                    Connections {
                        target: channels
                        function onContentYChanged() { links.requestPaint() }
                        function onContentHeightChanged() { links.requestPaint() }
                    }
                    Connections {
                        target: plugs
                        function onContentYChanged() { links.requestPaint() }
                        function onContentHeightChanged() { links.requestPaint() }
                    }
                    onPaint: {
                        const ctx = getContext("2d")
                        ctx.clearRect(0,0,width,height)
                        // Only link currently materialized rows in the two virtualized lists.
                        for (const row of channels.contentItem.children) {
                            if (row.index === undefined || row.index < 0 || row.index >= channels.count) continue
                            const a = row.y + row.height / 2 - channels.contentY
                            if (a < 0 || a > height) continue
                            for (const jack of plugs.contentItem.children) {
                                if (jack.index === undefined || jack.index < 0 || !view.carries(view.wires[jack.index], row.index)) continue
                                const b = jack.y + jack.height / 2 - plugs.contentY
                                if (b < 0 || b > height) continue
                                const selected = row.highlighted && jack.highlighted
                                ctx.strokeStyle = selected ? active : neutral
                                ctx.lineWidth = selected ? 3 : 1.5
                                ctx.globalAlpha = selected ? 1 : 0.4
                                ctx.beginPath()
                                ctx.moveTo(0,a)
                                ctx.bezierCurveTo(width * 0.6,a,width * 0.4,b,width,b)
                                ctx.stroke()
                            }
                        }
                    }
                }
                ListView {
                    id: plugs
                    objectName: "retaskJacks"
                    Layout.preferredWidth: (view.width - view.linkWidth) * 0.57
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    reuseItems: true
                    model: view.wires
                    C.ScrollBar.vertical: C.ScrollBar {}
                    delegate: C.ItemDelegate {
                        id: plug
                        objectName: "retaskJack" + index
                        required property var modelData
                        required property int index
                        width: plugs.width - Kirigami.Units.smallSpacing
                        implicitHeight: Math.max(implicitContentHeight + topPadding + bottomPadding, Kirigami.Units.gridUnit * (modelData.count > 1 ? 4 : 2.5))
                        highlighted: view.byJack ? view.wireIndex === index : !!view.carries(modelData,view.channel)
                        Accessible.name: modelData.name
                        onClicked: view.pickPlug(index)
                        contentItem: RowLayout {
                            Rectangle {
                                implicitWidth: Kirigami.Units.iconSizes.smallMedium
                                implicitHeight: implicitWidth
                                radius: width/2
                                color: "transparent"
                                border.color: Kirigami.Theme.textColor
                                border.width: 2
                                Rectangle {
                                    anchors.centerIn: parent
                                    width: parent.width * 0.48
                                    height: width
                                    radius: width/2
                                    color: plug.highlighted ? Kirigami.Theme.highlightColor : Kirigami.Theme.textColor
                                }
                            }
                            ColumnLayout {
                                spacing: 1
                                Note { text: plug.modelData.name; font.bold: plug.highlighted }
                                Note {
                                    opacity: 0.8
                                    text: [plug.modelData.input ? i18n("Entrada %1",view.range(plug.modelData)) : i18n("Saída %1",view.range(plug.modelData)),plug.modelData.state].join(" · ")
                                }
                            }
                        }
                    }
                }
            }
            C.Frame {
                visible: view.hasMap
                Layout.fillWidth: true
                ColumnLayout {
                    anchors.fill: parent
                    spacing: 2
                    Note {
                        font.bold: true
                        text: !view.selected ? "" : (view.selected.input ? i18n("Captura") : i18n("Reprodução")) +
                            " · " + view.selected.path
                    }
                    Note {
                        text: !view.selected ? "" : i18n("Contato · %1", (view.selected.input ? view.plan.inputContacts?.[view.channel-view.plan.outCount] : view.plan.contacts?.[view.channel]) || i18n("A identificar")) +
                            (view.plan.mirror ? " · " + i18n("Sinal compartilhado") : "") +
                            (view.selected.active ? " · " + i18n("Rota selecionada pelo driver") : "")
                    }
                }
            }
            GridLayout {
                columns: view.compact ? 1 : 2
                C.Button {
                    objectName: "retaskRequirements"
                    icon.name: "view-list-details"
                    text: i18n("Ver análises necessárias (%1)",view.plan.pending?.length || 0)
                    enabled: view.hasMap && !view.backend.testing
                    onClicked: view.requirements()
                }
                C.Button {
                    objectName: "retaskTrial"
                    visible: !!view.plan.pins?.length && !!view.plan.pending?.includes(30)
                    text: i18n("Ensaiar direções…")
                    enabled: !view.backend.testing && !view.backend.refreshing && !!view.plan.pending?.includes(30)
                    onClicked: view.test(30)
                }
            }
        }
    }
}
