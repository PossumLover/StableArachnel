import QtQuick
import QtQuick.Layouts
import Arachnel.Core 1.0
import Qcm.Material as MD

MD.Pane {
    id: root
    required property string gameId
    property bool active: true
    property int revision: 0
    property bool expanded: false
    property int filterIndex: 0
    property bool showLocations: false
    readonly property bool progressKnown: info.localFileFound ?? false
    onProgressKnownChanged: { if (!progressKnown) filterIndex = 0 }
    property string search: ""
    readonly property var visibleRows: rows.filter(row => !row.hidden)
    readonly property int hiddenCount: rows.length - visibleRows.length
    readonly property bool searchable: visibleRows.length > 5
    readonly property var filteredRows: !searchable ? visibleRows : visibleRows.filter(row =>
        (filterIndex === 0 || (filterIndex === 1 ? row.unlocked : !row.unlocked))
        && (row.title + " " + row.description).toLocaleLowerCase().includes(search.trim().toLocaleLowerCase()))
    readonly property var info: {
        root.revision
        return LibraryFacade.gameAchievements(root.gameId)
    }
    readonly property var rows: root.info.rows ?? []
    padding: MD.Token.spacing.large
    radius: MD.Token.shape.corner.large
    backgroundColor: MD.Token.color.surface_container

    function refresh(force) {
        if (root.active && root.gameId.length)
            LibraryFacade.refreshGameAchievements(root.gameId, !!force)
    }
    onGameIdChanged: {
        expanded = false
        showLocations = false
        filterIndex = 0
        search = ""
        refresh(false)
    }
    onActiveChanged: refresh(false)
    Component.onCompleted: refresh(false)
    Connections {
        target: LibraryFacade
        function onGameAchievementsChanged(gameId) {
            if (gameId === root.gameId)
                root.revision++
        }
    }

    contentItem: ColumnLayout {
        spacing: MD.Token.spacing.medium
        RowLayout {
            Layout.fillWidth: true
            MD.Label {
                Layout.fillWidth: true
                text: qsTr("Achievements")
                typescale: MD.Token.typescale.title_medium
            }
            MD.Label {
                visible: root.rows.length > 0
                objectName: "achievementProgress"
                text: root.progressKnown ? qsTr("%1/%2 unlocked").arg(root.info.unlocked ?? 0).arg(root.info.total ?? 0)
                                         : qsTr("%n achievement(s)", "", root.rows.length)
                typescale: MD.Token.typescale.body_medium
            }
            MD.Button {
                objectName: "refreshAchievements"
                text: qsTr("Refresh")
                mdState.type: MD.Enum.BtText
                enabled: !(root.info.loading ?? false)
                onClicked: root.refresh(true)
            }
        }
        MD.LinearIndicator {
            objectName: "achievementProgressBar"
            Layout.fillWidth: true
            visible: root.progressKnown && root.rows.length > 0
            indeterminate: false
            value: (root.info.unlocked ?? 0) / Math.max(1, root.rows.length)
        }
        RowLayout {
            Layout.fillWidth: true
            visible: !root.rows.length || !!root.info.error
            MD.BusyIndicator {
                visible: running
                running: !!root.info.loading && !root.rows.length
                indicatorSize: 20
                Layout.preferredWidth: indicatorSize
                Layout.preferredHeight: indicatorSize
            }
            MD.Label {
                objectName: "achievementStatus"
                Layout.fillWidth: true
                text: root.info.error || (root.info.loading ? qsTr("Loading achievements...")
                                                             : qsTr("No achievement details available for this game."))
                typescale: MD.Token.typescale.body_small
                color: MD.Token.color.on_surface_variant
                wrapMode: Text.WordWrap
            }
        }
        RowLayout {
            Layout.fillWidth: true
            visible: !root.progressKnown && (root.rows.length > 0 || (root.info.checkedPaths ?? []).length > 0)
            MD.Label {
                Layout.fillWidth: true
                text: qsTr("No supported achievement save was found.")
                typescale: MD.Token.typescale.body_small
                color: MD.Token.color.on_surface_variant
                wrapMode: Text.WordWrap
            }
            MD.Button {
                visible: (root.info.checkedPaths ?? []).length > 0
                text: root.showLocations ? qsTr("Hide locations") : qsTr("Show locations checked")
                mdState.type: MD.Enum.BtText
                onClicked: root.showLocations = !root.showLocations
            }
        }
        MD.Label {
            Layout.fillWidth: true
            visible: root.showLocations && !root.progressKnown
            text: (root.info.checkedPaths ?? []).join("\n")
            textFormat: Text.PlainText
            wrapMode: Text.WrapAnywhere
            typescale: MD.Token.typescale.body_small
        }
        RowLayout {
            Layout.fillWidth: true
            visible: root.searchable
            AppTextField {
                objectName: "achievementSearch"
                Layout.fillWidth: true
                placeholderText: qsTr("Search achievements")
                text: root.search
                onTextEdited: root.search = text
            }
            MD.ComboBox {
                objectName: "achievementFilter"
                visible: root.progressKnown
                Layout.preferredWidth: 150
                model: [qsTr("All"), qsTr("Unlocked"), qsTr("Locked")]
                currentIndex: root.filterIndex
                onActivated: root.filterIndex = currentIndex
                Accessible.name: qsTr("Filter achievements")
            }
        }
        MD.Label {
            Layout.fillWidth: true
            visible: root.visibleRows.length > 0 && root.filteredRows.length === 0
            text: qsTr("No achievements match your search or filter.")
            typescale: MD.Token.typescale.body_small
            color: MD.Token.color.on_surface_variant
        }
        Repeater {
            model: root.expanded ? root.filteredRows : root.filteredRows.slice(0, 5)
            delegate: RowLayout {
                required property var modelData
                objectName: "achievement-" + modelData.name
                Layout.fillWidth: true
                spacing: MD.Token.spacing.medium
                Rectangle {
                    Layout.preferredWidth: 48
                    Layout.preferredHeight: 48
                    radius: MD.Token.shape.corner.small
                    color: achievementIcon.status === Image.Ready ? "transparent" : MD.Token.color.surface_container_high
                    MD.Icon {
                        anchors.centerIn: parent
                        visible: achievementIcon.status !== Image.Ready
                        name: MD.Token.icon.emoji_events
                        color: MD.Token.color.on_surface_variant
                    }
                    Image {
                        id: achievementIcon
                        anchors.fill: parent
                        source: modelData.icon
                        asynchronous: true
                        fillMode: Image.PreserveAspectFit
                        opacity: root.progressKnown && !modelData.unlocked ? 0.6 : 1
                    }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: MD.Token.spacing.extra_small
                    MD.Label {
                        Layout.fillWidth: true
                        text: modelData.title
                        typescale: MD.Token.typescale.title_small
                        wrapMode: Text.WordWrap
                    }
                    MD.Label {
                        Layout.fillWidth: true
                        visible: text.length > 0
                        text: modelData.description
                        typescale: MD.Token.typescale.body_small
                        color: MD.Token.color.on_surface_variant
                        wrapMode: Text.WordWrap
                    }
                }
                MD.Label {
                    visible: modelData.unlocked || root.progressKnown
                    text: modelData.unlocked
                        ? ((modelData.unlockedAt ?? 0) > 0
                            ? qsTr("Unlocked %1").arg(Qt.formatDateTime(new Date(modelData.unlockedAt), Qt.DefaultLocaleShortDate))
                            : qsTr("Unlocked"))
                        : qsTr("Locked")
                    typescale: MD.Token.typescale.label_medium
                    color: modelData.unlocked ? MD.Token.color.primary : MD.Token.color.on_surface_variant
                }
            }
        }
        MD.Button {
            objectName: "expandAchievements"
            Layout.alignment: Qt.AlignHCenter
            visible: root.filteredRows.length > 5
            text: root.expanded ? qsTr("Show less") : qsTr("Show all (%1)").arg(root.filteredRows.length)
            mdState.type: MD.Enum.BtText
            onClicked: root.expanded = !root.expanded
        }
        RowLayout {
            Layout.alignment: Qt.AlignLeft
            visible: root.hiddenCount > 0 && (!root.searchable || root.filterIndex !== 1)
            spacing: MD.Token.spacing.small
            MD.Icon {
                name: MD.Token.icon.lock
                size: 16
                color: MD.Token.color.on_surface_variant
            }
            MD.Label {
                objectName: "hiddenAchievements"
                text: qsTr("%n hidden achievement(s)", "", root.hiddenCount)
                typescale: MD.Token.typescale.body_small
                color: MD.Token.color.on_surface_variant
            }
        }
    }
}
