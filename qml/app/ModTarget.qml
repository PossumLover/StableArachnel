import QtQuick
import QtQuick.Layouts
import Qcm.Material as MD

RowLayout {
    id: root
    required property var targets
    property string selection: ""
    readonly property string key: targets[picker.currentIndex]?.key ?? "auto"

    Layout.fillWidth: true
    MD.Label { id: label; typescale: MD.Token.typescale.body_medium; text: qsTr("Install location") }
    LauncherComboBox {
        id: picker
        objectName: "modTarget"
        Layout.fillWidth: true
        Layout.minimumWidth: 0
        Accessible.name: label.text
        model: root.targets
        textRole: "label"
        valueRole: "key"
        currentIndex: Math.max(0, root.targets.findIndex(item => item.key === root.selection))
        onActivated: index => root.selection = root.targets[index].key
    }
}
