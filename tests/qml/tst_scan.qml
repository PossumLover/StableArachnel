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
            preview = [{key: "test", name: "Example", appId: "123", folder: "Example"},
                       {key: "other", name: "Another", appId: "456", folder: "Other"}]
        }
        function addSteam(keys) {
            shortcuts = shortcuts.concat(preview.filter(game => keys.includes(game.key)))
            return true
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

        function init() {
            managed.requests = 0
            shortcutService.requests = 0
            shortcutService.shortcuts = []
            dialog.resetSelection()
            dialog.open()
            tryCompare(dialog, "opened", true)
        }

        function cleanup() {
            dialog.close()
            tryCompare(dialog, "visible", false)
        }

        function test_managed_scan_and_shortcuts_are_separate() {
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
        }

        function test_filtered_selection_and_saved_shortcuts() {
            const search = findChild(dialog.contentItem, "shortcutSearch")
            const select = findChild(dialog.contentItem, "selectResults")
            const add = findChild(dialog.contentItem, "addSteamSelection")
            const list = findChild(dialog.contentItem, "shortcutList")
            verify(!search.visible)
            mouseClick(findChild(dialog.contentItem, "scanSteamGames"))
            search.text = "123"
            tryCompare(list, "count", 1)
            waitForRendering(dialog.contentItem)
            mouseClick(select)
            compare(dialog.selectedKeys.length, 1)
            search.text = "Other"
            mouseClick(select)
            compare(dialog.selectedKeys.length, 2)
            mouseClick(findChild(dialog.contentItem, "clearSelection"))
            verify(!add.enabled)
            mouseClick(select)
            mouseClick(add)
            compare(shortcutService.shortcuts.length, 1)
            compare(shortcutService.shortcuts[0].key, "other")
            compare(search.text, "")
            verify(!dialog.reviewing)
            search.text = "missing"
            const clear = findChild(dialog.contentItem, "shortcutEmptyAction")
            tryCompare(clear, "visible", true)
            waitForRendering(dialog.contentItem)
            mouseClick(clear)
            tryCompare(list, "count", 1)
            mouseClick(findChild(dialog.contentItem, "addShortcuts"))
            verify(dialog.discovering)
            waitForRendering(dialog.contentItem)
            mouseClick(findChild(dialog.contentItem, "shortcutBack"))
            verify(list.visible)
        }

        function test_empty_steam_scan() {
            mouseClick(findChild(dialog.contentItem, "scanSteamGames"))
            shortcutService.preview = []
            tryCompare(findChild(dialog.contentItem, "shortcutEmptyState"), "visible", true)
            verify(!findChild(dialog.contentItem, "addSteamSelection").visible)
            waitForRendering(dialog.contentItem)
            mouseClick(findChild(dialog.contentItem, "shortcutBack"))
            verify(findChild(dialog.contentItem, "scanSteamGames").visible)
        }
    }
}
