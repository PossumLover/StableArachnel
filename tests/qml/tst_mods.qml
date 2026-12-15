import QtQuick
import QtQuick.Controls
import QtTest
import Qcm.Material as MD

MD.Pane {
    id: host
    width: 800
    height: 600

    QtObject {
        id: fake
        property bool busy: false
        property bool failed: false
        property string message: ""
        property string gameId: ""
        property string appId: "123"
        property var installed: [{ id: "a", name: "Example", enabled: true, files: ["a.txt"],
                                   dependencies: ["base"], target: "mods" }]
        property var results: []
        property var targets: [{ key: "auto", label: "Automatic" }, { key: "plugins", label: "Plugins" }]
        property var profiles: ["Weekend"]
        property var preview: []
        property var action: []

        function selectGame(id) {
            gameId = id
            results = []
            preview = []
            action = []
            return !failed
        }
        function refresh() { action = ["refresh"] }
        function search(provider, query, options) {
            action = ["search", provider, query, !!options.apiKey]
            results = [{ name: "Example", downloadable: true, dependencies: ["base"] }]
        }
        function fetch(index, key) { action = ["fetch", index, key] }
        function importLocal(url, key, name) { action = ["local", String(url), key, name] }
        function importPack(url) { action = ["pack", url] }
        function exportPack(url, config) { action = ["export", url, config] }
        function confirm() { action = ["confirm"]; preview = [] }
        function discard() { action = ["discard"]; preview = [] }
        function remove(id) { action = ["remove", id] }
        function setEnabled(id, enabled) { action = ["toggle", id, enabled] }
        function saveProfile(name) { action = ["save", name] }
        function activateProfile(name) { action = ["apply", name] }
        function deleteProfile(name) { action = ["delete", name] }
    }

    ModManagerDialog { id: dialog; manager: fake }

    TestCase {
        name: "Mods"
        when: windowShown

        function control(name) {
            const item = findChild(dialog.contentItem, name)
            verify(!!item, name)
            return item
        }

        function init() {
            fake.appId = "123"
            fake.failed = false
            dialog.openForGame("test", "Example", true)
            tryCompare(dialog, "opened", true)
        }

        function cleanup() {
            fake.busy = false
            fake.preview = []
            dialog.close()
            tryCompare(dialog, "visible", false)
        }

        function test_workshopAndProvider() {
            compare(fake.gameId, "test")
            compare(control("modPages").currentIndex, 0)
            control("modWorkshop").clicked()
            compare(control("modPages").currentIndex, 1)
            compare(fake.action, ["search", "workshop", "", false])
            verify(control("modWorkshopLink").visible)
            fake.appId = "123/path"
            verify(!control("modWorkshopLink").visible)
            const browse = control("modBrowse")
            verify(browse.safeLink("https://example.org/item"))
            verify(!browse.safeLink("http://example.org/item"))
            verify(!browse.safeLink("file:///item"))
            const picker = findChild(browse, "modTarget")
            picker.currentIndex = 1
            picker.activated(1)
            control("modFetch0").clicked()
            compare(fake.action, ["fetch", 0, "plugins"])
        }

        function test_workshopLayout() {
            control("modTab1").clicked()
            control("modOptions").checked = true
            const grid = control("modOptionsGrid")
            const cmd = control("modSteamCmd")
            const library = control("modSteamLibrary")
            const api = control("modApiKey")
            const provider = control("modProvider")
            const query = control("modQuery")
            const original = dialog.width
            try {
                for (const width of [926, 720, 960]) {
                    dialog.width = width
                    tryCompare(grid, "columns", width === 720 ? 1 : 2)
                    tryVerify(() => [cmd, library, api].every(field =>
                        field.width >= 300 && field.x >= 0 && field.x + field.width <= grid.width + 1))
                    tryVerify(() => Math.abs(cmd.width - library.width) <= 1)
                    tryVerify(() => width === 720 ? library.y >= cmd.y + cmd.height
                                                  : library.x >= cmd.x + cmd.width)
                    compare(provider.background.radius, provider.background.height / 2)
                    verify(!!findChild(query, "searchIcon"))
                }
            } finally {
                dialog.width = original
            }
        }

        function test_automaticWorkshopSetup() {
            control("modTab1").clicked()
            const options = control("modOptions")
            verify(!options.checked)
            options.checked = true
            control("modQuery").text = "2713320687"
            control("modSearch").clicked()
            compare(fake.action, ["search", "workshop", "2713320687", false])
            verify(!options.checked)
        }

        function test_keyLifetime() {
            control("modTab1").clicked()
            const provider = control("modProvider")
            const key = control("modApiKey")
            provider.currentIndex = 2
            compare(key.echoMode, TextInput.Password)
            key.text = "dummy"
            control("modQuery").text = " test "
            control("modSearch").clicked()
            compare(fake.action, ["search", "nexus", "test", true])
            provider.currentIndex = 3
            compare(key.text, "")
            key.text = "dummy"
            dialog.close()
            tryCompare(key, "text", "")
        }

        function test_importAndReview() {
            control("modTab2").clicked()
            const local = control("modImport")
            control("modName").text = "  Sample  "
            local.importUrl("https://example.org/mod.zip")
            compare(fake.action, [])
            // Opaque URL passed only to the fake; no filesystem access.
            local.importUrl("file:///sample.zip")
            compare(fake.action, ["local", "file:///sample.zip", "auto", "Sample"])
            const review = [{ id: "a", name: "Example", target: "mods", files: ["example.txt"],
                              dependencies: ["base"], updating: true, replacements: 1, bytes: 32 }]
            fake.preview = review
            verify(control("modReview").visible)
            verify(!control("modPages").visible)
            fake.busy = true
            verify(!control("modConfirm").enabled)
            verify(!control("modDiscard").enabled)
            fake.busy = false
            control("modDiscard").clicked()
            compare(fake.action, ["discard"])
            verify(control("modPages").visible)
            fake.preview = review
            control("modConfirm").clicked()
            compare(fake.action, ["confirm"])
        }

        function confirmDelete() {
            const button = findChild(host.Overlay.overlay, "modDeleteConfirm")
            verify(!!button)
            tryCompare(button, "visible", true)
            button.clicked()
            tryCompare(button, "visible", false)
        }

        function test_installed() {
            fake.busy = true
            verify(!control("modTab2").enabled)
            verify(!control("modClose").enabled)
            fake.busy = false
            control("modEnabled_a").click()
            compare(fake.action, ["toggle", "a", false])
            control("modRemove_a").clicked()
            compare(fake.action[0], "toggle")
            confirmDelete()
            compare(fake.action, ["remove", "a"])
        }

        function test_profiles() {
            control("modTab3").clicked()
            control("modProfileName").text = "  Example "
            control("modSaveProfile").clicked()
            compare(fake.action, ["save", "Example"])
            control("modApplyProfile").clicked()
            compare(fake.action, ["apply", "Weekend"])
            control("modDeleteProfile").clicked()
            compare(fake.action[0], "apply")
            confirmDelete()
            compare(fake.action, ["delete", "Weekend"])
        }
    }
}
