import QtQuick

QtObject {
    id: diagnosis
    required property string logText
    property var details: ({})

    // Prefer specific evidence over a generic crash line. No result changes
    // a playtest record or triggers a retry.
    readonly property string category: {
        const text = logText.toLowerCase()
        if (text.includes("eos rejected the steam ticket for a different app id")) return "eosAppId"
        if (text.includes("eos_connect_externaltokenvalidationfailed")) return "eosToken"
        if (text.includes("invalid appid")) return "appid"
        if (text.includes("game requested a steam relaunch.")) return "relaunch"
        if (text.includes("[steam startup]")) return "startup"
        if (text.includes("[steam client]")) return "client"
        if (text.includes("[compatibility files]")) return "files"
        if (text.includes("[launch target]")) return "target"
        if (text.includes("hosting aborted") || text.includes("steamhostingunavailableexception")) return "hosting"
        if (/steamapi_initex(?:\(\))? failed/.test(text)
                || text.includes("online_initializationfailed")
                || text.includes("failed to initialize steamworks")
                || text.includes("steamworks initialization failed")) return "steam"
        if (/0xc000007b\b/i.test(text)) return "architecture"
        if (/0xc0000135\b/i.test(text)) return "runtime"
        if (/assertion failed|fatal error|crash!!!|unhandled exception|access violation/.test(text)) return "crash"
        if (/game process exited \(code (?:[1-9]\d*|0x[0-9a-f]+)\)/.test(text) && text.includes("exited quickly."))
            return "early"
        return ""
    }
    readonly property string title: {
        switch (category) {
        case "eosAppId": return qsTr("Epic Online Services expected a different Steam App ID")
        case "eosToken": return qsTr("Epic Online Services rejected a sign-in token")
        case "appid": return qsTr("The game rejected the Steam App ID")
        case "relaunch": return qsTr("The game requested a restart through Steam")
        case "startup": return qsTranslate("OfflineMode", "Waiting for Steam to finish starting.")
        case "client": return qsTr("Steam client unavailable")
        case "files": return qsTr("Compatibility setup failed")
        case "target": return qsTr("Launch program unavailable")
        case "hosting": return qsTr("The game could not host a session")
        case "steam": return qsTr("Steamworks could not start")
        case "architecture": return qsTr("Windows could not load a program or library")
        case "runtime": return qsTr("A required library is missing")
        case "early": return qsTr("The game exited during startup")
        case "crash": return qsTr("The game reported an error.")
        default: return ""
        }
    }
    readonly property string alternative: {
        if (details.refixMode || details.compatibilityMode === "offline" || details.installUnavailable)
            return ""
        if (details.compatibilityMode === "uc-online2" && details.onlineFixCanToggle)
            return qsTr("If it still fails, try the installed Online Fix package in Game settings.")
        if (details.compatibilityMode === "online-fix" && (details.steamApiPaths || []).length === 1)
            return qsTr("If it still fails, try UC-ONLINE2 in Game settings.")
        return ""
    }
    readonly property string hint: {
        switch (category) {
        case "eosAppId": return qsTr("Launch the original game through Steam with an account that owns it. Changing lobby or overlay settings won't change the Steam ticket.")
        case "eosToken": return qsTr("An online sign-in attempt failed. Check whether sign-in works when launching the original game through Steam.")
        case "startup": return qsTranslate("OfflineMode", "Steam is still starting. Finish updating or signing in, then press Play again.")
        case "client": return qsTr("Sign in to Steam. If it is already running, fully exit Steam and reopen it.")
        case "files": return qsTr("Close the game and check Compatibility in Game settings. Restore Original files before verifying.")
        case "target": return qsTr("Check the installation drive and the selected executable. On Linux, also check Proton.")
        case "appid":
        case "relaunch": return [qsTr("Try Original files and launch the game from your Steam library."), alternative].filter(Boolean).join(" ")
        case "hosting":
        case "steam": return [qsTr("Check that Steam is online and the account owns this game."), alternative].filter(Boolean).join(" ")
        case "architecture": return qsTr("Check that the executable and its libraries are both 32-bit or both 64-bit.")
        case "runtime": return qsTr("Check the game prerequisites and verify the original files.")
        case "early": return [qsTr("The exit code alone does not identify the cause. Check the game log and selected executable."), alternative].filter(Boolean).join(" ")
        case "crash": return logText.split(/\r?\n/).find(line => /assertion failed|fatal error|crash!!!|unhandled exception|access violation/i.test(line))?.trim().slice(0, 220) || ""
        default: return ""
        }
    }
}
