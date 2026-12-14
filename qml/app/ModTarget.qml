import QtQuick
import QtQuick.Layouts
import Qcm.Material as MD

RowLayout {
    id: root
    required property var targets
    property string selection: ""
    readonly property string key: targets[picker.currentIndex]?.key ?? "auto"

    Layout.fillWidth: true
    MD.Label { id: label; text: qsTr("Install location") }
    MD.ComboBox {
        id: picker
        objectName: "modTarget"
        Layout.fillWidth: true
        Accessible.name: label.text
        model: root.targets
        textRole: "label"
        valueRole: "key"
        currentIndex: Math.max(0, root.targets.findIndex(item => item.key === root.selection))
        onActivated: index => root.selection = root.targets[index].key
    }
}
