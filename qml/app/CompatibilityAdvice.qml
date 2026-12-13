import QtQuick
import QtQuick.Layouts
import Qcm.Material as MD

ColumnLayout {
    id: advice
    required property var details
    required property string gameId
    required property string platform
    required property var results
    signal resultChangedByUser(string key, string result)
    signal applyMode(string mode)

    readonly property string appId: {
        const id = String(details.steamAppId || gameId.replace(/^steam-(\d+)$/, "$1"))
        return /^[1-9]\d*$/.test(id) && (details.steamAppId || gameId.startsWith("steam-")) ? id : ""
    }
    readonly property string current: details.compatibilityMode || "original"
    readonly property bool eligible: !!appId && !!details.windowsExecutable && !details.installUnavailable
                                     && !current.startsWith("refix") && current !== "offline"
    readonly property string key: platform + "/" + appId + "/"
    readonly property bool canRecord: eligible && ["uc-online2", "online-fix", "original"].includes(current)
    readonly property string recorded: results[key + current] || ""
    readonly property bool canUseUc: current === "uc-online2" || (details.steamApiPaths || []).length === 1
    readonly property bool canUseFix: current === "online-fix" || !!details.onlineFixCanToggle

    // Windows playtests on rc.2. Keep joining, browsing and overlay outcomes independent.
    readonly property var reports: ({
        "1203620": { mode: "uc-online2", discovery: true, joined: null, overlay: true },
        "3883570": { mode: "uc-online2", discovery: null, joined: true, overlay: null }
    })
    readonly property var report: eligible && platform === "windows" && details.windowsBits === 64
                                  ? reports[appId] : undefined
    readonly property string observation: {
        if (!report)
            return ""
        const notes = []
        if (report.joined) notes.push(qsTr("Joined a lobby."))
        else if (report.discovery) notes.push(qsTr("Servers appeared. Joining unconfirmed."))
        notes.push(report.overlay ? qsTr("Steam overlay worked.") : qsTr("Steam overlay unconfirmed."))
        return qsTr("UC-ONLINE2 on Windows (rc.2) · %1").arg(notes.join(" "))
    }

    function usable(mode) {
        if (results[key + mode] === "failed")
            return false
        if (mode === "uc-online2") return canUseUc
        if (mode === "online-fix") return canUseFix
        return mode === "original"
    }
    readonly property string personal: {
        if (!eligible) return ""
        for (const mode of [current, "original", "uc-online2", "online-fix"]) {
            if (results[key + mode] === "worked" && usable(mode))
                return mode
        }
        return ""
    }
    readonly property string suggestion: {
        if (!eligible) return ""
        if (personal) return personal
        if (report && usable(report.mode)) return report.mode
        if (usable("online-fix")) return "online-fix"
        if (usable("uc-online2")) return "uc-online2"
        return ""
    }
    readonly property string modeName: suggestion === "original" ? qsTranslate("GameSettingsSheet", "Original files")
        : suggestion === "online-fix" ? qsTranslate("GameSettingsSheet", "Online Fix") : "UC-ONLINE2"
    readonly property string reason: {
        if (!suggestion) return ""
        if (personal) return qsTr("Worked in your multiplayer test")
        if (report && report.mode === suggestion) return ""
        return suggestion === "online-fix" ? qsTr("Installed package detected. Multiplayer unverified.")
                                            : qsTr("Steam API detected. Multiplayer unverified.")
    }

    spacing: MD.Token.spacing.small
    MD.Label {
        Layout.fillWidth: true
        visible: !!advice.observation
        text: advice.observation
        wrapMode: Text.Wrap
        typescale: MD.Token.typescale.body_small
        color: MD.Token.color.on_surface_variant
    }
    MD.Label {
        Layout.fillWidth: true
        visible: !!advice.reason && (advice.current !== advice.suggestion || !!advice.personal)
        text: advice.modeName + " · " + advice.reason
        wrapMode: Text.Wrap
        typescale: MD.Token.typescale.body_small
        color: MD.Token.color.on_surface_variant
    }
    MD.Button {
        objectName: "applySuggestion"
        visible: !!advice.suggestion && advice.suggestion !== advice.current
        text: qsTr("Use %1").arg(advice.modeName)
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
                    advice.resultChangedByUser(advice.key + advice.current, ["", "worked", "failed"][index])
                currentIndex = Qt.binding(selected)
            }
        }
    }
}
