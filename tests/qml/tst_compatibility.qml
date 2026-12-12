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
    TestCase {
        name: "CompatibilitySelector"
        when: windowShown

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
