import QtQuick
import QtQuick.Layouts
import QtCore

import Arachnel.Core 1.0
import Qcm.Material as MD

// Launcher v2 navigation: an expressive expanded rail. Brand at the top, a search pill that jumps
// straight into the catalog, destinations with a pill that springs in, and settings at the
// bottom. It folds to an icon rail on narrow windows or when the user collapses it.
Rectangle {
    id: root

    property int currentIndex: 0
    property var model: []
    property int downloadBadge: 0
    property bool narrowWindow: false
    property bool showRunningGame: false

    signal activated(int index)
    signal settingsRequested()
    signal searchRequested()

    Settings {
        id: prefs
        category: "navDrawer"
        property bool collapsed: false
    }

    readonly property bool expanded: !prefs.collapsed && !narrowWindow

    color: MD.Token.color.surface_container_low
    readonly property int expandedWidth: 256
    readonly property int railWidth: 88
    implicitWidth: expanded ? expandedWidth : railWidth
    Behavior on implicitWidth {
        NumberAnimation { duration: AppMotion.scaled(420); easing: AppMotion.emphasized }
    }
    clip: true

    component FocusRing: MD.FocusIndicator {
        corners: MD.Util.corners(MD.Token.shape.corner.full)
        active: parent.activeFocus
        outerColor: MD.Token.color.primary
        innerColor: MD.Token.color.on_primary
        inset: true
    }

    ColumnLayout {
        // Lay out each mode at its final width while the drawer reveals it.
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        anchors.left: parent.left
        width: (root.expanded ? root.expandedWidth : root.railWidth) - 2 * anchors.leftMargin
        anchors.topMargin: MD.Token.spacing.medium
        anchors.bottomMargin: MD.Token.spacing.medium
        anchors.leftMargin: 12
        spacing: 4

        // ---------- Brand ----------
        RowLayout {
            Layout.fillWidth: true
            Layout.preferredHeight: 56
            spacing: MD.Token.spacing.medium

            Image {
                Layout.preferredWidth: 52
                Layout.preferredHeight: 52
                Layout.leftMargin: 6
                source: "qrc:/art/emblem-small.png"
                sourceSize: Qt.size(128, 128)
                smooth: true
                mipmap: true

                TapHandler { onTapped: root.activated(0) }
                HoverHandler { cursorShape: Qt.PointingHandCursor }
            }

            MD.Label {
                Layout.fillWidth: true
                visible: root.expanded
                opacity: root.expanded ? 1 : 0
                wrapMode: Text.NoWrap
                text: Qt.application.displayName.length ? Qt.application.displayName : "Sprout"
                typescale: MD.Token.typescale.title_large
                font.weight: Font.Bold
                Behavior on opacity { NumberAnimation { duration: AppMotion.short } }
            }

            MD.IconButton {
                visible: root.expanded
                mdState.type: MD.Enum.IBtStandard
                icon.name: MD.Token.icon.menu_open
                Accessible.name: qsTr("Collapse")
                onClicked: prefs.collapsed = true
            }
        }

        MD.IconButton {
            visible: !root.expanded && !root.narrowWindow
            Layout.alignment: Qt.AlignHCenter
            mdState.type: MD.Enum.IBtStandard
            icon.name: MD.Token.icon.menu
            Accessible.name: qsTr("Expand")
            onClicked: prefs.collapsed = false
        }

        // ---------- Search pill ----------
        Rectangle {
            id: searchPill
            activeFocusOnTab: true
            Accessible.role: Accessible.Button
            Accessible.name: qsTr("Search games")
            Keys.onReturnPressed: root.searchRequested()
            Keys.onEnterPressed: root.searchRequested()
            Keys.onSpacePressed: root.searchRequested()
            FocusRing {}
            Layout.fillWidth: true
            Layout.topMargin: MD.Token.spacing.small
            Layout.bottomMargin: MD.Token.spacing.small
            Layout.preferredHeight: 56
            radius: searchTap.pressed ? 16 : 28
            color: searchHover.hovered ? MD.Token.color.surface_container_highest
                                       : MD.Token.color.surface_container_high
            Behavior on radius { NumberAnimation { duration: AppMotion.medium; easing.type: Easing.OutBack } }
            Behavior on color { ColorAnimation { duration: AppMotion.short } }

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: root.expanded ? 18 : 0
                spacing: MD.Token.spacing.medium

                MD.Icon {
                    Layout.alignment: root.expanded ? Qt.AlignVCenter : Qt.AlignCenter
                    Layout.fillWidth: !root.expanded
                    horizontalAlignment: Text.AlignHCenter
                    name: MD.Token.icon.search
                    size: 24
                    color: MD.Token.color.on_surface_variant
                }
                MD.Label {
                    Layout.fillWidth: true
                    visible: root.expanded
                    wrapMode: Text.NoWrap
                    text: qsTr("Search games")
                    typescale: MD.Token.typescale.body_large
                    color: MD.Token.color.on_surface_variant
                    elide: Text.ElideRight
                }
                MD.Label {
                    visible: root.expanded
                    Layout.rightMargin: 16
                    text: "Ctrl K"
                    typescale: MD.Token.typescale.label_medium
                    color: MD.Token.color.outline
                }
            }

            HoverHandler { id: searchHover; cursorShape: Qt.PointingHandCursor }
            TapHandler { id: searchTap; onTapped: root.searchRequested() }
        }

        // ---------- Destinations ----------
        ListView {
            id: destinations
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            spacing: MD.Token.spacing.extra_small
            keyNavigationEnabled: false
            model: root.model

            delegate: Item {
                id: entry
                required property int index
                required property var modelData
                readonly property bool selected: index === root.currentIndex
                readonly property bool hovered: entryHover.hovered

                width: destinations.width
                height: root.expanded ? 56 : 64
                activeFocusOnTab: true
                Keys.onReturnPressed: root.activated(index)
                Keys.onEnterPressed: root.activated(index)
                Keys.onSpacePressed: root.activated(index)
                onActiveFocusChanged: {
                    if (activeFocus)
                        destinations.positionViewAtIndex(index, ListView.Contain)
                }
                FocusRing {}

                Accessible.role: Accessible.Button
                Accessible.name: modelData.name

                // Expanded: full-width pill growing from the left. Collapsed: a 56 x 32 pill under
                // the icon, like the rail.
                Rectangle {
                    id: pill
                    y: root.expanded ? (parent.height - height) / 2 : 6
                    x: root.expanded ? 0 : (parent.width - width) / 2
                    height: root.expanded ? 56 : 32
                    width: root.expanded
                           ? (entry.selected ? parent.width : (entry.hovered ? parent.width : parent.width * 0.4))
                           : (entry.selected ? 56 : (entry.hovered ? 48 : 32))
                    radius: height / 2
                    color: entry.selected ? MD.Token.color.secondary_container
                         : MD.Util.transparent(MD.Token.color.on_surface, entry.hovered ? 0.08 : 0)
                    scale: entryTap.pressed ? 0.96 : 1

                    Behavior on width {
                        enabled: root.width === (root.expanded ? root.expandedWidth : root.railWidth)
                        NumberAnimation { duration: AppMotion.scaled(420); easing.type: Easing.OutBack; easing.overshoot: 1.4 }
                    }
                    Behavior on color { ColorAnimation { duration: AppMotion.short } }
                    Behavior on scale { NumberAnimation { duration: AppMotion.fast } }
                }

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: root.expanded ? 18 : 0
                    anchors.rightMargin: root.expanded ? 16 : 0
                    spacing: MD.Token.spacing.medium
                    visible: root.expanded

                    MD.Icon {
                        name: entry.modelData.icon
                        fill: entry.selected
                        size: 24
                        color: entry.selected ? MD.Token.color.on_secondary_container
                                              : MD.Token.color.on_surface_variant
                    }
                    MD.Label {
                        Layout.fillWidth: true
                        wrapMode: Text.NoWrap
                        text: entry.modelData.name
                        typescale: MD.Token.typescale.label_large
                        font.pixelSize: 15
                        font.weight: entry.selected ? Font.Bold : Font.Medium
                        color: entry.selected ? MD.Token.color.on_secondary_container
                                              : MD.Token.color.on_surface_variant
                    }
                    Rectangle {
                        visible: entry.index === 5 && root.downloadBadge > 0
                        Layout.preferredHeight: 22
                        Layout.preferredWidth: Math.max(22, badgeText.implicitWidth + 12)
                        radius: 11
                        color: MD.Token.color.primary
                        MD.Label {
                            id: badgeText
                            anchors.centerIn: parent
                            text: root.downloadBadge
                            typescale: MD.Token.typescale.label_medium
                            color: MD.Token.color.on_primary
                        }
                    }
                }

                // Collapsed layout: the icon centred in the pill, a short label under it.
                MD.Icon {
                    anchors.centerIn: pill
                    visible: !root.expanded
                    name: entry.modelData.icon
                    fill: entry.selected
                    size: 24
                    color: entry.selected ? MD.Token.color.on_secondary_container
                                          : MD.Token.color.on_surface_variant
                }
                Item {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: pill.bottom
                    anchors.topMargin: 4
                    height: collapsedLabel.implicitHeight
                    visible: !root.expanded

                    MD.Label {
                        id: collapsedLabel
                        anchors.horizontalCenter: parent.horizontalCenter
                        text: entry.modelData.name
                        typescale: MD.Token.typescale.label_small
                        color: entry.selected ? MD.Token.color.on_surface : MD.Token.color.on_surface_variant
                        width: 76
                        horizontalAlignment: Text.AlignHCenter
                        elide: Text.ElideRight
                    }
                }

                HoverHandler { id: entryHover; cursorShape: Qt.PointingHandCursor }
                TapHandler { id: entryTap; onTapped: root.activated(entry.index) }

                MD.ToolTip {
                    visible: !root.expanded && entry.hovered
                    text: entry.modelData.name
                }
            }
        }

        RunningGameBar {
            Layout.fillWidth: true
            visible: root.showRunningGame
            compact: !root.expanded
            title: LibraryFacade.runningGameTitle
            coverUrl: LibraryFacade.runningGameCoverUrl
        }

        // ---------- Settings ----------
        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: 56
            activeFocusOnTab: true
            Accessible.role: Accessible.Button
            Accessible.name: qsTr("Settings")
            Keys.onReturnPressed: root.settingsRequested()
            Keys.onEnterPressed: root.settingsRequested()
            Keys.onSpacePressed: root.settingsRequested()
            FocusRing {}

            readonly property bool selected: root.currentIndex === 6

            Rectangle {
                anchors.fill: parent
                radius: 28
                color: parent.selected ? MD.Token.color.secondary_container
                     : MD.Util.transparent(MD.Token.color.on_surface, settingsHover.hovered ? 0.08 : 0)
                Behavior on color { ColorAnimation { duration: AppMotion.short } }
            }

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: root.expanded ? 18 : 0
                spacing: MD.Token.spacing.medium

                MD.Icon {
                    Layout.fillWidth: !root.expanded
                    horizontalAlignment: Text.AlignHCenter
                    name: MD.Token.icon.settings
                    size: 24
                    color: MD.Token.color.on_surface_variant
                    rotation: settingsHover.hovered ? 60 : 0
                    Behavior on rotation { NumberAnimation { duration: AppMotion.scaled(500); easing.type: Easing.OutBack } }
                }
                MD.Label {
                    Layout.fillWidth: true
                    visible: root.expanded
                    text: qsTr("Settings")
                    typescale: MD.Token.typescale.label_large
                    font.pixelSize: 15
                    color: MD.Token.color.on_surface_variant
                }
            }

            HoverHandler { id: settingsHover; cursorShape: Qt.PointingHandCursor }
            TapHandler { onTapped: root.settingsRequested() }
        }
    }
}
