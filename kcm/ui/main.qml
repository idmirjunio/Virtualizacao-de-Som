import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.kcmutils as KCM

KCM.AbstractKCM {
    id: page
    implicitWidth: Kirigami.Units.gridUnit * 38
    implicitHeight: Kirigami.Units.gridUnit * 31
    framedView: false
    header: ColumnLayout {
        QQC2.TabBar {
            id: tabs
            objectName: "tabs"
            Layout.fillWidth: true
            onCurrentIndexChanged: kcm.analysis.activate(currentIndex === 1)
            QQC2.TabButton {
                objectName: "devicesTab"
                text: i18n("Dispositivos virtuais")
            }
            QQC2.TabButton {
                objectName: "analysisTab"
                text: i18n("Análises e Verificações")
            }
        }
        GridLayout {
            Layout.fillWidth: true
            visible: kcm.analysis.testing
            columns: page.width < 490 ? 1 : 2
            QQC2.Label {
                Layout.fillWidth: true
                textFormat: Text.PlainText
                wrapMode: Text.Wrap
                text: kcm.analysis.progress
            }
            QQC2.Button {
                icon.name: "media-playback-stop"
                text: i18n("Parar e restaurar")
                onClicked: kcm.analysis.stop()
            }
        }
    }
    StackLayout {
        anchors.fill: parent
        currentIndex: tabs.currentIndex
        VirtualDevicesPage {}
        AnalysisPage { onVerify: id => verification.begin(id) }
    }
    VerificationDialog {
        id: verification
        parent: page
    }
    Connections {
        target: kcm.analysis
        function onAsk(id, token) { verification.respond(id, token) }
    }
}
