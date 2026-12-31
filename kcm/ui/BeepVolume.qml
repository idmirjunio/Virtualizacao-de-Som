import QtQuick
import QtQuick.Controls as C
import QtQuick.Layouts

RowLayout {
    id: control
    property alias value: slider.value
    property alias sliderName: slider.objectName
    signal adjusted(int level)

    Layout.fillWidth: true
    C.Label {
        id: label
        text: i18n("Volume dos bipes")
    }
    C.Slider {
        id: slider
        Layout.fillWidth: true
        Layout.minimumWidth: 60
        from: -60
        to: -20
        value: -40
        stepSize: 1
        snapMode: C.Slider.SnapAlways
        Accessible.name: label.text
        onMoved: control.adjusted(Math.round(value))
    }
    C.Label { text: i18n("%1 dBFS", Math.round(slider.value)) }
}
