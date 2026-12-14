import QtQuick
import QtTest
import Qcm.Material as MD

MD.Pane {
    width: 880
    height: 760
    visible: true

    QtObject {
        id: managed
        property int requests: 0
        signal installedGamesScanStarted()
        signal installedGamesScanFinished(int added, int skipped, int inaccessible, string message)
        function scanInstalledGames() {
            requests++
            installedGamesScanStarted()
        }
    }

    QtObject {
        id: shortcutService
        property var shortcuts: []
        property int skipped: 0
        property var preview: []
        property int requests: 0
        property bool scanning: false
        property string error: ""
        function clearPreview() { preview = [] }
        function scanSteam(folder) {
            requests++
            preview = [{key: "test", name: "Example", appId: "123", folder: "Example"}]
        }
    }

    ExternalGamesDialog {
        id: dialog
        libraryFacade: managed
        externalGames: shortcutService
    }

    TestCase {
        name: "InstalledGameDiscovery"
        when: windowShown

        function test_managed_scan_and_shortcuts_are_separate() {
            dialog.open()
            tryCompare(dialog, "opened", true)
            const scan = findChild(dialog.contentItem, "scanManagedGames")
            const result = findChild(dialog.contentItem, "managedScanResult")
            const steam = findChild(dialog.contentItem, "scanSteamGames")
            const add = findChild(dialog.contentItem, "addSteamSelection")
            verify(scan && result && steam && add)
            compare(shortcutService.requests, 0)
            mouseClick(scan)
            compare(scan.enabled, false)
            mouseClick(scan)
            compare(managed.requests, 1)
            compare(shortcutService.requests, 0)
            managed.installedGamesScanFinished(0, 2, 1, "Two skipped, one drive unavailable")
            compare(scan.enabled, true)
            verify(result.visible)
            compare(result.text, "Two skipped, one drive unavailable")

            waitForRendering(dialog.contentItem)
            mouseClick(steam)
            compare(shortcutService.requests, 1)
            compare(managed.requests, 1)
            verify(add.visible)
            verify(!add.enabled)
            compare(dialog.selectedKeys.length, 0)
            dialog.close()
        }
    }
}
