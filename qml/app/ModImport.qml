import QtQuick
import QtQuick.Layouts
import QtQuick.Dialogs as Dialogs
import Qcm.Material as MD

ModForm {
    id: root
    required property var manager

    function reset() {
        name.clear()
        target.selection = ""
        contentY = 0
    }

    function importUrl(url) {
        if (!manager.busy && /^file:\/+/i.test(String(url)))
            manager.importLocal(url, target.key, name.text.trim())
    }

    MD.Label {
        text: qsTr("Import a local mod")
        typescale: MD.Token.typescale.title_medium
    }
    ModTarget { id: target; targets: root.manager.targets }
    MD.TextField {
        id: name
        objectName: "modName"
        Layout.fillWidth: true
        placeholderText: qsTr("Mod name (optional)")
        Accessible.name: placeholderText
        mdState.dense: true
    }
    Rectangle {
        Layout.fillWidth: true
        implicitHeight: actions.implicitHeight + 48
        radius: MD.Token.shape.corner.large
        color: drop.containsDrag ? MD.Token.color.primary_container : MD.Token.color.surface_container
        border.color: MD.Token.color.outline

        DropArea {
            id: drop
            anchors.fill: parent
            onEntered: drag => {
                drag.accepted = root.visible && root.enabled && drag.hasUrls && drag.urls.length === 1
                                && /^file:\/+/i.test(String(drag.urls[0])) && !!(drag.supportedActions & Qt.CopyAction)
            }
            onDropped: event => {
                event.accept(Qt.CopyAction)
                root.importUrl(event.urls[0])
            }
        }
        ColumnLayout {
            id: actions
            anchors.centerIn: parent
            width: parent.width - 32
            spacing: MD.Token.spacing.medium
            MD.Label {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                text: qsTr("Drop a ZIP, 7z, DLL or extracted folder here to review it.")
            }
            RowLayout {
                Layout.alignment: Qt.AlignHCenter
                MD.Button {
                    text: qsTr("Choose file")
                    onClicked: file.open()
                }
                MD.Button {
                    text: qsTr("Choose folder")
                    mdState.type: MD.Enum.BtFilledTonal
                    onClicked: folder.open()
                }
            }
        }
    }
    Dialogs.FileDialog {
        id: file
        title: qsTr("Choose a mod file")
        nameFilters: [qsTr("Mod files (*.zip *.7z *.dll *.ZIP *.7Z *.DLL)")]
        onAccepted: root.importUrl(selectedFile)
    }
    Dialogs.FolderDialog {
        id: folder
        title: qsTr("Choose an extracted mod folder")
        onAccepted: root.importUrl(selectedFolder)
    }
}
