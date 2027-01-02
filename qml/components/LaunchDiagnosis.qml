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
        if (/verifyidtoken[^\n]*no account info/.test(text)) return "eosSteamAccounts"
        if (text.includes("eos_auth_externalauthinvalid")) return "eosAnonAuth"
        if (text.includes("eos lobby presence or linked-platform permission rejected")) return "eosPresence"
        if (text.includes("eos device id creation failed")) return "eosDeviceId"
        if (text.includes("plugin api version mismatch") || text.includes("callback filter unavailable")
                || text.includes("localmode: host too old for the room directory")) return "photonVersion"
        if (text.includes("photon plugin failed to load or initialize")) return "photonPlugin"
        if (text.includes("connectusingsettings hook unavailable") || text.includes("localmode: connectusingsettings not found")
                || text.includes("connection settings could not be fully redirected")) return "photonHook"
        if (text.includes("local server port already unavailable") || text.includes("[photonlocal] could not bind 127.0.0.1")) return "photonPort"
        if (text.includes("local server failed to start") || text.includes("local server socket creation failed")
                || text.includes("localmode: local photon server failed to start")) return "photonStartup"
        if (text.includes("photon local: steam transport unavailable") || text.includes("photon local: steam relay send failed")
                || text.includes("photon local: steam refused") || text.includes("photon local: received an invalid room snapshot")
                || text.includes("[photonlocal] steam transport unavailable") || text.includes("localmode: solo only")) return "photonTransport"
        if (text.includes("photon local: room directory unavailable") || text.includes("[photonlocal] could not make the room directory")) return "photonDirectory"
        if (text.includes("photon local: encryption or key exchange failed")) return "photonProtocol"
        if (/photon bolt:.*(?:room (?:creation|join) failed|steam relay connection failed|connection attempt failed|connection closed with an error|could not disable)/.test(text)
                || /\[bolt\] (?:connect state -> (?:refused|createroomfailed|joinroomfailed|relayfailed)|connect attempt failed)/.test(text)) return "photonBolt"
        if (text.includes("photon response rejected: pluginmismatch")) return "photonAppMismatch"
        if (text.includes("photon app authentication failed")) return "photonAuth"
        if (text.includes("photon app or server capacity reached")) return "photonCapacity"
        if (text.includes("photon room join rejected or no matching room found")) return "photonRoom"
        if (text.includes("photon operation failed")) return "photonOperation"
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
        case "eosSteamAccounts": return qsTr("EOS could not verify a linked Steam account")
        case "eosAnonAuth": return qsTr("Epic account login was rejected")
        case "eosPresence": return qsTr("EOS rejected lobby permissions")
        case "eosDeviceId": return qsTr("EOS could not create a Device ID")
        case "photonVersion": return qsTr("UC-ONLINE2 plugin or callback-filter version mismatch")
        case "photonPlugin": return qsTr("Photon plugin could not start")
        case "photonHook": return qsTr("Photon connection could not be redirected to Local mode")
        case "photonPort": return qsTr("Photon local server could not bind a port")
        case "photonStartup": return qsTr("Photon local server could not start")
        case "photonTransport": return qsTr("Photon Steam transport reported a connection error")
        case "photonDirectory": return qsTr("Photon room directory is unavailable")
        case "photonProtocol": return qsTr("Photon local connection had an encryption error")
        case "photonBolt": return qsTr("Photon Bolt reported a connection or room error")
        case "photonAppMismatch": return qsTr("Photon rejected an incompatible plugin or room")
        case "photonAuth": return qsTr("Photon app authentication failed")
        case "photonCapacity": return qsTr("Photon app or server capacity reached")
        case "photonRoom": return qsTr("Photon could not join a matching room")
        case "photonOperation": return qsTr("A Photon operation failed")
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
        case "eosSteamAccounts": return qsTr("In EOS plugin settings, check Report a linked Steam account (SteamAccounts).")
        case "eosAnonAuth": return qsTr("For games that require an Epic account login before EOS Connect, try AnonAuth in EOS plugin settings.")
        case "eosPresence": return qsTr("Check Disable EOS presence (NoPresence) in EOS plugin settings.")
        case "eosDeviceId": return qsTr("Check the Epic app selection, internet connection and EOS plugin version.")
        case "photonVersion": return qsTr("Check that the bundled Steam API DLL and Photon plugin are from the same UC-ONLINE2 release. An old callback filter can limit room discovery.")
        case "photonPlugin": return qsTr("Check the compatibility files and Photon plugin installation in Game settings.")
        case "photonHook": return qsTr("The detected game may use a different Photon connection path. Check the plugin version and try another supported Photon mode in Game settings.")
        case "photonPort": return qsTr("Close any other game instance or local Photon server on this computer and try again.")
        case "photonStartup": return qsTr("Check the Photon plugin and local server logs, then retry with the game closed first.")
        case "photonTransport": return qsTr("Check that Steam is online and every player is using Local mode with compatible UC-ONLINE2 versions.")
        case "photonDirectory": return qsTr("Try joining through a Steam invite or the same Steam lobby. Check that everyone uses an updated UC-ONLINE2 release.")
        case "photonProtocol": return qsTr("The detected game may use an unsupported Photon protocol. Check the plugin version and select another supported Photon mode if available.")
        case "photonBolt": return qsTr("Check that everyone uses Local mode and an updated UC-ONLINE2 release. Review the Bolt connection state in the launch log.")
        case "photonAppMismatch": return qsTr("Everyone must use a compatible Photon mode and plugin version.")
        case "photonAuth": return qsTr("For Cloud mode, check the Photon App IDs and Custom Authentication settings. Local mode requires all players to enable it.")
        case "photonCapacity": return qsTr("Check the shared or custom Photon app quota, or use Local mode when supported by the game.")
        case "photonRoom": return qsTr("Ask the host to create a new room and check that everyone uses the same Photon mode and app.")
        case "photonOperation": return qsTr("Check the selected Photon mode and try joining a new session.")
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
