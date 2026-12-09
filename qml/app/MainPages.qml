import QtQuick
import QtQuick.Controls
import Qcm.Material as MD

Item {
    id: mainPages

    required property var window
    required property var navigation
    required property real peekLeftEdge

    // Always follow the window rail index. Writing this property used to
    // break the binding and leave Discover visible while Catalog was selected.
    readonly property int pageIndex: navigation.pageIndex
    // Loader.item — null until Catalog tab is opened once.
    readonly property var catalogBrowsePage: catalogBrowseLoader.item
    readonly property var settingsScreen: settingsLoader.item
    readonly property var discoverPage: discoverLoader.item

    component TabFade: Behavior {
        NumberAnimation {
            duration: window.mainTabDuration
            easing: AppMotion.emphasizedDecelerate
        }
    }

    transformOrigin: Item.Center

    function activeCatalogPage() {
        if (mainPages.pageIndex === 1)
            return discoverLoader.item
        if (mainPages.pageIndex === 2)
            return catalogBrowseLoader.item
        return null
    }

    function captureActiveCatalogScroll(entryId) {
        const page = mainPages.activeCatalogPage()
        if (page && page.captureBrowseScroll)
            page.captureBrowseScroll(entryId || "")
    }

    function restoreActiveCatalogScroll() {
        const page = mainPages.activeCatalogPage()
        if (page && page.restoreBrowseScroll)
            page.restoreBrowseScroll()
    }

    function fixCatalogViewports() {
        for (let i = 0; i < children.length; ++i) {
            const child = children[i]
            if (child && child.fixViewport)
                child.fixViewport()
            if (child && child.item && child.item.fixViewport)
                child.item.fixViewport()
        }
    }

    function warmCatalogLoaders() {
        // Warm disabled pages without replacing the loader's activation binding.
        discoverLoader.keepAlive = true
        catalogBrowseLoader.keepAlive = true
    }

    StackView.onStatusChanged: {
        if (StackView.status === StackView.Active) {
            opacity = 1
            scale = 1
            Qt.callLater(function () {
                mainPages.fixCatalogViewports()
                mainPages.restoreActiveCatalogScroll()
            })
        }
    }

    // Soft opacity crossfade only. Scale on mounted Flickables (Discover
    // shelves) throws contentY under the pane clip after tab switches.
    LibraryPage {
        anchors.fill: parent
        opacity: mainPages.pageIndex === 0 ? 1 : 0
        visible: opacity > 0
        enabled: mainPages.pageIndex === 0 && opacity > 0.99
        onOpenGame: function (id) { window.openGameDetails(id, false) }
        onOpenCatalog: navigation.goToPage(2)
        onOpenDownloads: navigation.goToPage(5)
        onOpenSettings: navigation.openSettingsSection("", false)
        onAddSourceRequested: navigation.openSettingsSection("plugins", false)

        TabFade on opacity {}
    }

    component CatalogTab: ResidentPageLoader {
        required property int tabIndex
        anchors.fill: parent
        requested: mainPages.pageIndex === tabIndex
        // A faded-out page must not stay visible: its shimmer animations would keep the
        // scene graph rendering ~140 frames/s while the app is idle.
        visible: status === Loader.Ready && opacity > 0
        opacity: mainPages.pageIndex === tabIndex ? 1 : 0
        sourceComponent: Component {
            CatalogPage {
                anchors.fill: parent
                browseOnly: tabIndex === 2
                peekLeftEdge: mainPages.peekLeftEdge
                enabled: mainPages.pageIndex === tabIndex
                onOpenGame: function (id) { window.openGameDetails(id, true) }
                onOpenSettings: navigation.openSettingsSection("", false)
                onAddSourceRequested: navigation.openSettingsSection("plugins", false)
                onOpenFullCatalog: function (query) {
                    if (tabIndex === 1) {
                        browseAllMode = false
                        navigation.openCatalogWithQuery(query)
                    }
                }
            }
        }
        TabFade on opacity {}
    }

    CatalogTab { id: discoverLoader; tabIndex: 1 }
    CatalogTab { id: catalogBrowseLoader; tabIndex: 2 }

    // Building a CatalogPage takes over a second (async, time-sliced), so a first click on
    // the Catalog tab used to show an empty page for that long. Build that page in the
    // background shortly after startup instead; it only binds the model once enabled.
    // Discover stays lazy: its shelves load covers, which costs ~25 MB nobody asked for.
    Timer {
        id: catalogPreloadTimer
        interval: 1500
        running: true
        onTriggered: catalogBrowseLoader.keepAlive = true
    }

    Loader {
        id: settingsLoader
        anchors.fill: parent
        property bool keepAlive: false
        active: mainPages.pageIndex === 6 || keepAlive
        visible: status === Loader.Ready && opacity > 0
        opacity: mainPages.pageIndex === 6 ? 1 : 0
        onLoaded: keepAlive = true
        sourceComponent: Component {
            SettingsScreen {
                enabled: mainPages.pageIndex === 6
            }
        }

        TabFade on opacity {}
    }

    BookmarksPage {
        anchors.fill: parent
        opacity: mainPages.pageIndex === 4 ? 1 : 0
        visible: opacity > 0
        enabled: mainPages.pageIndex === 4 && opacity > 0.99
        onOpenGame: function (id) { window.openGameDetails(id, true) }
        onOpenCatalog: navigation.goToPage(2)

        TabFade on opacity {}
    }

    DownloadsPage {
        anchors.fill: parent
        opacity: mainPages.pageIndex === 5 ? 1 : 0
        visible: opacity > 0
        enabled: mainPages.pageIndex === 5 && opacity > 0.99
        onOpenGame: function (id) { window.openGameDetails(id, false) }
        onOpenCatalog: navigation.goToPage(2)

        TabFade on opacity {}
    }

    FriendsPage {
        anchors.fill: parent
        opacity: mainPages.pageIndex === 3 ? 1 : 0
        visible: opacity > 0
        enabled: mainPages.pageIndex === 3 && opacity > 0.99
        onOpenGame: function (id) { window.openGameDetails(id, true) }
        onOpenSettings: navigation.openSettingsSection("friends", false)

        TabFade on opacity {}
    }
}
