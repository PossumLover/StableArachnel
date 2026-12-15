pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import Qcm.Material as MD

MD.ComboBox {
    id: menu
    leftPadding: mirrored ? 36 : MD.Token.spacing.medium
    rightPadding: mirrored ? MD.Token.spacing.medium : 36
    TextMetrics {
        id: labelMetrics
        font: menu.contentItem.font
        text: menu.displayText
    }
    Layout.minimumWidth: Math.max(184, Math.ceil(labelMetrics.advanceWidth) + leftPadding + rightPadding + 8)
    Layout.preferredWidth: Layout.minimumWidth
    contentItem: MD.Label {
        text: menu.displayText
        typescale: MD.Token.typescale.body_large
        verticalAlignment: Text.AlignVCenter
        wrapMode: Text.NoWrap
        maximumLineCount: 1
        elide: Text.ElideRight
        color: menu.down || menu.hovered ? MD.Token.color.on_secondary_container : MD.Token.color.on_surface
    }
    background: Rectangle {
        implicitHeight: 48
        radius: height / 2
        color: menu.down || menu.hovered ? MD.Token.color.secondary_container : MD.Token.color.surface_container_high
        border.color: MD.Token.color.primary
        border.width: menu.visualFocus ? 2 : 0
    }
}
