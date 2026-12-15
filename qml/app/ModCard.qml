import QtQuick
import Qcm.Material as MD

Rectangle {
    readonly property int inset: MD.Token.spacing.medium
    property bool highlighted: false
    radius: MD.Token.shape.corner.large
    color: highlighted ? MD.Token.color.primary_container : MD.Token.color.surface_container_low
}
