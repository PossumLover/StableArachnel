pragma ComponentBehavior: Bound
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
    width: Math.min(720, parent ? parent.width - 32 : 720)
    height: Math.min(640, parent ? parent.height - 32 : 560)
    font.family: "Nunito"
    modal: true
    focus: true
    standardButtons: Dialog.NoButton
    title: reviewing ? qsTr("Choose Steam games")
                     : discovering ? qsTr("Add installed games")
                                   : qsTr("Game shortcuts (%1)").arg(externalGames.shortcuts.length)

    property bool adding: false
    property bool reviewing: false
    readonly property bool hasShortcuts: externalGames.shortcuts.length > 0
    readonly property bool discovering: !reviewing && (adding || !hasShortcuts)
    readonly property var games: reviewing ? externalGames.preview : externalGames.shortcuts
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

    function resetSelection(addMore = false) {
        adding = addMore
        reviewing = false
        selectedKeys = []
        search.text = ""
        root.externalGames.clearPreview()
    }

    function scan(folder) {
        search.text = ""
        selectedKeys = []
        reviewing = true
        root.externalGames.scanSteam(folder)
    }

    onAboutToShow: {
        if (!reviewing)
            resetSelection()
    }
    onOpened: {
        if (search.visible)
            search.focusEditor()
    }

    component SourceCard: Rectangle {
        id: card
        required property string symbol
        required property string heading
        required property string description
        property string descriptionName
        default property alias actions: buttons.data

        Layout.fillWidth: true
        implicitHeight: details.implicitHeight + 2 * MD.Token.spacing.medium
        radius: MD.Token.shape.corner.large
        color: MD.Token.color.surface_container_low

        ColumnLayout {
            id: details
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: MD.Token.spacing.medium
            spacing: MD.Token.spacing.small

            RowLayout {
                spacing: MD.Token.spacing.small
                MD.Icon {
                    name: card.symbol
                    size: 22
                    color: MD.Token.color.primary
                }
                MD.Label {
                    Layout.fillWidth: true
                    typescale: MD.Token.typescale.title_medium
                    wrapMode: Text.Wrap
                    text: card.heading
                }
            }
            MD.Label {
                objectName: card.descriptionName
                Layout.fillWidth: true
                typescale: MD.Token.typescale.body_medium
                color: MD.Token.color.on_surface_variant
                wrapMode: Text.Wrap
                textFormat: Text.PlainText
                text: card.description
            }
            Flow {
                id: buttons
                Layout.fillWidth: true
                spacing: MD.Token.spacing.small
            }
        }
    }

    contentItem: ColumnLayout {
        spacing: MD.Token.spacing.small

        Flickable {
            id: discovery
            visible: root.discovering
            Layout.fillHeight: true
            Layout.fillWidth: true
            clip: true
            contentWidth: width
            contentHeight: sources.implicitHeight
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: MD.ScrollBar {}

            ColumnLayout {
                id: sources
                width: discovery.width - MD.Token.spacing.medium
                spacing: MD.Token.spacing.small

                SourceCard {
                    symbol: MD.Token.icon.sports_esports
                    heading: qsTr("Steam shortcuts")
                    description: qsTr("Find installed Steam games, then choose which shortcuts to add.")
                    MD.Button {
                        objectName: "scanSteamGames"
                        text: qsTr("Scan Steam")
                        mdState.type: MD.Enum.BtFilled
                        icon.name: MD.Token.icon.search
                        onClicked: root.scan("")
                    }
                    MD.Button {
                        text: qsTr("Choose Steam folder")
                        mdState.type: MD.Enum.BtOutlined
                        onClicked: steamFolder.open()
                    }
                }
                SourceCard {
                    symbol: MD.Token.icon.folder_open
                    heading: qsTr("Local shortcut")
                    description: qsTr("Choose a game folder, then select its executable.")
                    MD.Button {
                        text: qsTr("Add local game")
                        icon.name: MD.Token.icon.add
                        mdState.type: MD.Enum.BtFilledTonal
                        onClicked: gameFolder.open()
                    }
                }
                SourceCard {
                    symbol: MD.Token.icon.update
                    heading: qsTr("Restore Sprout games")
                    descriptionName: "managedScanResult"
                    description: root.scanMessage || qsTr("Find Sprout installations on the drives selected in Storage settings.")
                    MD.Button {
                        objectName: "scanManagedGames"
                        enabled: !root.scanningDrives
                        text: root.scanningDrives ? qsTr("Scanning drives…") : qsTr("Scan drives")
                        mdState.type: MD.Enum.BtOutlined
                        onClicked: root.libraryFacade.scanInstalledGames()
                    }
                }
                MD.LinearIndicator {
                    visible: root.scanningDrives
                    Layout.fillWidth: true
                    indeterminate: true
                    Accessible.name: qsTr("Scanning drives…")
                }
            }
        }

        LauncherSearchField {
            id: search
            objectName: "shortcutSearch"
            visible: !root.discovering && root.games.length > 0
            Layout.fillWidth: true
            placeholderText: qsTr("Search by name, folder or Steam ID")
        }
        MD.Label {
            visible: root.reviewing && !root.externalGames.scanning && root.externalGames.skipped > 0
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: qsTr("Existing shortcuts skipped: %1").arg(root.externalGames.skipped)
            color: MD.Token.color.on_surface_variant
        }
        RowLayout {
            visible: root.reviewing && root.games.length > 0
            Layout.fillWidth: true
            MD.Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                typescale: MD.Token.typescale.title_small
                text: qsTr("%1 selected").arg(root.selectedKeys.length)
            }
            MD.Button {
                objectName: "selectResults"
                enabled: list.count > 0
                text: search.text.trim().length ? qsTr("Select results") : qsTr("Select all")
                mdState.type: MD.Enum.BtText
                onClicked: root.selectedKeys = Array.from(new Set(root.selectedKeys.concat(
                               list.model.map(game => game.key))))
            }
            MD.Button {
                objectName: "clearSelection"
                enabled: root.selectedKeys.length > 0
                text: qsTr("Clear")
                mdState.type: MD.Enum.BtText
                onClicked: root.selectedKeys = []
            }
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
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            text: root.externalGames.error
        }

        ListView {
            id: list
            objectName: "shortcutList"
            visible: !root.discovering && count > 0
            Layout.fillHeight: true
            Layout.fillWidth: true
            Layout.minimumHeight: 0
            clip: true
            spacing: MD.Token.spacing.small
            ScrollBar.vertical: MD.ScrollBar {}
            model: {
                const query = search.text.trim().toLowerCase()
                return root.games.filter(game => [game.name, game.folder, game.appId, game.executable]
                                    .join(" ").toLowerCase().includes(query))
            }
            delegate: Rectangle {
                required property var modelData
                id: row
                readonly property bool selected: root.reviewing && root.selectedKeys.includes(modelData.key)
                width: ListView.view.width - MD.Token.spacing.medium
                height: rowContent.implicitHeight + 2 * MD.Token.spacing.small
                radius: MD.Token.shape.corner.medium
                color: selected ? MD.Token.color.secondary_container : MD.Token.color.surface_container_low

                function toggle() {
                    root.selectedKeys = selected ? root.selectedKeys.filter(k => k !== modelData.key)
                                                 : root.selectedKeys.concat([modelData.key])
                }

                RowLayout {
                    id: rowContent
                    anchors.fill: parent
                    anchors.margins: MD.Token.spacing.small
                    spacing: MD.Token.spacing.small

                    MD.CheckBox {
                        visible: root.reviewing
                        Accessible.name: row.modelData.name
                        checked: row.selected
                        onToggled: row.toggle()
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        spacing: 0
                        TapHandler {
                            enabled: root.reviewing
                            onTapped: row.toggle()
                        }
                        MD.Label {
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            color: row.selected ? MD.Token.color.on_secondary_container : MD.Token.color.on_surface
                            textFormat: Text.PlainText
                            text: row.modelData.name
                            typescale: MD.Token.typescale.title_medium
                            elide: Text.ElideRight
                        }
                        MD.Label {
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            textFormat: Text.PlainText
                            text: row.modelData.appId
                                  ? qsTr("Steam %1 · %2").arg(row.modelData.appId).arg(row.modelData.folder)
                                  : qsTr("Local · %1").arg(row.modelData.executable)
                            typescale: MD.Token.typescale.body_small
                            color: row.selected ? MD.Token.color.on_secondary_container : MD.Token.color.on_surface_variant
                            elide: Text.ElideMiddle
                        }
                    }
                    MD.Button {
                        visible: !root.reviewing
                        text: qsTr("Play")
                        icon.name: MD.Token.icon.play_arrow
                        mdState.type: MD.Enum.BtFilledTonal
                        onClicked: root.externalGames.play(row.modelData.key)
                    }
                    MD.IconButton {
                        visible: !root.reviewing
                        icon.name: MD.Token.icon.delete
                        Accessible.name: qsTr("Remove shortcut for %1").arg(row.modelData.name)
                        MD.ToolTip { visible: parent.hovered; text: qsTr("Remove shortcut") }
                        onClicked: root.externalGames.removeShortcut(row.modelData.key)
                    }
                }
            }
        }
        ColumnLayout {
            objectName: "shortcutEmptyState"
            visible: !root.discovering && list.count === 0
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: MD.Token.spacing.small
            Item { Layout.fillHeight: true }
            MD.Icon {
                Layout.alignment: Qt.AlignHCenter
                name: MD.Token.icon.search
                size: 32
                color: MD.Token.color.primary
            }
            MD.Label {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                typescale: MD.Token.typescale.title_medium
                wrapMode: Text.Wrap
                text: root.externalGames.scanning ? qsTr("Scanning Steam libraries…")
                      : search.text.trim().length ? qsTr("No matching games")
                                                  : qsTr("No new Steam games found")
            }
            MD.Button {
                objectName: "shortcutEmptyAction"
                Layout.alignment: Qt.AlignHCenter
                visible: !root.externalGames.scanning
                text: search.text.trim().length ? qsTr("Clear search") : qsTr("Choose Steam folder")
                mdState.type: MD.Enum.BtFilledTonal
                onClicked: {
                    if (search.text.trim().length)
                        search.text = ""
                    else
                        steamFolder.open()
                }
            }
            Item { Layout.fillHeight: true }
        }
        MD.Label {
            visible: !root.reviewing && !root.discovering
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            typescale: MD.Token.typescale.body_small
            color: MD.Token.color.on_surface_variant
            text: qsTr("Removing a shortcut keeps the game files on your device.")
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: MD.Token.spacing.small
            MD.Button {
                objectName: "shortcutBack"
                visible: (root.reviewing && !root.externalGames.scanning) || (root.discovering && root.hasShortcuts)
                text: qsTr("Back")
                mdState.type: MD.Enum.BtText
                onClicked: root.resetSelection(root.reviewing)
            }
            Item { Layout.fillWidth: true }
            MD.Button {
                visible: !root.reviewing || root.externalGames.scanning
                text: qsTr("Close")
                mdState.type: MD.Enum.BtText
                onClicked: root.close()
            }
            MD.Button {
                objectName: "addShortcuts"
                visible: !root.reviewing && !root.discovering
                text: qsTr("Add games")
                icon.name: MD.Token.icon.add
                onClicked: root.resetSelection(true)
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
                root.resetSelection()
        }
    }
}
