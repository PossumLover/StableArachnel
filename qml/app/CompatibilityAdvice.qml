import QtQuick
import QtQuick.Layouts
import Qcm.Material as MD

ColumnLayout {
    id: advice
    required property var details
    required property var results
    signal resultChangedByUser(string key, string result)
    signal applyMode(string mode)

    readonly property string current: details.compatibilityMode || "original"
    readonly property bool automatic: !!details.automaticMode
    readonly property string suggestion: details.automaticTarget || ""
    readonly property bool canRecord: !!details.playtestKey && details.automaticReason !== "single"
        && (!automatic || suggestion === current || !!recorded) && ["uc-online2", "online-fix", "original"].includes(current)
    readonly property string recorded: results[details.playtestKey] || ""
    readonly property string observation: {
        if (details.compatibilityReport === "joined")
            return qsTr("UC-ONLINE2 on Windows (rc.2) · %1").arg(qsTr("Joined a lobby.") + " " + qsTr("Steam overlay unconfirmed."))
        if (details.compatibilityReport === "servers")
            return qsTr("UC-ONLINE2 on Windows (rc.2) · %1").arg(qsTr("Servers appeared. Joining unconfirmed.") + " " + qsTr("Steam overlay worked."))
        if (details.compatibilityReport === "flock-around")
            return qsTr("UC-ONLINE2 v1.20.26.1 · Private multiplayer worked on Windows and Linux (Proton).")
        return ""
    }
    function label(mode) {
        if (mode === "offline") return qsTranslate("GameSettingsSheet", "Offline Mode")
        if (mode === "online-fix") return qsTranslate("GameSettingsSheet", "Online Fix")
        if (mode === "uc-online2") return "UC-ONLINE2"
        return qsTranslate("GameSettingsSheet", "Original files")
    }
    readonly property string reason: {
        switch (details.automaticReason) {
        case "personal": return qsTr("Worked in your multiplayer test")
        case "single": return qsTr("This game is listed as single-player only.")
        case "keep": return qsTr("Keeping your offline profile until catalog data is available.")
        case "package": return qsTr("Installed package detected. Multiplayer unverified.")
        case "api": return qsTr("Steam API detected. Multiplayer unverified.")
        case "fallback": return qsTr("No suitable alternative was detected.")
        case "exhausted": return qsTr("All available modes were marked as failed. Select a mode manually or reset a test result.")
        default: return ""
        }
    }
    spacing: MD.Token.spacing.small
    MD.Label {
        Layout.fillWidth: true
        objectName: "modeStatus"
        visible: advice.automatic || (!!advice.details.preservingPlayedMode && advice.current !== advice.suggestion)
        text: !advice.automatic
            ? qsTr("Keeping %1 because you played before. Switching modes can change which saves you see.").arg(advice.label(advice.current))
            : advice.current === advice.suggestion ? qsTr("Active mode · %1").arg(advice.label(advice.current))
            : qsTr("Active · %1   /   Next launch · %2").arg(advice.label(advice.current)).arg(advice.label(advice.suggestion))
        typescale: MD.Token.typescale.title_small
        color: MD.Token.color.primary
        wrapMode: Text.Wrap
    }
    MD.Label {
        Layout.fillWidth: true
        visible: text.length > 0
        text: [advice.automatic || advice.suggestion !== advice.current || advice.details.automaticReason === "personal" ? advice.reason : "",
               advice.observation].filter(Boolean).join("\n")
        wrapMode: Text.Wrap
        typescale: MD.Token.typescale.body_small
        color: MD.Token.color.on_surface_variant
    }
    MD.Button {
        objectName: "applySuggestion"
        visible: !advice.automatic && !!advice.suggestion && advice.suggestion !== advice.current
        text: qsTr("Use %1").arg(advice.label(advice.suggestion))
        mdState.type: MD.Enum.BtText
        onClicked: advice.applyMode(advice.suggestion)
    }
    RowLayout {
        Layout.fillWidth: true
        visible: advice.canRecord
        MD.Label {
            Layout.fillWidth: true
            text: qsTr("My multiplayer test")
            wrapMode: Text.Wrap
            typescale: MD.Token.typescale.body_medium
        }
        MD.ComboBox {
            objectName: "playtestResult"
            Accessible.name: qsTr("My multiplayer test")
            model: [qsTr("Untested"), qsTr("Worked"), qsTr("Failed")]
            function selected() { return advice.recorded === "worked" ? 1 : advice.recorded === "failed" ? 2 : 0 }
            currentIndex: selected()
            onActivated: function(index) {
                if (advice.canRecord && index >= 0 && index < 3)
                    advice.resultChangedByUser(advice.details.playtestKey, ["", "worked", "failed"][index])
                currentIndex = Qt.binding(selected)
            }
        }
    }
}
