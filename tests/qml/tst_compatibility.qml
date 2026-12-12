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
    TestCase {
        name: "CompatibilitySelector"
        when: windowShown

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
