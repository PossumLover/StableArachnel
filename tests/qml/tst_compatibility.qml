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
        gameId: "steam-1203620"
        platform: "windows"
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
            const windows = {windowsExecutable: true, windowsBits: 64, steamApiPaths: ["steam_api64.dll"],
                             onlineFixCanToggle: true, compatibilityMode: "original"}
            advice.details = windows
            compare(advice.suggestion, "uc-online2")
            verify(advice.observation.includes("Joining unconfirmed"))
            verify(advice.observation.includes("overlay worked"))
            compare(modeSpy.count, 0)
            const apply = findChild(advice, "applySuggestion")
            verify(apply.visible)
            apply.clicked()
            compare(modeSpy.count, 1)
            compare(modeSpy.signalArguments[0][0], "uc-online2")
            advice.gameId = "freetp-invokyr"
            advice.details = Object.assign({}, windows, {steamAppId: "3883570", compatibilityMode: "uc-online2"})
            verify(advice.observation.includes("Joined a lobby"))
            verify(advice.observation.includes("overlay unconfirmed"))
            verify(!apply.visible)
            const picker = findChild(advice, "playtestResult")
            picker.activated(2)
            compare(advice.recorded, "failed")
            compare(advice.suggestion, "online-fix")
            picker.activated(0)
            compare(advice.suggestion, "uc-online2")
            advice.details = Object.assign({}, windows, {steamAppId: "3883570"})
            picker.activated(1)
            compare(advice.personal, "original")
            compare(advice.suggestion, "original")
            advice.platform = "linux"
            compare(advice.recorded, "")
            compare(advice.observation, "")
            compare(advice.suggestion, "online-fix")
            advice.platform = "windows"
            compare(advice.recorded, "worked")
            advice.details = Object.assign({}, windows, {steamAppId: "999", steamApiPaths: ["a", "b"],
                                                         onlineFixCanToggle: false})
            compare(advice.suggestion, "")
            compare(advice.recorded, "")
            advice.details = Object.assign({}, windows, {steamAppId: "999", onlineFixCanToggle: false})
            compare(advice.suggestion, "uc-online2")
            verify(advice.reason.includes("unverified"))
            for (const mode of ["offline", "refix", "refix-lan", "refix-mixed"]) {
                advice.details = Object.assign({}, windows, {compatibilityMode: mode, steamAppId:"1203620"})
                compare(advice.suggestion, "")
            }
            advice.details = windows
            compare(advice.appId, "")
            advice.gameId = "steam-1203620"
            advice.details = Object.assign({}, windows, {windowsExecutable: false})
            compare(advice.suggestion, "")
            advice.details = {}
            compare(modeSpy.count, 1)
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
