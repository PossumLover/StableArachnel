import QtQuick
import QtQuick.Layouts
import Qcm.Material as MD

ColumnLayout {
    id: panel
    required property string mode
    required property string issue
    readonly property bool installed: mode.startsWith("refix")
    property bool expanded: false
    signal releasesRequested()
    signal refreshRequested()
    spacing: MD.Token.spacing.small

    MD.Button {
        visible: !panel.installed
        mdState.type: MD.Enum.BtText
        text: panel.expanded ? qsTr("Hide ReFix setup") : qsTr("Set up ReFix")
        onClicked: panel.expanded = !panel.expanded
    }

    MD.Label {
        Layout.fillWidth: true
        visible: panel.installed || panel.expanded
        wrapMode: Text.WordWrap
        typescale: MD.Token.typescale.body_small
        color: panel.issue ? MD.Token.color.error : MD.Token.color.on_surface_variant
        text: {
            if (panel.installed)
                return (panel.issue ? panel.issue + "\\n" : "")
                    + qsTr("ReFix manages its own files. Updates are paused. Use its uninstaller to restore the game, then check again.")
            if (panel.mode !== "original")
                return qsTr("Select Original files before installing ReFix.")
            return qsTr("Close the game. Use the official ReFix installer for LAN or Mixed, then check again. Use the same versions as your friends.")
        }
    }

    RowLayout {
        visible: panel.installed || (panel.expanded && panel.mode === "original")
        MD.Button {
            text: qsTr("ReFix releases")
            mdState.type: MD.Enum.BtText
            onClicked: panel.releasesRequested()
        }
        MD.Button {
            text: qsTr("Check again")
            mdState.type: MD.Enum.BtText
            onClicked: panel.refreshRequested()
        }
    }
}
