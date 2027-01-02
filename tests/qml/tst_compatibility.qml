import QtQuick
import QtTest
import Qcm.Material as MD

MD.Pane {
    width: 480
    height: 360
    CompatibilitySelector {
        id: selector
        hasOnlineFix: true
        hasSteamApi: true
        installedMode: "online-fix"
        property bool accept: true
        onModeRequested: function(mode) {
            if (accept)
                installedMode = mode
        }
    }
    GameDetectionSummary {
        id: detection
        y: 100
        width: 300
        details: ({})
    }
    ReFixPanel {
        id: panel
        y: 150
        width: 420
        mode: selector.installedMode
        issue: ""
    }
    CompatibilityAdvice {
        id: advice
        width: 440
        y: 155
        results: ({})
        details: ({})
        onResultChangedByUser: function(key, result) {
            const copy = Object.assign({}, results)
            copy[key] = result
            results = copy
        }
    }
    Component {
        id: historyComponent
        PlaytestHistory { location: Qt.resolvedUrl("test-compatibility.ini") }
    }
    LaunchDiagnosis { id: diagnosis; logText: "" }
    SignalSpy { id: modeSpy; target: advice; signalName: "applyMode" }
    TestCase {
        name: "CompatibilitySelector"
        when: windowShown

        function test_history() {
            const first = historyComponent.createObject(null)
            first.playtests = "invalid"
            compare(Object.keys(first.readResults()).length, 0)
            first.record("windows/123/original", "worked")
            first.record("windows/456/online-fix", "failed")
            first.record("windows/456/online-fix", "")
            first.destroy()
            wait(1)
            const second = historyComponent.createObject(null)
            compare(second.readResults()["windows/123/original"], "worked")
            compare(Object.keys(second.readResults()).length, 1)
            second.record("windows/123/original", "")
            second.destroy()
        }

        function test_advice() {
            advice.details = {compatibilityMode: "original", automaticTarget: "uc-online2",
                              automaticReason: "report", compatibilityReport: "servers",
                              playtestKey: "windows/1203620/original"}
            verify(advice.observation.includes("Joining unconfirmed"))
            verify(advice.observation.includes("overlay worked"))
            compare(modeSpy.count, 0)
            const apply = findChild(advice, "applySuggestion")
            verify(apply.visible)
            apply.clicked()
            compare(modeSpy.signalArguments[0][0], "uc-online2")
            advice.details = {compatibilityMode: "uc-online2", automaticTarget: "uc-online2",
                              automaticMode: true, compatibilityReport: "joined",
                              playtestKey: "windows/3883570/uc-online2"}
            verify(advice.observation.includes("Joined a lobby"))
            verify(advice.observation.includes("overlay unconfirmed"))
            verify(!apply.visible)
            const picker = findChild(advice, "playtestResult")
            picker.activated(2)
            compare(advice.recorded, "failed")
            picker.activated(0)
            compare(advice.recorded, "")
            advice.details = {compatibilityMode: "uc-online2", automaticTarget: "uc-online2",
                              automaticMode: true, compatibilityReport: "flock-around",
                              playtestKey: "linux/3618030/uc-online2"}
            verify(advice.observation.includes("Private multiplayer worked"))
            verify(advice.observation.includes("Linux (Proton)"))
            advice.details = {compatibilityMode: "offline", automaticTarget: "offline",
                              automaticReason: "single", automaticMode: true}
            verify(advice.reason.includes("single-player"))
            verify(!advice.canRecord)
            advice.details = {}
            compare(modeSpy.count, 1)
        }

        function test_pendingAndPlayedModes() {
            const status = findChild(advice, "modeStatus")
            advice.details = {compatibilityMode: "online-fix", automaticTarget: "offline",
                              automaticReason: "single", automaticMode: true}
            verify(status.visible)
            verify(status.text.includes("Next launch"))
            verify(status.text.includes(advice.label("offline")))
            advice.details = {compatibilityMode: "online-fix", automaticTarget: "offline",
                              automaticReason: "single", preservingPlayedMode: true}
            verify(status.visible)
            verify(status.text.includes("played before"))
            verify(!status.text.includes("Next launch"))
            advice.details = {compatibilityMode: "online-fix", automaticTarget: "offline"}
            verify(!status.visible)
            advice.details = {}
        }

        function test_automaticControls() {
            selector.automaticAvailable = true
            selector.automatic = true
            compare(selector.currentValue, "automatic")
            compare(selector.activeLabel, "Online Fix")
            verify(!selector.originalTools && !selector.offlineTools)
            selector.installedMode = "uc-online2"
            verify(!selector.originalTools && !selector.offlineTools && !selector.onlineTools)
            selector.installedMode = "offline"
            verify(!selector.offlineTools)
            selector.automatic = false
            verify(selector.offlineTools && !selector.originalTools)
            selector.automatic = true
            selector.installedMode = "original"
            verify(!selector.originalTools)
            selector.automatic = false
            verify(selector.originalTools && !selector.offlineTools)
            selector.automaticAvailable = false
            selector.installedMode = "online-fix"
        }

        function test_photonAndEosDiagnostics() {
            diagnosis.logText = "UC-ONLINE2 [uc_online2.log] Photon Local: local server started (no Photon app needed)."
            compare(diagnosis.category, "")
            diagnosis.logText = "UC-ONLINE2 [uc_online2.log] Photon Bolt: direct connection failed; relay may still succeed."
            compare(diagnosis.category, "")
            diagnosis.logText = "UC-ONLINE2 [uc_online2.log] Photon Local: ConnectUsingSettings hook unavailable; the game may still use Photon Cloud."
            compare(diagnosis.category, "photonHook")
            diagnosis.logText = "UC-ONLINE2 [uc_online2.log] Photon Local: callback filter unavailable; UC-ONLINE2 host is too old for the room directory."
            compare(diagnosis.category, "photonVersion")
            diagnosis.logText = "UC-ONLINE2 [uc_online2.log] Photon Local: local server port already unavailable (bind failed)."
            compare(diagnosis.category, "photonPort")
            diagnosis.logText = "[Universal] LocalMode: local Photon server FAILED to start -- see the line above"
            compare(diagnosis.category, "photonStartup")
            diagnosis.logText = "UC-ONLINE2 [uc_online2.log] Photon Local: Steam transport unavailable; other players cannot join."
            compare(diagnosis.category, "photonTransport")
            diagnosis.logText = "UC-ONLINE2 [uc_online2.log] Photon Bolt: room join failed (JoinRoomFailed)."
            compare(diagnosis.category, "photonBolt")
            diagnosis.logText = "UC-ONLINE2 [uc_online2.log] Photon room join rejected or no matching room found."
            compare(diagnosis.category, "photonRoom")
            diagnosis.logText = "UC-ONLINE2 [OnlineDebug.log] EOS VerifyIdToken failed: No account info."
            compare(diagnosis.category, "eosSteamAccounts")
            verify(diagnosis.hint.includes("SteamAccounts"))
            diagnosis.logText = "EOS_Auth_ExternalAuthInvalid"
            compare(diagnosis.category, "eosAnonAuth")
            diagnosis.logText = ""
        }

        function test_diagnosis() {
            diagnosis.logText = "Game process exited (code 0)\nUC-ONLINE2 [OnlineDebug.log] EOS sign-in attempt rejected (EOS_Connect_ExternalTokenValidationFailed)."
            compare(diagnosis.category, "eosToken")
            verify(diagnosis.title.includes("Epic Online Services"))
            verify(diagnosis.hint.includes("Steam"))
            diagnosis.logText += "\nUC-ONLINE2 [FarFarWest.log] EOS rejected the Steam ticket for a different App ID."
            compare(diagnosis.category, "eosAppId")
            verify(diagnosis.title.includes("Steam App ID"))
            diagnosis.logText = "Game process exited (code 1)"
            compare(diagnosis.title, "")
            diagnosis.logText = "Game process exited (code 1)\nExited quickly."
            compare(diagnosis.category, "early")
            diagnosis.logText = "Fatal error: Online_InitializationFailed"
            compare(diagnosis.category, "steam")
            compare(diagnosis.alternative, "")
            diagnosis.details = {compatibilityMode: "uc-online2", onlineFixCanToggle: true}
            verify(diagnosis.hint.includes("Online Fix"))
            diagnosis.logText = "SteamAPI_InitEx failed. Hosting aborted."
            compare(diagnosis.category, "hosting")
            diagnosis.logText = "Game process exited (code 0)\nInvalid APPID"
            compare(diagnosis.category, "appid")
            diagnosis.logText = "Game requested a Steam relaunch."
            compare(diagnosis.category, "relaunch")
            diagnosis.logText = "[Steam startup] timeout"
            compare(diagnosis.category, "startup")
            verify(diagnosis.hint.includes("updating"))
            diagnosis.logText = "[Steam client] error"
            compare(diagnosis.category, "client")
            diagnosis.logText = "[Compatibility files] error"
            compare(diagnosis.category, "files")
            diagnosis.logText = "access violation"
            compare(diagnosis.category, "crash")
            diagnosis.logText = "exit 0xc000007b"
            compare(diagnosis.category, "architecture")
            diagnosis.logText = "[Launch target] error"
            compare(diagnosis.category, "target")
            diagnosis.logText = ""
        }

        function test_detectionFollowsSelection() {
            compare(detection.text, "")
            detection.details = {gameEngine: "Unity", engineRuntime: "IL2CPP", windowsBits: 64,
                                 multiplayerComponents: ["Steamworks", "Photon (PUN)"]}
            compare(detection.engine, "Unity IL2CPP")
            compare(detection.platform, "Windows 64-bit")
            compare(detection.components, "Steamworks, Photon (PUN)")
            verify(detection.text.includes("Photon (PUN)"))
            detection.details = {elfBits: 32}
            compare(detection.text, "Linux 32-bit")
            detection.details = {}
            compare(detection.text, "")
        }

        function test_reFix() {
            selector.installedMode = "refix-lan"
            compare(selector.count, 1)
            compare(selector.displayText, "ReFix LAN")
            verify(panel.installed)
            selector.installedMode = "refix-mixed"
            compare(selector.displayText, "ReFix Mixed")
            selector.installedMode = "refix"
            compare(selector.displayText, "ReFix")
            selector.installedMode = "online-fix"
            verify(!panel.installed)
        }

        function test_switchAndReject() {
            compare(selector.count, 4)
            compare(selector.currentValue, "online-fix")
            selector.forceActiveFocus()
            keyClick(Qt.Key_End)
            tryCompare(selector, "installedMode", "uc-online2")
            compare(selector.displayText, "UC-ONLINE2")
            selector.accept = false
            keyClick(Qt.Key_Home)
            compare(selector.currentValue, "uc-online2")
            selector.hasOnlineFix = false
            compare(selector.count, 3)
            compare(selector.currentValue, "uc-online2")
            selector.hasSteamApi = false
            compare(selector.displayText, "UC-ONLINE2")
            selector.installedMode = "original"
            compare(selector.count, 1)
            compare(selector.currentValue, "original")
        }
    }
}
