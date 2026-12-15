import QtQuick
import QtQuick.Layouts
import QtQuick.Dialogs as Dialogs
import Qcm.Material as MD

ModForm {
    id: root
    required property var manager
    signal deleteRequested(string name)

    function reset() {
        profileName.clear()
        config.checked = false
        contentY = 0
    }

    component Section: Rectangle {
        id: section
        required property string title
        required property string iconName
        default property alias fields: contents.data
        Layout.fillWidth: true
        implicitHeight: contents.implicitHeight + (root.height < 420 ? 20 : 32)
        radius: MD.Token.shape.corner.large
        color: MD.Token.color.surface_container_low

        readonly property ColumnLayout layout: ColumnLayout {
            id: contents
            parent: section
            anchors.centerIn: parent
            width: section.width - 32
            spacing: MD.Token.spacing.small
            RowLayout {
                spacing: MD.Token.spacing.small
                MD.Icon {
                    name: section.iconName
                    color: MD.Token.color.primary
                }
                MD.Label {
                    Layout.fillWidth: true
                    text: section.title
                    typescale: MD.Token.typescale.title_medium
                    font.weight: Font.DemiBold
                    wrapMode: Text.Wrap
                }
            }
        }
    }

    component Hint: MD.Label {
        Layout.fillWidth: true
        typescale: MD.Token.typescale.body_medium
        color: MD.Token.color.on_surface_variant
        wrapMode: Text.Wrap
    }

    Section {
        id: profileCard
        title: qsTr("Profiles")
        iconName: MD.Token.icon.tune

        Hint {
            text: profiles.count ? qsTr("Save the current selection of enabled mods or apply a saved selection.")
                                 : qsTr("No saved profiles yet. Name your selection of enabled mods to use it again later.")
        }
        GridLayout {
            Layout.fillWidth: true
            columns: profileCard.layout.width >= 200 + saveProfile.implicitWidth ? 2 : 1
            columnSpacing: MD.Token.spacing.medium
            rowSpacing: MD.Token.spacing.small
            MD.TextField {
                id: profileName
                objectName: "modProfileName"
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                placeholderText: qsTr("Profile name")
                Accessible.name: placeholderText
                typescale: MD.Token.typescale.body_large
                mdState.dense: true
            }
            MD.Button {
                id: saveProfile
                objectName: "modSaveProfile"
                icon.name: MD.Token.icon.save
                text: qsTr("Save profile")
                enabled: profileName.text.trim().length > 0
                onClicked: root.manager.saveProfile(profileName.text.trim())
            }
        }
        GridLayout {
            Layout.fillWidth: true
            visible: profiles.count > 0
            columns: profileCard.layout.width >= 200 + profileActions.implicitWidth ? 2 : 1
            columnSpacing: MD.Token.spacing.medium
            rowSpacing: MD.Token.spacing.small
            MD.ComboBox {
                id: profiles
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                Accessible.name: qsTr("Saved profiles")
                model: root.manager.profiles
            }
            RowLayout {
                id: profileActions
                spacing: MD.Token.spacing.small
                MD.Button {
                    objectName: "modApplyProfile"
                    text: qsTr("Apply")
                    enabled: profiles.currentIndex >= 0
                    mdState.type: MD.Enum.BtFilledTonal
                    onClicked: root.manager.activateProfile(profiles.currentText)
                }
                MD.Button {
                    objectName: "modDeleteProfile"
                    icon.name: MD.Token.icon.delete
                    text: qsTr("Delete")
                    enabled: profiles.currentIndex >= 0
                    mdState.type: MD.Enum.BtText
                    onClicked: root.deleteRequested(profiles.currentText)
                }
            }
        }
    }

    Section {
        id: packCard
        readonly property bool canExport: root.manager.installed.some(entry => entry.enabled)
        title: qsTr("Modpack ZIP")
        iconName: MD.Token.icon.share

        Hint {
            visible: !packCard.canExport
            text: qsTr("Enable at least one mod to export a modpack, or import an existing ZIP.")
        }
        MD.CheckBox {
            id: config
            text: qsTr("Include configuration files")
        }
        Hint {
            text: qsTr("Configuration files may contain personal information. Review them before sharing.")
            color: config.checked ? MD.Token.color.error : MD.Token.color.on_surface_variant
        }
        GridLayout {
            Layout.topMargin: root.height < 420 ? 0 : MD.Token.spacing.small
            columns: packCard.layout.width >= exportPack.implicitWidth + importPack.implicitWidth + columnSpacing ? 2 : 1
            columnSpacing: MD.Token.spacing.small
            rowSpacing: MD.Token.spacing.small
            MD.Button {
                id: exportPack
                Layout.fillWidth: true
                icon.name: MD.Token.icon.save
                text: qsTr("Export enabled mods")
                enabled: packCard.canExport
                onClicked: save.open()
            }
            MD.Button {
                id: importPack
                Layout.fillWidth: true
                icon.name: MD.Token.icon.folder_open
                text: qsTr("Import modpack")
                mdState.type: MD.Enum.BtFilledTonal
                onClicked: load.open()
            }
        }
    }
    Dialogs.FileDialog {
        id: load
        title: qsTr("Import modpack")
        nameFilters: [qsTr("Modpacks (*.zip *.ZIP)")]
        onAccepted: root.manager.importPack(selectedFile)
    }
    Dialogs.FileDialog {
        id: save
        title: qsTr("Export enabled mods")
        fileMode: Dialogs.FileDialog.SaveFile
        defaultSuffix: "zip"
        nameFilters: [qsTr("Modpacks (*.zip)")]
        onAccepted: root.manager.exportPack(selectedFile, config.checked)
    }
}
