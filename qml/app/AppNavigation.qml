import QtQml

QtObject {
    id: root

    required property var navigator
    property int pageIndex: 0
    property string detailsGameId: ""

    function goToPage(index) {
        if (navigator.depth > 1)
            navigator.navigateToRoot()

        root.detailsGameId = ""
        root.pageIndex = index
        // Tab opacity crossfade can leave Discover/Catalog scrolled under the clip.
        Qt.callLater(function () {
            if (navigator.currentItem && navigator.currentItem.fixCatalogViewports)
                navigator.currentItem.fixCatalogViewports()
        })
    }

    function retryPageAction(pageName, action, maxAttempt) {
        function tryAction(attempt) {
            const pages = navigator.currentItem
            const page = pages && pages[pageName]
            if (page && action(page) !== false)
                return
            if (attempt < maxAttempt)
                Qt.callLater(function () { tryAction(attempt + 1) })
        }
        Qt.callLater(function () { tryAction(0) })
    }

    // Discover "All games" / search / filters → Catalog tab in the rail.
    function openCatalogWithQuery(query) {
        root.goToPage(2)
        retryPageAction("catalogBrowsePage", function (page) { page.showBrowseAll(query || "") }, 30)
    }

    function openSettingsSection(sectionId, createSource) {
        root.goToPage(6)
        retryPageAction("settingsScreen", function (screen) { screen.open(sectionId, createSource) }, 30)
    }

    // The rail's search pill and Ctrl+K: open the catalog with the search field focused.
    function openCatalogSearch() {
        root.goToPage(2)
        retryPageAction("catalogBrowsePage", function (page) {
            if (!page.focusSearch)
                return false
            page.focusSearch()
        }, 30)
    }
}
