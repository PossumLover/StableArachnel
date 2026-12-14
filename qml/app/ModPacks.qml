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

    MD.Label {
        text: qsTr("Profiles")
        typescale: MD.Token.typescale.title_medium
    }
    MD.Label {
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        text: qsTr("Save the current selection of enabled mods or apply a saved selection.")
        color: MD.Token.color.on_surface_variant
    }
    RowLayout {
        Layout.fillWidth: true
        MD.TextField {
            id: profileName
            objectName: "modProfileName"
            Layout.fillWidth: true
            placeholderText: qsTr("Profile name")
            Accessible.name: placeholderText
            mdState.dense: true
        }
        MD.Button {
            objectName: "modSaveProfile"
            text: qsTr("Save profile")
            enabled: profileName.text.trim().length > 0
            onClicked: root.manager.saveProfile(profileName.text.trim())
        }
    }
    RowLayout {
        Layout.fillWidth: true
        visible: profiles.count > 0
        MD.ComboBox {
            id: profiles
            Layout.fillWidth: true
            Accessible.name: qsTr("Saved profiles")
            model: root.manager.profiles
        }
        MD.Button {
            objectName: "modApplyProfile"
            text: qsTr("Apply")
            enabled: profiles.currentIndex >= 0
            mdState.type: MD.Enum.BtFilledTonal
            onClicked: root.manager.activateProfile(profiles.currentText)
        }
        MD.Button {
            objectName: "modDeleteProfile"
            text: qsTr("Delete")
            enabled: profiles.currentIndex >= 0
            mdState.type: MD.Enum.BtText
            onClicked: root.deleteRequested(profiles.currentText)
        }
    }
    MD.Label {
        Layout.topMargin: MD.Token.spacing.medium
        text: qsTr("Modpack ZIP")
        typescale: MD.Token.typescale.title_medium
    }
    MD.CheckBox {
        id: config
        text: qsTr("Include configuration files")
    }
    MD.Label {
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        text: qsTr("Configuration files may contain personal information. Review them before sharing.")
        color: config.checked ? MD.Token.color.error : MD.Token.color.on_surface_variant
    }
    RowLayout {
        MD.Button {
            text: qsTr("Export enabled mods")
            enabled: root.manager.installed.some(entry => entry.enabled)
            onClicked: save.open()
        }
        MD.Button {
            text: qsTr("Import modpack")
            mdState.type: MD.Enum.BtFilledTonal
            onClicked: load.open()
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
