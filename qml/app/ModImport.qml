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

    Rectangle {
        Layout.fillWidth: true
        implicitHeight: settings.implicitHeight + 32
        radius: MD.Token.shape.corner.large
        color: MD.Token.color.surface_container_low

        ColumnLayout {
            id: settings
            anchors.centerIn: parent
            width: parent.width - 32
            spacing: MD.Token.spacing.medium

            RowLayout {
                spacing: MD.Token.spacing.small
                MD.Icon {
                    name: MD.Token.icon.tune
                    color: MD.Token.color.primary
                }
                MD.Label {
                    Layout.fillWidth: true
                    text: qsTr("Import a local mod")
                    typescale: MD.Token.typescale.title_medium
                    font.weight: Font.DemiBold
                    wrapMode: Text.Wrap
                }
            }
            GridLayout {
                Layout.fillWidth: true
                columns: settings.width >= 640 ? 2 : 1
                columnSpacing: MD.Token.spacing.large
                rowSpacing: MD.Token.spacing.small
                ModTarget {
                    id: target
                    Layout.minimumWidth: 0
                    targets: root.manager.targets
                }
                MD.TextField {
                    id: name
                    objectName: "modName"
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    Layout.preferredWidth: 240
                    placeholderText: qsTr("Mod name (optional)")
                    Accessible.name: placeholderText
                    typescale: MD.Token.typescale.body_large
                mdState.dense: true
                }
            }
        }
    }
    Rectangle {
        Layout.fillWidth: true
        implicitHeight: actions.implicitHeight + (root.height < 400 ? 32 : 64)
        radius: MD.Token.shape.corner.large
        color: drop.containsDrag ? MD.Token.color.primary_container : MD.Token.color.surface_container
        border.color: drop.containsDrag ? MD.Token.color.primary : MD.Token.color.outline_variant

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
            Rectangle {
                Layout.alignment: Qt.AlignHCenter
                implicitWidth: root.height < 400 ? 44 : 64
                implicitHeight: implicitWidth
                radius: width / 2
                color: MD.Token.color.primary_container
                MD.Icon {
                    anchors.centerIn: parent
                    name: MD.Token.icon.upload_file
                    size: parent.width / 2
                    color: MD.Token.color.on_primary_container
                }
            }
            MD.Label {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                text: drop.containsDrag ? qsTr("Release to review") : qsTr("Drop a mod here")
                typescale: MD.Token.typescale.title_large
                font.weight: Font.DemiBold
                color: drop.containsDrag ? MD.Token.color.on_primary_container : MD.Token.color.on_surface
            }
            MD.Label {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                text: qsTr("Choose a ZIP, 7z, DLL or extracted folder to review before installing.")
                typescale: MD.Token.typescale.body_medium
                color: drop.containsDrag ? MD.Token.color.on_primary_container : MD.Token.color.on_surface_variant
            }
            GridLayout {
                Layout.alignment: Qt.AlignHCenter
                columns: actions.width >= chooseFile.implicitWidth + chooseFolder.implicitWidth + columnSpacing ? 2 : 1
                columnSpacing: MD.Token.spacing.small
                rowSpacing: MD.Token.spacing.small
                MD.Button {
                    id: chooseFile
                    Layout.fillWidth: true
                    icon.name: MD.Token.icon.description
                    text: qsTr("Choose file")
                    onClicked: file.open()
                }
                MD.Button {
                    id: chooseFolder
                    Layout.fillWidth: true
                    icon.name: MD.Token.icon.folder_open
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
