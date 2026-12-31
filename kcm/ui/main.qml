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
            onCurrentIndexChanged: {
                kcm.analysis.activate(currentIndex > 0)
                if (currentIndex !== 1 && analyses) analyses.scopeKey = ""
            }
            QQC2.TabButton {
                objectName: "devicesTab"
                text: i18n("Dispositivos virtuais")
            }
            QQC2.TabButton {
                objectName: "analysisTab"
                text: i18n("Análises e Verificações")
            }
            QQC2.TabButton {
                objectName: "retaskTab"
                width: implicitWidth + Kirigami.Units.gridUnit
                text: i18n("Retask")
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
        BeepVolume {
            sliderName: "activeBeepVolume"
            visible: kcm.analysis.beeping
            value: kcm.analysis.beepLevel
            onAdjusted: level => kcm.analysis.beepLevel = level
        }
        QQC2.ProgressBar {
            Layout.fillWidth: true
            visible: kcm.analysis.batchProgress >= 0
            value: Math.max(0, kcm.analysis.batchProgress)
            Accessible.name: i18n("Progresso dos testes automáticos")
        }
    }
    StackLayout {
        anchors.fill: parent
        currentIndex: tabs.currentIndex
        VirtualDevicesPage {}
        AnalysisPage {
            id: analyses
            onVerify: id => verification.begin(id)
            onProfileTest: id => verification.openReview(id, true)
            onReturnToMap: tabs.setCurrentIndex(2)
        }
        RetaskPage {
            onRequirements: {
                analyses.scopeKey = kcm.analysis.retask.key
                tabs.setCurrentIndex(1)
            }
            onTest: id => verification.openReview(id, true)
        }
    }
    VerificationDialog {
        id: verification
        parent: page
    }
    Connections {
        target: kcm.analysis
        function onAsk(id, token, form) { verification.respond(id, token, form) }
    }
}
