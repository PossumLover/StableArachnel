import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Qcm.Material as MD

Flickable {
    id: root
    default property alias fields: form.data
    clip: true
    boundsBehavior: Flickable.StopAtBounds
    contentWidth: width
    contentHeight: form.implicitHeight + 16
    ScrollBar.vertical: MD.ScrollBar {}
    readonly property ColumnLayout layout: ColumnLayout {
        id: form
        parent: root.contentItem
        y: 8
        width: parent.width - 16
        spacing: MD.Token.spacing.small
    }

    // Keep tabbing through provider options and results usable on short windows.
    Connections {
        target: root.Window.window
        enabled: root.visible && root.activeFocus
        function onActiveFocusItemChanged() {
            const field = root.Window.window?.activeFocusItem
            if (!field || !field.activeFocus || field === root)
                return
            const y = field.mapToItem(root.contentItem, 0, 0).y
            if (y < root.contentY)
                root.contentY = Math.max(0, y - 8)
            else if (y + field.height > root.contentY + root.height)
                root.contentY = y + field.height + 8 - root.height
        }
    }
}
