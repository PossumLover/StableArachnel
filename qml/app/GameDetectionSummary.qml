import QtQuick
import Qcm.Material as MD

MD.Label {
    id: summary
    required property var details

    readonly property string engine: [details.gameEngine, details.engineRuntime].filter(Boolean).join(" ")
    readonly property string platform: {
        if (details.windowsBits)
            return qsTr("Windows %1-bit").arg(details.windowsBits)
        if (details.elfBits)
            return qsTr("Linux %1-bit").arg(details.elfBits)
        return ""
    }
    readonly property string components: (details.multiplayerComponents ?? []).join(", ")

    text: {
        const game = [engine, platform].filter(Boolean).join(" · ")
        const libraries = components ? qsTr("Detected %1").arg(components) : ""
        return [game, libraries].filter(Boolean).join("\n")
    }
    typescale: MD.Token.typescale.body_small
    color: MD.Token.color.on_surface_variant
    wrapMode: Text.Wrap
}
