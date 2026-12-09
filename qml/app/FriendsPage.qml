import QtQuick
import QtQuick.Dialogs as Dialogs
import QtQuick.Layouts

import Arachnel.Core 1.0
import Qcm.Material as MD

Item {
    id: root

    signal openGame(string gameId)
    signal openSettings()

    readonly property int pageMargin: Appearance.pageMargin
    readonly property int cardRadius: MD.Token.shape.corner.extra_large
    readonly property bool emptyState: Core.social.friends.count === 0

    // Ticks once a minute so "Last seen 5 min ago" does not freeze.
    property real now: Date.now()
    Timer {
        interval: 60000
        running: root.visible
        repeat: true
        onTriggered: root.now = Date.now()
    }

    function relativeTime(iso, nowMs) {
        const t = Date.parse(iso || "")
        if (isNaN(t))
            return ""
        const minutes = Math.floor(Math.max(0, nowMs - t) / 60000)
        if (minutes < 1)
            return qsTr("just now")
        if (minutes < 60)
            return qsTr("%1 min ago").arg(minutes)
        const hours = Math.floor(minutes / 60)
        if (hours < 24)
            return qsTr("%1 h ago").arg(hours)
        const days = Math.floor(hours / 24)
        if (days < 30)
            return qsTr("%1 d ago").arg(days)
        return new Date(t).toLocaleDateString()
    }

    function submitInvite(code) {
        const digits = String(code).replace(/[^0-9]/g, "")
        if (digits.length !== 6)
            return
        Core.acceptFriendInvite(digits)
        emptyAddPin.text = ""
        listAddPin.text = ""
    }

    // v2: the same big title as every other page; the empty-state content stays centered below.
    DisplayTitle {
        x: root.pageMargin
        y: root.pageMargin
        z: 2
        visible: root.emptyState
        text: qsTr("Friends")
    }

    Item {
        anchors.fill: parent
        opacity: root.emptyState ? 1 : 0
        visible: opacity > 0
        Behavior on opacity {
            NumberAnimation {
                duration: AppMotion.short
                easing: AppMotion.standard
            }
        }
        ColumnLayout {
            anchors.centerIn: parent
            width: Math.min(parent.width - root.pageMargin * 2, 880)
            spacing: MD.Token.spacing.extra_large

            ColumnLayout {
                Layout.fillWidth: true
                spacing: MD.Token.spacing.extra_small

                MD.Label {
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignHCenter
                    text: qsTr("You appear as %1").arg(Core.social.displayName)
                    typescale: MD.Token.typescale.headline_small
                }

                MD.Label {
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignHCenter
                    text: qsTr("Friends you add can see when you are online and which game you are playing.")
                    color: MD.Token.color.on_surface_variant
                    typescale: MD.Token.typescale.body_medium
                    wrapMode: Text.WordWrap
                }

                MD.Button {
                    Layout.alignment: Qt.AlignHCenter
                    text: qsTr("Change in settings")
                    mdState.type: MD.Enum.BtText
                    onClicked: root.openSettings()
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: MD.Token.spacing.large

                MD.ElevationRectangle {
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    Layout.preferredHeight: Math.max(createCol.implicitHeight, addCol.implicitHeight)
                                           + MD.Token.spacing.extra_large * 2
                    radius: root.cardRadius
                    color: MD.Token.color.surface_container
                    elevation: MD.Token.elevation.level1

                    ColumnLayout {
                        id: createCol
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        anchors.leftMargin: root.width < 1000 ? MD.Token.spacing.large : MD.Token.spacing.extra_large
                        anchors.rightMargin: root.width < 1000 ? MD.Token.spacing.large : MD.Token.spacing.extra_large
                        spacing: MD.Token.spacing.medium

                        ShapeIcon {
                            Layout.alignment: Qt.AlignHCenter
                            Layout.preferredWidth: 80
                            Layout.preferredHeight: 80
                            iconName: MD.Token.icon.key
                            kind: "cookie9"
                            color: MD.Token.color.primary_container
                            iconColor: MD.Token.color.on_primary_container
                            iconSize: 34
                        }

                        MD.Label {
                            Layout.fillWidth: true
                            horizontalAlignment: Text.AlignHCenter
                            text: qsTr("Create a friend code")
                            typescale: MD.Token.typescale.title_medium
                        }

                        FriendCodePin {
                            maxWidth: parent.width
                            Layout.alignment: Qt.AlignHCenter
                            visible: (Core.social.pendingInviteCode || "").length > 0
                            text: Core.social.pendingInviteCode
                            readOnly: true
                        }

                        MD.Label {
                            Layout.fillWidth: true
                            horizontalAlignment: Text.AlignHCenter
                            visible: (Core.social.pendingInviteCode || "").length === 0
                            text: qsTr("Share it with someone on another device.")
                            wrapMode: Text.WordWrap
                            color: MD.Token.color.on_surface_variant
                            typescale: MD.Token.typescale.body_medium
                        }

                        MD.Button {
                            Layout.alignment: Qt.AlignHCenter
                            text: (Core.social.pendingInviteCode || "").length
                                  ? qsTr("New code")
                                  : qsTr("Create code")
                            icon.name: MD.Token.icon.key
                            mdState.type: MD.Enum.BtFilled
                            onClicked: Core.createFriendInvite()
                        }
                    }
                }

                MD.ElevationRectangle {
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    Layout.preferredHeight: Math.max(createCol.implicitHeight, addCol.implicitHeight)
                                           + MD.Token.spacing.extra_large * 2
                    radius: root.cardRadius
                    color: MD.Token.color.surface_container
                    elevation: MD.Token.elevation.level1

                    ColumnLayout {
                        id: addCol
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        anchors.leftMargin: root.width < 1000 ? MD.Token.spacing.large : MD.Token.spacing.extra_large
                        anchors.rightMargin: root.width < 1000 ? MD.Token.spacing.large : MD.Token.spacing.extra_large
                        spacing: MD.Token.spacing.medium

                        ShapeIcon {
                            Layout.alignment: Qt.AlignHCenter
                            Layout.preferredWidth: 80
                            Layout.preferredHeight: 80
                            iconName: MD.Token.icon.person_add
                            kind: "clover4"
                            color: MD.Token.color.secondary_container
                            iconColor: MD.Token.color.on_secondary_container
                            iconSize: 34
                        }

                        MD.Label {
                            Layout.fillWidth: true
                            horizontalAlignment: Text.AlignHCenter
                            text: qsTr("Add a friend")
                            typescale: MD.Token.typescale.title_medium
                        }

                        FriendCodePin {
                            id: emptyAddPin
                            maxWidth: parent.width
                            Layout.alignment: Qt.AlignHCenter
                            onAccepted: root.submitInvite(emptyAddPin.text)
                        }

                        MD.Button {
                            Layout.alignment: Qt.AlignHCenter
                            text: qsTr("Add friend")
                            icon.name: MD.Token.icon.person_add
                            mdState.type: MD.Enum.BtFilledTonal
                            enabled: emptyAddPin.complete
                            onClicked: root.submitInvite(emptyAddPin.text)
                        }
                    }
                }
            }
        }
    }

    Flickable {
        anchors.fill: parent
        opacity: !root.emptyState ? 1 : 0
        visible: opacity > 0
        Behavior on opacity {
            NumberAnimation {
                duration: AppMotion.short
                easing: AppMotion.standard
            }
        }
        contentWidth: width
        contentHeight: listCol.implicitHeight + root.pageMargin
        clip: true
        boundsBehavior: Flickable.StopAtBounds

        ColumnLayout {
            id: listCol
            width: parent.width
            spacing: MD.Token.spacing.large

            ColumnLayout {
                Layout.fillWidth: true
                Layout.leftMargin: root.pageMargin
                Layout.rightMargin: root.pageMargin
                Layout.topMargin: root.pageMargin
                spacing: MD.Token.spacing.medium

                RowLayout {
                    Layout.fillWidth: true
                    spacing: MD.Token.spacing.medium

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 2

                        MD.Label {
                            text: qsTr("Friends")
                            typescale: MD.Token.typescale.headline_small
                        }

                        MD.Label {
                            text: qsTr("You appear as %1").arg(Core.social.displayName)
                            color: MD.Token.color.on_surface_variant
                            typescale: MD.Token.typescale.body_medium
                        }
                    }

                    FriendCodePin {
                        visible: (Core.social.pendingInviteCode || "").length > 0
                        text: Core.social.pendingInviteCode
                        readOnly: true
                    }

                    MD.Button {
                        text: (Core.social.pendingInviteCode || "").length
                              ? qsTr("New code")
                              : qsTr("Create code")
                        icon.name: MD.Token.icon.key
                        mdState.type: MD.Enum.BtText
                        onClicked: Core.createFriendInvite()
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: MD.Token.spacing.small

                    FriendCodePin {
                        id: listAddPin
                        onAccepted: root.submitInvite(listAddPin.text)
                    }

                    MD.Button {
                        text: qsTr("Add")
                        icon.name: MD.Token.icon.person_add
                        mdState.type: MD.Enum.BtFilledTonal
                        enabled: listAddPin.complete
                        onClicked: root.submitInvite(listAddPin.text)
                    }

                    Item { Layout.fillWidth: true }
                }
            }

            MD.ElevationRectangle {
                Layout.fillWidth: true
                Layout.leftMargin: root.pageMargin
                Layout.rightMargin: root.pageMargin
                implicitHeight: friendsCol.implicitHeight + MD.Token.spacing.small * 2
                radius: MD.Token.shape.corner.large
                color: MD.Token.color.surface_container
                elevation: MD.Token.elevation.level0

                ColumnLayout {
                    id: friendsCol
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: MD.Token.spacing.small
                    spacing: 0

                    Repeater {
                        model: Core.social.friends

                        ColumnLayout {
                            id: friendItem
                            required property string friendId
                            required property string nickname
                            required property bool online
                            required property string currentGameId
                            required property string currentGameTitle
                            required property string currentGameCoverUrl
                            required property string lastSeenAt
                            required property string suggestedGameId
                            required property string suggestedGameTitle
                            required property string suggestedAt
                            required property int index

                            readonly property bool playing: online && currentGameId.length > 0
                            readonly property bool gameInstalled:
                                playing && LibraryFacade.isEntryPlayable(currentGameId)

                            Layout.fillWidth: true
                            spacing: 0

                            RowLayout {
                                Layout.fillWidth: true
                                Layout.leftMargin: MD.Token.spacing.small
                                Layout.rightMargin: MD.Token.spacing.extra_small
                                Layout.topMargin: MD.Token.spacing.small
                                Layout.bottomMargin: MD.Token.spacing.small
                                spacing: MD.Token.spacing.medium

                                // Their game's cover while they play; the initial otherwise.
                                Item {
                                    Layout.preferredWidth: friendItem.playing ? 72 : MD.Token.spacing.extra_large
                                    Layout.preferredHeight: friendItem.playing ? 34 : MD.Token.spacing.extra_large
                                    Layout.alignment: Qt.AlignVCenter

                                    Rectangle {
                                        anchors.fill: parent
                                        visible: !friendItem.playing || cover.status !== Image.Ready
                                        radius: friendItem.playing ? MD.Token.shape.corner.small
                                                                   : MD.Token.shape.corner.full
                                        color: friendItem.online ? MD.Token.color.primary_container
                                                                 : MD.Token.color.surface_container_high

                                        MD.Label {
                                            anchors.centerIn: parent
                                            text: friendItem.nickname.length
                                                  ? friendItem.nickname.charAt(0).toUpperCase() : "?"
                                            typescale: MD.Token.typescale.title_small
                                            color: friendItem.online ? MD.Token.color.on_primary_container
                                                                     : MD.Token.color.on_surface_variant
                                        }
                                    }

                                    Image {
                                        id: cover
                                        anchors.fill: parent
                                        visible: friendItem.playing && status === Image.Ready
                                        source: friendItem.playing ? friendItem.currentGameCoverUrl : ""
                                        fillMode: Image.PreserveAspectCrop
                                        asynchronous: true
                                        smooth: true
                                    }
                                }

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 2

                                    MD.Label {
                                        Layout.fillWidth: true
                                        text: friendItem.nickname
                                        elide: Text.ElideRight
                                        typescale: MD.Token.typescale.title_small
                                    }

                                    MD.Label {
                                        Layout.fillWidth: true
                                        text: friendItem.playing
                                              ? qsTr("Playing %1").arg(friendItem.currentGameTitle || qsTr("a game"))
                                              : friendItem.online
                                                ? qsTr("Online")
                                                : (friendItem.lastSeenAt.length
                                                   ? qsTr("Last seen %1").arg(root.relativeTime(friendItem.lastSeenAt, root.now))
                                                   : qsTr("Offline"))
                                        elide: Text.ElideRight
                                        color: friendItem.online ? MD.Token.color.primary
                                                                 : MD.Token.color.on_surface_variant
                                        typescale: MD.Token.typescale.body_small
                                    }
                                }

                                MD.Button {
                                    visible: friendItem.playing
                                    text: friendItem.gameInstalled ? qsTr("Play") : qsTr("View")
                                    mdState.type: friendItem.gameInstalled ? MD.Enum.BtFilledTonal : MD.Enum.BtText
                                    onClicked: friendItem.gameInstalled
                                               ? LibraryFacade.launchGame(friendItem.currentGameId)
                                               : root.openGame(friendItem.currentGameId)
                                }

                                MD.Button {
                                    text: qsTr("Compare libraries")
                                    mdState.type: MD.Enum.BtText
                                    onClicked: sharedDialog.openFor(friendItem.friendId, friendItem.nickname)
                                }

                                MD.IconButton {
                                    mdState.type: MD.Enum.IBtStandard
                                    icon.name: MD.Token.icon.share
                                    onClicked: suggestDialog.openFor(friendItem.friendId, friendItem.nickname)
                                }

                                MD.IconButton {
                                    mdState.type: MD.Enum.IBtStandard
                                    icon.name: MD.Token.icon.edit
                                    onClicked: renameDialog.openFor(friendItem.friendId, friendItem.nickname)
                                }

                                MD.IconButton {
                                    mdState.type: MD.Enum.IBtStandard
                                    icon.name: MD.Token.icon.delete
                                    onClicked: Core.removeFriendById(friendItem.friendId)
                                }
                            }

                            // What they last suggested to you - the relay delivers it, the
                            // page never showed it.
                            RowLayout {
                                Layout.fillWidth: true
                                Layout.leftMargin: MD.Token.spacing.extra_large + MD.Token.spacing.medium
                                Layout.rightMargin: MD.Token.spacing.extra_small
                                Layout.bottomMargin: MD.Token.spacing.small
                                visible: friendItem.suggestedGameId.length > 0
                                spacing: MD.Token.spacing.small

                                MD.Label {
                                    Layout.fillWidth: true
                                    text: qsTr("Suggested %1 · %2")
                                          .arg(friendItem.suggestedGameTitle || qsTr("a game"))
                                          .arg(root.relativeTime(friendItem.suggestedAt, root.now))
                                    elide: Text.ElideRight
                                    color: MD.Token.color.on_surface_variant
                                    typescale: MD.Token.typescale.body_small
                                }

                                MD.Button {
                                    text: qsTr("View")
                                    mdState.type: MD.Enum.BtText
                                    onClicked: root.openGame(friendItem.suggestedGameId)
                                }
                            }

                            MD.Divider {
                                Layout.fillWidth: true
                                Layout.leftMargin: MD.Token.spacing.extra_large + MD.Token.spacing.medium
                                visible: friendItem.index < Core.social.friends.count - 1
                            }
                        }
                    }
                }
            }
        }
    }

    MD.Dialog {
        id: renameDialog
        property string friendId: ""
        title: qsTr("Rename friend")
        modal: true
        width: Math.min(400, root.width > 0 ? root.width - 48 : 400)

        function openFor(id, nickname) {
            friendId = id
            renameField.text = nickname
            open()
            renameField.forceActiveFocus()
            renameField.selectAll()
        }
        function commit() {
            Core.renameFriendById(friendId, renameField.text.trim())
            close()
        }

        ColumnLayout {
            width: renameDialog.width - renameDialog.horizontalPadding * 2
            spacing: MD.Token.spacing.medium

            MD.TextField {
                id: renameField
                Layout.fillWidth: true
                onAccepted: renameDialog.commit()
            }

            RowLayout {
                Layout.alignment: Qt.AlignRight
                MD.Button {
                    text: qsTr("Cancel")
                    mdState.type: MD.Enum.BtText
                    onClicked: renameDialog.close()
                }
                MD.Button {
                    text: qsTr("Save")
                    mdState.type: MD.Enum.BtFilledTonal
                    onClicked: renameDialog.commit()
                }
            }
        }
    }

    MD.Dialog {
        id: sharedDialog
        standardButtons: MD.Dialog.Close
        property string friendId
        property string friendName
        property var comparison: ({})
        property string message: ""
        function openFor(id, name) {
            friendId = id
            friendName = name
            comparison = ({})
            message = ""
            open()
        }
        function compareFile(url) {
            const result = Core.compareLibrarySnapshot(url)
            if (result.error) {
                comparison = ({})
                message = result.error
                return
            }
            comparison = result
            message = ""
        }
        modal: true
        width: Math.min(540, root.width - 48)
        title: qsTr("Installed on both PCs")
        contentItem: ColumnLayout {
            spacing: MD.Token.spacing.medium
            MD.Label {
                Layout.fillWidth: true
                text: qsTr("Open a list shared by %1, or export yours to send. Lists contain game IDs, available Steam build numbers, and the export date.").arg(sharedDialog.friendName)
                textFormat: Text.PlainText
                wrapMode: Text.WordWrap
            }
            RowLayout {
                MD.Button {
                    text: qsTr("Open shared list")
                    onClicked: openList.open()
                }
                MD.Button {
                    text: qsTr("Export my list")
                    mdState.type: MD.Enum.BtFilledTonal
                    onClicked: saveList.open()
                }
            }
            MD.Label {
                Layout.fillWidth: true
                visible: text.length > 0
                text: sharedDialog.message
                wrapMode: Text.WordWrap
            }
            MD.Label {
                visible: !!sharedDialog.comparison.createdAt
                text: visible ? qsTr("List from %1").arg(Qt.formatDateTime(sharedDialog.comparison.createdAt, Qt.DefaultLocaleShortDate)) : ""
            }
            MD.Label {
                visible: !!sharedDialog.comparison.games && sharedDialog.comparison.games.length === 0
                text: qsTr("No installed games match this list.")
            }
            ListView {
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(contentHeight, 280)
                clip: true
                model: sharedDialog.comparison.games ?? []
                delegate: RowLayout {
                    required property var modelData
                    width: ListView.view.width
                    ColumnLayout {
                        Layout.fillWidth: true
                        MD.Label {
                            Layout.fillWidth: true
                            text: modelData.title
                            textFormat: Text.PlainText
                            elide: Text.ElideRight
                        }
                        MD.Label {
                            visible: text.length > 0
                            text: modelData.detail
                            typescale: MD.Token.typescale.body_small
                        }
                    }
                    MD.Button {
                        text: qsTr("Suggest")
                        mdState.type: MD.Enum.BtText
                        onClicked: {
                            Core.social.suggestGame(sharedDialog.friendId, modelData.peerGameId, modelData.title, "")
                            sharedDialog.close()
                        }
                    }
                }
            }
        }

        Dialogs.FileDialog {
            id: openList
            title: qsTr("Open shared library list")
            nameFilters: [qsTr("Sprout library list (*.sprout-library)")]
            onAccepted: sharedDialog.compareFile(selectedFile)
        }
        Dialogs.FileDialog {
            id: saveList
            title: qsTr("Export my installed games")
            fileMode: Dialogs.FileDialog.SaveFile
            nameFilters: openList.nameFilters
            defaultSuffix: "sprout-library"
            onAccepted: sharedDialog.message = Core.exportLibrarySnapshot(selectedFile)
                ? qsTr("Library list saved.") : qsTr("Could not save the library list.")
        }
    }

    MD.Dialog {
        id: suggestDialog
        property string friendId: ""
        property string friendName: ""
        title: qsTr("Suggest a game to %1").arg(friendName)
        modal: true
        width: Math.min(440, root.width > 0 ? root.width - 48 : 440)

        function openFor(id, name) {
            friendId = id
            friendName = name
            open()
        }

        ColumnLayout {
            width: suggestDialog.width - suggestDialog.horizontalPadding * 2
            spacing: MD.Token.spacing.small

        MD.Label {
            Layout.fillWidth: true
            text: qsTr("Pick a game from your library. %1 will see it on their Friends page.")
                  .arg(suggestDialog.friendName)
            wrapMode: Text.WordWrap
            color: MD.Token.color.on_surface_variant
            typescale: MD.Token.typescale.body_medium
        }

        ListView {
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(contentHeight, 360)
            clip: true
            model: Core.library

            // Explicit row: QmlMaterial's ItemDelegate is a bare stub with no content
            // item, so its text never drew - the rows were clickable but blank.
            delegate: Rectangle {
                id: gameRow
                required property string gameId
                required property string title
                required property string coverUrl
                width: ListView.view.width
                height: 48
                radius: MD.Token.shape.corner.small
                color: rowHover.hovered ? MD.Token.color.surface_container_high : "transparent"

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: MD.Token.spacing.small
                    anchors.rightMargin: MD.Token.spacing.small
                    spacing: MD.Token.spacing.medium

                    Image {
                        Layout.preferredWidth: 64
                        Layout.preferredHeight: 30
                        source: gameRow.coverUrl
                        fillMode: Image.PreserveAspectCrop
                        asynchronous: true
                        visible: status === Image.Ready
                    }

                    MD.Label {
                        Layout.fillWidth: true
                        text: gameRow.title
                        elide: Text.ElideRight
                        typescale: MD.Token.typescale.body_large
                        color: MD.Token.color.on_surface
                    }
                }

                HoverHandler { id: rowHover }
                TapHandler {
                    onTapped: {
                        Core.suggestGameToFriend(suggestDialog.friendId, gameRow.gameId)
                        suggestDialog.close()
                    }
                }
            }
        }
        }
    }
}
