import QtQuick
import QtTest
import "AppWindowHarness.js" as Harness

Item {
    width: 640
    height: 400

    Component {
        id: modelComponent
        QtObject {
            property var rows: []
            readonly property int count: rows.length
            function get(index) { return rows[index] }
        }
    }
    Component {
        id: socialComponent
        QtObject { property var friends }
    }
    Component {
        id: coreComponent
        QtObject {
            property bool needsProton: false
            property bool protonReady: false
            property var catalogAddons: []
            property var catalog: ({ addonsFor: function(id) { return catalogAddons } })
            function needsProtonOnPlatform() { return needsProton }
            function entryDetails(id) { return { sourceId: "details-source" } }
        }
    }
    Component {
        id: installComponent
        QtObject {
            property bool locationChoice: false
            property var calls: []
            function needsInstallLocationChoice() { return locationChoice }
            function installCatalogEntry(id, library, addons) { calls.push([id, library, addons]) }
            function installCatalogEntryFromSource(id, source, library, addons) {
                calls.push([id, source, library, addons])
            }
        }
    }
    Component {
        id: sheetComponent
        QtObject {
            property var calls: []
            function open() { calls.push([]) }
            function openForEntry() { calls.push(Array.prototype.slice.call(arguments)) }
        }
    }
    Component {
        id: stackComponent
        QtObject {
            property int depth: 2
            property int rootVisits: 0
            property var currentItem: null
            function navigateToRoot() { depth = 1; rootVisits++ }
        }
    }
    Component {
        id: pageComponent
        QtObject {
            property var calls: []
            function captureBrowseScroll(entry) { calls.push(["capture", entry]) }
            function restoreBrowseScroll() { calls.push(["restore"]) }
            function fixViewport() { calls.push(["viewport"]) }
            function showBrowseAll(query) { calls.push(["browse", query]) }
            function focusSearch() { calls.push(["focus"]) }
            function open(section, createSource) { calls.push(["settings", section, createSource]) }
            function fixCatalogViewports() { calls.push(["fix"]) }
            function afterSourceSelected(entry, source) { calls.push(["source", entry, source]) }
            function afterAddonsSelected(addons) { calls.push(["addons", addons]) }
        }
    }
    Component { id: spyComponent; SignalSpy {} }

    TestCase {
        id: testCase
        name: "AppWindowFlows"
        when: windowShown
        property var owned: []

        function own(obj) { verify(obj); owned.push(obj); return obj }
        function make(component, props) { return createTemporaryObject(component, parent, props || {}) }
        function cleanup() {
            for (const obj of owned) obj.destroy()
            owned = []
        }
        function suggestion(rows) {
            const model = make(modelComponent, { rows: rows })
            const social = make(socialComponent, { friends: model })
            return { model: model, social: social, overlay: own(Harness.createSuggestion(parent, social)) }
        }
        function row(overrides) {
            return Object.assign({ friendId: "key-1", nickname: "Alice", suggestedGameId: "game-1",
                                   suggestedGameTitle: "Game One", suggestedAt: new Date().toISOString() }, overrides || {})
        }
        function test_suggestion_show_clear_and_model_signals() {
            const f = suggestion([null, {}, row({ currentGameCoverUrl: "fallback" }), row({ suggestedGameId: "game-2" })])
            f.overlay.updateSuggestionOverlay()
            compare(f.overlay.suggestionOverlayFriend, "Alice")
            compare(f.overlay.suggestionOverlayGameId, "game-1")
            compare(f.overlay.suggestionOverlayGameTitle, "Game One")
            compare(f.overlay.suggestionOverlayCoverUrl, "fallback")
            f.overlay.clearSuggestionOverlay()
            compare(f.overlay.suggestionOverlayGameId, "")
            compare(f.overlay.suggestionOverlayFriend, "")
            compare(f.overlay.suggestionOverlayGameTitle, "")
            compare(f.overlay.suggestionOverlayCoverUrl, "")
            compare(f.overlay.suggestionOverlaySuggestedAt, "")
            f.overlay.updateSuggestionOverlay()
            compare(f.overlay.suggestionOverlayGameId, "game-1")
            f.model.rows = []
            compare(f.overlay.suggestionOverlayGameId, "")
            f.social.friends = make(modelComponent, { rows: [row({ suggestedGameTitle: "", suggestedGameId: "game-2" })] })
            compare(f.overlay.suggestionOverlayGameId, "game-2")
            compare(f.overlay.suggestionOverlayGameTitle, "game-2")
        }
        function test_suggestion_consume_and_same_timestamp() {
            const r = row()
            const f = suggestion([r])
            f.overlay.updateSuggestionOverlay()
            f.overlay.consumeCurrentSuggestion()
            compare(f.overlay.suggestionOverlayConsumedAt, r.suggestedAt)
            // ODD: consume keys use the nickname; update keys use friendId, so they differ.
            compare(f.overlay.suggestionOverlayConsumedKey, ["Alice", "game-1", "Game One", r.suggestedAt].join("|"))
            f.overlay.updateSuggestionOverlay()
            compare(f.overlay.suggestionOverlayGameId, "")
            // ODD: a consumed timestamp also suppresses another friend's different suggestion.
            f.model.rows = [row({ nickname: "Bob", friendId: "key-2", suggestedGameId: "game-2", suggestedAt: r.suggestedAt })]
            f.social.friendsChanged()
            compare(f.overlay.suggestionOverlayGameId, "")
        }
        function test_suggestion_prime_data() {
            return [{ tag: "old", at: "2000-01-01T00:00:00Z", shown: false },
                    { tag: "invalid", at: "invalid", shown: false },
                    { tag: "fresh", at: new Date().toISOString(), shown: true },
                    { tag: "missing", at: "", shown: true }]
        }
        function test_suggestion_prime(data) {
            const f = suggestion([row({ suggestedAt: data.at })])
            f.overlay.updateSuggestionOverlay()
            compare(f.overlay.suggestionOverlayPrimed, true)
            compare(f.overlay.suggestionOverlayGameId, data.shown ? "game-1" : "")
            compare(f.overlay.suggestionOverlayKey(null, undefined, "", 0), "|||")
        }
        function test_suggestion_friend_info_fallback_and_no_suggestions() {
            const model = Qt.createQmlObject('import QtQml; QtObject { property int count: 1; function friendInfo(i) { return { suggestedGameId: "fallback" } } }', parent)
            own(model)
            const social = make(socialComponent, { friends: model })
            const overlay = own(Harness.createSuggestion(parent, social))
            overlay.updateSuggestionOverlay()
            compare(overlay.suggestionOverlayGameId, "fallback")
            social.friends = make(modelComponent, { rows: [{}] })
            compare(overlay.suggestionOverlayGameId, "")
            social.friends = null
            compare(overlay.suggestionOverlayGameId, "")
        }
        function test_suggestion_open_dismiss_and_timeout() {
            const f = suggestion([row()])
            const spy = make(spyComponent, { target: f.overlay, signalName: "detailsRequested" })
            f.overlay.updateSuggestionOverlay()
            const card = f.overlay.children.find(function(child) { return child.gameId !== undefined }) || f.overlay
            card.openRequested("game-1")
            compare(spy.count, 1)
            compare(spy.signalArguments[0][0], "game-1")
            compare(spy.signalArguments[0][1], true)
            compare(f.overlay.suggestionOverlayGameId, "")
            f.model.rows = [row({ suggestedAt: "", suggestedGameId: "dismiss" })]
            f.social.friendsChanged()
            compare(f.overlay.suggestionOverlayGameId, "dismiss")
            card.dismissed()
            compare(f.overlay.suggestionOverlayGameId, "")
            f.model.rows = [row({ suggestedAt: "", suggestedGameId: "timeout" })]
            f.social.friendsChanged()
            compare(f.overlay.suggestionOverlayGameId, "timeout")
            tryCompare(f.overlay, "suggestionOverlayGameId", "", 10000)
            compare(f.overlay.suggestionOverlayConsumedKey, "Alice|timeout|Game One|")
        }
        function install() {
            const f = { core: make(coreComponent), stack: make(stackComponent), proton: make(sheetComponent) }
            f.installFacade = make(installComponent)
            f.flow = own(Harness.createInstall(parent, f.core, f.installFacade, f.stack, f.proton))
            f.location = { get calls() { return f.flow.locationSheet.item ? f.flow.locationSheet.item.calls : [] } }
            return f
        }
        function test_install_normalization_and_proton_gate() {
            const f = install()
            compare(f.flow.addonIdsForInstall(null), [])
            compare(f.flow.addonIdsForInstall(undefined), [])
            compare(f.flow.addonIdsForInstall({}), [])
            compare(f.flow.addonIdsForInstall([" a ", "", "  ", null, undefined, 0, "a"]), ["a", "a"])
            f.core.needsProton = true
            f.flow.beginCatalogInstall("game", "library", [" a "], "source")
            compare(f.proton.calls, [[]])
            compare(f.installFacade.calls, [])
            f.core.protonReady = true
            f.flow.beginCatalogInstall("game", "library", [" a "], "source")
            compare(f.installFacade.calls, [["game", "source", "library", ["a"]]])
        }
        function test_install_source_dispatch() {
            const f = install()
            f.flow.beginCatalogInstall("game", null, [" a ", ""], "")
            f.flow.beginCatalogInstall("game", "library", undefined, "plugin")
            compare(f.installFacade.calls, [["game", "", ["a"]], ["game", "plugin", "library", []]])
        }
        function test_install_page_callbacks_and_fallback_sheets() {
            const f = install()
            const page = make(pageComponent)
            f.stack.currentItem = page
            f.flow.sourceChosen("base", "offer", "plugin", "Game")
            f.flow.addonsConfirmed("base", "Game", ["dlc"])
            compare(page.calls, [["source", "offer", "plugin"], ["addons", ["dlc"]]])
            compare(f.location.calls, [])
            compare(f.installFacade.calls, [])
            f.stack.currentItem = null
            f.installFacade.locationChoice = true
            f.flow.sourceChosen("base", "offer", "plugin", "Game")
            f.flow.sourceChosen("base", "", "", "Game")
            f.flow.addonsConfirmed("base", "Game", [])
            f.core.catalogAddons = [{}]
            f.flow.addonsConfirmed("base", "Game", [])
            f.flow.openInstallPicker("base", "Game", ["dlc"], "plugin")
            compare(f.location.calls, [["offer", "Game", [], false, "plugin"],
                                      ["base", "Game", [], false, ""],
                                      ["base", "Game", [], false, "details-source"],
                                      ["base", "Game", [], true, "details-source"],
                                      ["base", "Game", ["dlc"], true, "plugin"]])
            f.installFacade.locationChoice = false
            f.core.needsProton = true
            // ODD: the source-picker fallback bypasses the Proton gate used by other installs.
            f.flow.sourceChosen("base", "offer", "plugin", "Game")
            f.flow.addonsConfirmed("base", "Game", ["dlc"])
            compare(f.installFacade.calls, [["base", "plugin", "", []]])
            compare(f.proton.calls, [[]])
        }
        function test_install_lazy_sheet_wiring() {
            const f = install()
            compare(f.flow.locationSheet.active, false)
            compare(f.flow.addonSheet.active, false)
            f.flow.sourceSheet.openForEntry("base", "Game")
            compare(f.flow.sourceSheet.calls, [["base", "Game"]])
            f.installFacade.locationChoice = true
            f.flow.sourceSheet.sourceChosen("base", "offer", "plugin", "Game")
            compare(f.flow.locationSheet.active, true)
            compare(f.location.calls, [["offer", "Game", [], false, "plugin"]])
            f.flow.locationSheet.item.backToAddons("base", "Game", ["discarded"])
            compare(f.flow.addonSheet.active, true)
            compare(f.flow.addonSheet.item.calls, [["base", "Game"]])
            f.flow.addonSheet.item.confirmed("base", "Game", ["dlc"])
            compare(f.location.calls[1], ["base", "Game", ["dlc"], true, "details-source"])
            f.flow.locationSheet.item.installEntry("base", "library", [" dlc "], "plugin")
            compare(f.installFacade.calls, [["base", "plugin", "library", ["dlc"]]])
        }
        function test_navigation_reaches_resident_pages() {
            const stack = make(stackComponent)
            const shell = own(Harness.createNavigation(parent, stack))
            const window = own(Qt.createQmlObject('import QtQml; QtObject { property int mainTabDuration: 0 }', parent))
            const pages = own(Harness.createMainPages(parent, window, shell))
            stack.currentItem = pages
            shell.openCatalogWithQuery("space")
            tryVerify(function() { return pages.catalogBrowsePage && pages.catalogBrowsePage.calls.some(function(call) { return call[0] === "browse" }) })
            compare(pages.catalogBrowsePage.calls.filter(function(call) { return call[0] !== "viewport" }), [["browse", "space"]])
            compare(pages.catalogBrowsePage.browseOnly, true)
            shell.openCatalogSearch()
            tryVerify(function() { return pages.catalogBrowsePage.calls.some(function(call) { return call[0] === "focus" }) })
            compare(pages.catalogBrowsePage.calls.filter(function(call) { return call[0] !== "viewport" }), [["browse", "space"], ["focus"]])
            shell.openSettingsSection("sources", true)
            tryVerify(function() { return pages.settingsScreen && pages.settingsScreen.calls.some(function(call) { return call[0] === "settings" }) })
            compare(pages.settingsScreen.calls.filter(function(call) { return call[0] !== "viewport" }), [["settings", "sources", true]])
        }
        function test_catalog_scroll_and_warmup() {
            const window = own(Qt.createQmlObject('import QtQml; QtObject { property int pageIndex: 0; property int mainTabDuration: 0 }', parent))
            const pages = own(Harness.createMainPages(parent, window))
            compare(pages.activeCatalogPage(), null)
            pages.captureActiveCatalogScroll("ignored")
            pages.restoreActiveCatalogScroll()
            window.pageIndex = 1
            const discover = pages.discoverPage
            verify(discover)
            pages.captureActiveCatalogScroll("game")
            pages.restoreActiveCatalogScroll()
            window.pageIndex = 2
            const browse = pages.catalogBrowsePage
            verify(browse)
            pages.captureActiveCatalogScroll(null)
            pages.restoreActiveCatalogScroll()
            pages.fixCatalogViewports()
            compare(discover.calls, [["capture", "game"], ["restore"], ["viewport"]])
            compare(browse.calls, [["capture", ""], ["restore"], ["viewport"]])
            pages.warmCatalogLoaders()
            window.pageIndex = 0
            compare(pages.discoverPage, discover)
            compare(pages.catalogBrowsePage, browse)
        }
        function test_navigation_data() {
            return [{ tag: "browse", method: "openCatalogWithQuery", args: ["space"], index: 2, target: "catalogBrowsePage", call: ["browse", "space"] },
                    { tag: "empty", method: "openCatalogWithQuery", args: [null], index: 2, target: "catalogBrowsePage", call: ["browse", ""] },
                    { tag: "search", method: "openCatalogSearch", args: [], index: 2, target: "catalogBrowsePage", call: ["focus"] },
                    { tag: "settings", method: "openSettingsSection", args: ["sources", true], index: 6, target: "settingsScreen", call: ["settings", "sources", true] }]
        }
        function test_navigation(data) {
            const stack = make(stackComponent)
            const shell = own(Harness.createNavigation(parent, stack))
            const page = make(pageComponent)
            shell[data.method].apply(shell, data.args)
            compare(shell.pageIndex, data.index)
            compare(shell.detailsGameId, "")
            compare(stack.rootVisits, 1)
            compare(page.calls, [])
            Qt.callLater(function() { stack.currentItem = {}; stack.currentItem[data.target] = page })
            tryCompare(page, "calls", [data.call])
            wait(30)
            compare(page.calls, [data.call])
        }
        function test_navigation_retry_limit() {
            const stack = make(stackComponent)
            const shell = own(Harness.createNavigation(parent, stack))
            for (const method of ["openCatalogWithQuery", "openCatalogSearch", "openSettingsSection"]) {
                let reads = 0
                stack.currentItem = { get catalogBrowsePage() { reads++; return null },
                                      get settingsScreen() { reads++; return null } }
                shell[method]()
                tryVerify(function() { return reads >= 31 })
                compare(reads, 31)
                wait(30)
                compare(reads, 31)
            }
        }
    }
}
