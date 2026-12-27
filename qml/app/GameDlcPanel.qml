import QtQuick
import QtQuick.Layouts
import QtQuick.Controls
import Arachnel.Core 1.0
import Qcm.Material as MD

ColumnLayout {
    id: root

    required property string gameId
    required property string gameTitle
    required property bool busy
    required property bool blocked
    required property int revision
    property alias expanded: disclosure.checked
    property var rows: []
    property var selected: []
    property bool loading: false
    property bool timedOut: false
    property bool failed: false
    readonly property bool canEdit: !busy && !blocked && !loading && !timedOut
    readonly property int installedCount: rows.filter(a => a.installed).length
    readonly property int requestedCount: rows.filter(a => a.requested).length
    readonly property var matches: {
        const query = search.text.trim().toLowerCase()
        return rows.filter(a => !query || a.title.toLowerCase().includes(query) || a.id.includes(query))
    }

    spacing: MD.Token.spacing.small

    function refresh() {
        if (!expanded || !gameId)
            return
        const list = InstallFacade.gameDlc(gameId)
        rows = list
        selected = selected.filter(id => list.some(a => a.id === id && a.available && !a.installed && !a.requested))
    }

    function load() {
        timedOut = false
        loading = true
        timeout.restart()
        if (CatalogFacade.ensureCatalogAddons(gameId))
            ready()
        else
            refresh()
    }

    function ready() {
        if (!loading && !timedOut)
            return
        timeout.stop()
        loading = false
        timedOut = false
        refresh()
    }

    function toggle(id) {
        selected = selected.includes(id) ? selected.filter(item => item !== id) : selected.concat([id])
        failed = false
    }

    onGameIdChanged: expanded = false
    onExpandedChanged: {
        selected = []
        search.text = ""
        failed = false
        if (expanded)
            load()
        else {
            timeout.stop()
            loading = false
            timedOut = false
            rows = []
        }
    }
    onRevisionChanged: if (expanded) Qt.callLater(root.refresh)

    Timer {
        id: timeout
        interval: 20000
        onTriggered: {
            root.loading = false
            root.timedOut = true
        }
    }
    Connections {
        target: CatalogFacade
        enabled: root.expanded
        function onCatalogAddonsReady(id) {
            if (id === root.gameId)
                root.ready()
        }
        function onCatalogLoadingChanged() {
            if (!CatalogFacade.catalogLoading)
                root.load()
        }
    }

    MD.Button {
        id: disclosure
        objectName: "manageDlc"
        checkable: true
        icon.name: checked ? MD.Token.icon.expand_less : MD.Token.icon.extension
        mdState.type: MD.Enum.BtFilledTonal
        text: qsTr("Manage DLC")
    }

    ColumnLayout {
        visible: root.expanded
        Layout.fillWidth: true
        spacing: MD.Token.spacing.small

        MD.Label {
            Layout.fillWidth: true
            typescale: MD.Token.typescale.title_small
            wrapMode: Text.Wrap
            text: {
                if (root.loading) return qsTr("Loading DLC…")
                if (root.timedOut) return qsTr("The DLC catalog took too long to respond.")
                if (!root.rows.length) return qsTr("No DLC information available.")
                if (root.requestedCount)
                    return qsTr("%1 previously selected · %2 in current download")
                        .arg(root.installedCount).arg(root.requestedCount)
                return qsTr("%1 previously selected · %2 listed").arg(root.installedCount).arg(root.rows.length)
            }
        }
        MD.Button {
            visible: root.timedOut || (!root.loading && !root.rows.length)
            mdState.type: MD.Enum.BtText
            text: qsTr("Retry")
            onClicked: root.load()
        }
        MD.Label {
            visible: root.rows.length > 0
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            typescale: MD.Token.typescale.body_small
            color: MD.Token.color.on_surface_variant
            text: root.busy ? qsTr("Wait for the game or current task to finish before adding DLC.")
                  : root.blocked ? qsTr("DLC changes are unavailable for this installation.")
                  : qsTr("Choose DLC you own. Adding DLC also updates the game and keeps existing packs. Packs may be bundled together.")
        }
        MD.Label {
            visible: root.installedCount > 0 && !root.busy && !root.blocked
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            typescale: MD.Token.typescale.body_small
            color: MD.Token.color.on_surface_variant
            text: qsTr("Selections can survive a failed download. Use Verify files to retry missing content.")
        }
        LauncherSearchField {
            id: search
            objectName: "dlcSearch"
            Layout.fillWidth: true
            visible: root.rows.length > 0
            placeholderText: qsTr("Search DLC by name or Steam ID")
        }
        MD.Label {
            visible: root.rows.length > 0 && !root.matches.length
            text: qsTr("No matching DLC")
        }
        ListView {
            id: list
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(count, 5) * 68
            visible: count > 0
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            model: root.matches
            ScrollBar.vertical: ScrollBar {}
            delegate: RowLayout {
                id: row
                required property var modelData
                width: list.width - 12
                height: 68
                readonly property string appId: modelData.id.slice(6)
                readonly property string title: {
                    const name = modelData.title || qsTr("DLC %1").arg(appId)
                    const prefix = root.gameTitle + " - "
                    return name.startsWith(prefix) ? name.slice(prefix.length) : name
                }
                readonly property bool locked: modelData.installed || modelData.requested || !modelData.available
                MD.CheckBox {
                    objectName: "dlc-" + row.appId
                    Accessible.name: row.title
                    enabled: root.canEdit && !row.locked
                    checked: row.modelData.installed || row.modelData.requested || root.selected.includes(row.modelData.id)
                    onToggled: root.toggle(row.modelData.id)
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    spacing: 0
                    TapHandler {
                        enabled: root.canEdit && !row.locked
                        onTapped: root.toggle(row.modelData.id)
                    }
                    MD.Label {
                        Layout.fillWidth: true
                        textFormat: Text.PlainText
                        text: row.title
                        typescale: MD.Token.typescale.body_large
                        elide: Text.ElideRight
                    }
                    MD.Label {
                        Layout.fillWidth: true
                        typescale: MD.Token.typescale.body_small
                        color: MD.Token.color.on_surface_variant
                        elide: Text.ElideRight
                        text: {
                            const a = row.modelData
                            const status = a.requested ? qsTr("In current download")
                                         : a.installed ? qsTr("Previously selected")
                                         : a.available ? qsTr("Available") : qsTr("Unavailable")
                            return status + " · " + row.appId
                        }
                    }
                }
                MD.IconButton {
                    icon.name: MD.Token.icon.open_in_new
                    Accessible.name: qsTr("View %1 on Steam").arg(row.title)
                    MD.ToolTip { visible: parent.hovered; text: parent.Accessible.name }
                    onClicked: Core.openExternalUrl("https://store.steampowered.com/app/" + row.appId + "/")
                }
            }
        }
        MD.Button {
            objectName: "installDlc"
            visible: root.rows.length > 0
            enabled: root.canEdit && root.selected.length > 0
            icon.name: MD.Token.icon.download
            text: qsTr("Add selected DLC (%1)").arg(root.selected.length)
            onClicked: {
                root.failed = !InstallFacade.installGameDlc(root.gameId, root.selected)
                if (!root.failed) {
                    root.selected = []
                    root.refresh()
                }
            }
        }
        MD.Label {
            visible: root.failed
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: qsTr("Couldn’t start the download. Check the game and DLC availability.")
            color: MD.Token.color.error
        }
    }
}
