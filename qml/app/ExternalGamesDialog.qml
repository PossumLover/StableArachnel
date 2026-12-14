import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs as Dialogs
import Qcm.Material as MD

MD.Dialog {
    id: root

    required property var libraryFacade
    required property var externalGames

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(800, parent ? parent.width - 32 : 720)
    height: Math.min(680, parent ? parent.height - 32 : 560)
    modal: true
    focus: true
    standardButtons: Dialog.NoButton
    title: reviewing ? qsTr("Choose Steam shortcuts")
                     : qsTr("Game shortcuts (%1)").arg(root.externalGames.shortcuts.length)

    property bool reviewing: false
    property var selectedKeys: []
    property bool scanningDrives: false
    property string scanMessage: ""

    Connections {
        target: root.libraryFacade
        function onInstalledGamesScanStarted() {
            root.scanningDrives = true
            root.scanMessage = ""
        }
        function onInstalledGamesScanFinished(added, skipped, inaccessible, message) {
            root.scanningDrives = false
            root.scanMessage = message
        }
    }

    function resetSelection() {
        reviewing = false
        selectedKeys = []
        search.clear()
        root.externalGames.clearPreview()
    }

    function scan(folder) {
        search.clear()
        selectedKeys = []
        reviewing = true
        root.externalGames.scanSteam(folder)
    }

    onAboutToShow: {
        if (!reviewing)
            resetSelection()
    }
    onOpened: search.forceActiveFocus()

    contentItem: ColumnLayout {
        spacing: MD.Token.spacing.small

        RowLayout {
            visible: !root.reviewing
            Layout.fillWidth: true
            MD.Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: qsTr("Installed by Sprout? Scan the drives in Settings → Storage to restore marked games to your library.")
            }
            MD.Button {
                objectName: "scanManagedGames"
                enabled: !root.scanningDrives
                text: root.scanningDrives ? qsTr("Scanning drives…") : qsTr("Scan drives")
                mdState.type: MD.Enum.BtOutlined
                onClicked: root.libraryFacade.scanInstalledGames()
            }
        }
        MD.LinearIndicator {
            visible: !root.reviewing && root.scanningDrives
            Layout.fillWidth: true
            indeterminate: true
            Accessible.name: qsTr("Scanning drives…")
        }
        MD.Label {
            objectName: "managedScanResult"
            visible: !root.reviewing && root.scanMessage.length > 0
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: root.scanMessage
        }
        MD.Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: root.reviewing
                  ? qsTr("Existing shortcuts skipped: %1. Only the games you select will be added.").arg(root.externalGames.skipped)
                  : qsTr("Installed elsewhere? Choose Steam games or a local executable to add shortcuts. Removing a shortcut leaves the game files in place.")
        }

        Flow {
            visible: !root.reviewing
            Layout.fillWidth: true
            spacing: MD.Token.spacing.small
            MD.Button {
                objectName: "scanSteamGames"
                text: qsTr("Scan Steam")
                onClicked: root.scan("")
            }
            MD.Button {
                text: qsTr("Choose Steam folder")
                mdState.type: MD.Enum.BtFilledTonal
                onClicked: steamFolder.open()
            }
            MD.Button {
                text: qsTr("Add local game")
                mdState.type: MD.Enum.BtFilledTonal
                onClicked: gameFolder.open()
            }
        }

        MD.TextField {
            id: search
            Layout.fillWidth: true
            placeholderText: qsTr("Search by name, folder or Steam ID")
            Accessible.name: placeholderText
            mdState.dense: true
        }
        MD.LinearIndicator {
            visible: root.externalGames.scanning
            Layout.fillWidth: true
            indeterminate: true
            Accessible.name: qsTr("Scanning Steam libraries…")
        }
        MD.Label {
            visible: root.externalGames.error.length > 0
            Layout.fillWidth: true
            color: MD.Token.color.error
            wrapMode: Text.Wrap
            text: root.externalGames.error
        }

        ListView {
            id: list
            Layout.fillHeight: true
            Layout.fillWidth: true
            Layout.minimumHeight: 0
            clip: true
            spacing: MD.Token.spacing.small
            ScrollBar.vertical: ScrollBar {}
            model: {
                const games = root.reviewing ? root.externalGames.preview : root.externalGames.shortcuts
                const query = search.text.trim().toLowerCase()
                return games.filter(game => [game.name, game.folder, game.appId, game.executable]
                                    .join(" ").toLowerCase().includes(query))
            }
            MD.Label {
                anchors.centerIn: parent
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                visible: list.count === 0 && !root.externalGames.scanning
                wrapMode: Text.Wrap
                text: search.text.trim().length ? qsTr("No matching games.")
                        : root.reviewing ? qsTr("No new Steam games found. Try choosing a Steam library folder.")
                                         : qsTr("No shortcuts yet.")
            }
            delegate: RowLayout {
                required property var modelData
                id: row
                width: ListView.view.width - 16
                spacing: MD.Token.spacing.small

                MD.CheckBox {
                    visible: root.reviewing
                    Accessible.name: row.modelData.name
                    checked: root.selectedKeys.includes(row.modelData.key)
                    onToggled: {
                        const key = row.modelData.key
                        root.selectedKeys = checked ? root.selectedKeys.concat([key])
                                                    : root.selectedKeys.filter(k => k !== key)
                    }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    spacing: 0
                    MD.Label {
                        Layout.fillWidth: true
                        textFormat: Text.PlainText
                        text: row.modelData.name
                        typescale: MD.Token.typescale.title_medium
                        elide: Text.ElideRight
                    }
                    MD.Label {
                        Layout.fillWidth: true
                        textFormat: Text.PlainText
                        text: row.modelData.appId
                              ? qsTr("Steam %1 · %2").arg(row.modelData.appId).arg(row.modelData.folder)
                              : qsTr("Local · %1").arg(row.modelData.executable)
                        color: MD.Token.color.on_surface_variant
                        elide: Text.ElideMiddle
                    }
                }
                MD.Button {
                    visible: !root.reviewing
                    text: qsTr("Play")
                    onClicked: root.externalGames.play(row.modelData.key)
                }
                MD.Button {
                    visible: !root.reviewing
                    text: qsTr("Remove shortcut")
                    mdState.type: MD.Enum.BtText
                    onClicked: root.externalGames.removeShortcut(row.modelData.key)
                }
            }
        }
        RowLayout {
            Layout.fillWidth: true
            MD.Button {
                visible: root.reviewing && list.count > 0
                text: qsTr("Select results")
                mdState.type: MD.Enum.BtText
                onClicked: root.selectedKeys = Array.from(new Set(root.selectedKeys.concat(
                               list.model.map(game => game.key))))
            }
            Item { Layout.fillWidth: true }
            MD.Button {
                visible: root.reviewing && !root.externalGames.scanning
                text: qsTr("Back")
                mdState.type: MD.Enum.BtText
                onClicked: root.resetSelection()
            }
            MD.Button {
                objectName: "addSteamSelection"
                visible: root.reviewing && root.externalGames.preview.length > 0
                enabled: root.selectedKeys.length > 0
                text: qsTr("Add selected (%1)").arg(root.selectedKeys.length)
                onClicked: {
                    if (root.externalGames.addSteam(root.selectedKeys))
                        root.resetSelection()
                }
            }
            MD.Button {
                visible: !root.reviewing || root.externalGames.scanning
                text: qsTr("Close")
                onClicked: root.close()
            }
        }
    }

    Dialogs.FolderDialog {
        id: steamFolder
        title: qsTr("Choose the Steam folder containing steamapps")
        onAccepted: root.scan(selectedFolder)
    }
    Dialogs.FolderDialog {
        id: gameFolder
        title: qsTr("Choose the local game folder")
        onAccepted: {
            executable.currentFolder = selectedFolder
            executable.open()
        }
    }
    Dialogs.FileDialog {
        id: executable
        title: qsTr("Choose the game executable")
        fileMode: Dialogs.FileDialog.OpenFile
        nameFilters: Qt.platform.os === "windows" ? [qsTr("Executables (*.exe *.EXE)")] : []
        onAccepted: {
            if (root.externalGames.addLocal(gameFolder.selectedFolder, selectedFile))
                search.clear()
        }
    }
}
