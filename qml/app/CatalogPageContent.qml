import QtQuick
import QtQuick.Controls

import Arachnel.Core 1.0
import Qcm.Material as MD

Item {
    id: content

    required property var page
    required property var prefs

    property alias searchText: catalogStickyToolbar.searchText

    function discoverGo(delta) { discoverFeed.go(delta) }
    function focusSearch() {
        catalogStickyToolbar.focusSearch()
    }
    property alias gridContentY: catalogScrollViews.gridContentY
    property alias listContentY: catalogScrollViews.listContentY

    readonly property real currentContentY: page.discoveryMode
                                            ? discoveryFlick.contentY
                                            : (page.listViewMode
                                               ? catalogScrollViews.listContentY
                                               : catalogScrollViews.gridContentY)

    function clampDiscoveryScroll() {
        if (!discoveryFlick.visible)
            return
        // Stack / tab transitions can leave contentY past the top and clip the
        // discovery hero under the pane edge.
        const maxY = Math.max(0, discoveryFlick.contentHeight - discoveryFlick.height)
        if (!Number.isFinite(discoveryFlick.contentY) || discoveryFlick.contentY < 0)
            discoveryFlick.contentY = 0
        else if (discoveryFlick.contentY > maxY)
            discoveryFlick.contentY = maxY
        discoveryFlick.returnToBounds()
    }

    function fixViewport() {
        clampDiscoveryScroll()
        Qt.callLater(clampDiscoveryScroll)
    }

    function resetScroll() {
        catalogScrollViews.scrollToTop()
        discoveryFlick.contentY = 0
    }

    function restoreScroll(listMode, value) {
        catalogScrollViews.restoreContentY(value)
        Qt.callLater(function () {
            catalogScrollViews.restoreContentY(value)
            Qt.callLater(function () { catalogScrollViews.restoreContentY(value) })
        })
    }

    function firstVisibleRow() {
        const view = catalogScrollViews.activeView()
        if (!view)
            return 0
        return catalogScrollViews.firstVisibleRow(view)
    }

    function restoreBrowsePlace(entryId, row, contentY, listMode) {
        let attempt = 0
        function apply() {
            if (page.discoveryMode) {
                discoveryFlick.contentY = contentY || 0
                content.clampDiscoveryScroll()
                return true
            }
            // Exact viewport first. Do NOT fall back to jumpToRow while contentY
            // is still pending layout - that pins the game to the top of the screen.
            if (contentY > 0) {
                if (catalogScrollViews.restoreContentY(contentY))
                    return true
                if (attempt < 20)
                    return false
            }
            if (entryId && entryId.length) {
                const idx = Core.catalog.indexOfEntry(entryId)
                if (idx >= 0 && catalogScrollViews.jumpToRow(idx, false))
                    return true
            }
            if (row >= 0 && catalogScrollViews.jumpToRow(row, false))
                return true
            return !(contentY > 0 || (entryId && entryId.length) || row >= 0)
        }
        function tick() {
            if (apply())
                return
            if (++attempt > 24)
                return
            Qt.callLater(tick)
        }
        tick()
    }

    function pickRandomFromShelves() {
        const shelves = [
            CatalogFacade.catalogDiscovery.onFireShelf,
            CatalogFacade.catalogDiscovery.friendsShelf,
            CatalogFacade.catalogDiscovery.newShelf
        ]
        const pool = []
        for (let s = 0; s < shelves.length; ++s) {
            const shelf = shelves[s]
            if (!shelf || shelf.count <= 0)
                continue
            for (let i = 0; i < shelf.count; ++i)
                pool.push(shelf.entryInfo(i))
        }
        if (!pool.length)
            return
        const pick = pool[Math.floor(Math.random() * pool.length)]
        if (pick && pick.entryId)
            page.openGame(pick.entryId)
    }

    readonly property bool discoveryShelvesEmpty:
        CatalogFacade.catalogDiscovery.onFireShelf.count === 0
        && CatalogFacade.catalogDiscovery.friendsShelf.count === 0
        && CatalogFacade.catalogDiscovery.newShelf.count === 0
    readonly property bool discoveryShowSkeleton: CatalogFacade.catalogDiscovery.loading
                                                  || (CatalogFacade.catalogLoading && discoveryShelvesEmpty)
    readonly property bool discoveryNoFeed: !CatalogFacade.catalogDiscovery.feedLoaded
                                            && !CatalogFacade.catalogDiscovery.loading
                                            && !CatalogFacade.catalogLoading
    readonly property bool discoveryEmptyShelves: CatalogFacade.catalogDiscovery.feedLoaded
                                                  && discoveryShelvesEmpty
                                                  && !CatalogFacade.catalogDiscovery.loading
                                                  && !CatalogFacade.catalogLoading

    readonly property bool docked: width >= 920
    CatalogGenreNavigation { id: genreNavigation }

    // An opaque reading surface under the rail and results, so the window's meadow
    // illustration never shows through beside the genre panel or behind card captions.
    Rectangle {
        anchors.fill: parent
        radius: MD.Token.shape.corner.extra_large
        color: MD.Token.color.surface
        visible: !page.discoveryMode && !page.catalogEmpty
    }

    Item {
        anchors.fill: parent
        visible: !page.noSources

        Loader {
            id: rail
            anchors.left: parent.left
            anchors.leftMargin: page.pageMargin
            anchors.top: catalogStickyToolbar.top
            anchors.bottom: parent.bottom
            anchors.bottomMargin: page.pageMargin
            width: 256
            active: content.docked && !page.discoveryMode
            visible: active
            sourceComponent: CatalogBrowsePanel { page: content.page; navigation: genreNavigation }
        }

        Popup {
            id: chooser
            property bool startWithFilters: false
            property Item opener
            function showFilters(refine, button) {
                opener = button
                startWithFilters = refine
                open()
            }
            onClosed: if (opener && opener.visible) opener.forceActiveFocus()
            anchors.centerIn: parent
            width: Math.min(400, parent.width - 32)
            height: Math.min(660, parent.height - 32)
            font.family: allGenresButton.font.family
            modal: true
            focus: true
            padding: 0
            background: Item {}
            closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
            contentItem: Loader {
                active: chooser.visible
                sourceComponent: CatalogBrowsePanel {
                    page: content.page
                    navigation: genreNavigation
                    compact: true
                    refining: chooser.startWithFilters
                    onDismissed: chooser.close()
                }
            }
            Connections {
                target: content
                function onDockedChanged() { if (content.docked) chooser.close() }
            }
        }

        CatalogStickyToolbar {
            id: catalogStickyToolbar
            anchors.top: parent.top
            anchors.left: rail.visible ? rail.right : parent.left
            anchors.right: parent.right
            anchors.leftMargin: page.pageMargin
            anchors.rightMargin: page.pageMargin + catalogScrollViews.scrubberWidth
            anchors.topMargin: page.pageMargin
            z: 4
            layer.enabled: true
            visible: !page.discoveryMode
            height: visible ? implicitHeight : 0
            page: content.page
            pageMargin: page.pageMargin
        }

        Flow {
            id: shortcuts
            anchors.left: catalogStickyToolbar.left
            anchors.right: catalogStickyToolbar.right
            anchors.top: catalogStickyToolbar.bottom
            visible: !content.docked && !page.discoveryMode
            height: visible ? implicitHeight : 0
            spacing: MD.Token.spacing.small
            Repeater {
                model: shortcuts.visible ? genreNavigation.primary.slice(0, 3) : []
                MD.FilterChip {
                    required property string modelData
                    text: CatalogFacade.catalogGenreLabel(modelData)
                    checked: CatalogFacade.catalogGenreFilter === modelData
                    checkable: false
                    onClicked: CatalogFacade.catalogGenreFilter = checked ? "" : modelData
                }
            }
            MD.Button {
                id: allGenresButton
                text: qsTr("All genres")
                mdState.type: MD.Enum.BtText
                onClicked: chooser.showFilters(false, allGenresButton)
            }
        }

        CatalogScrollHeader {
            id: tools
            visible: !page.discoveryMode
            anchors.left: rail.visible ? rail.right : parent.left
            anchors.leftMargin: page.pageMargin
            anchors.right: parent.right
            anchors.rightMargin: page.pageMargin
            anchors.top: shortcuts.bottom
            showPanelButton: !content.docked
            hasSelection: !page.noSourceSelected
            listViewMode: page.listViewMode
            sortOptions: page.sortOptions
            onFilterRequested: button => chooser.showFilters(true, button)
            onViewModeChangeRequested: mode => content.prefs.viewMode = mode
            onRefreshRequested: CatalogFacade.refreshSelectedCatalogs()
            onSortModeRequested: mode => page.applySortMode(mode)
        }

        Item {
            id: catalogScrollClip
            anchors.top: page.discoveryMode ? parent.top : tools.bottom
            anchors.topMargin: page.discoveryMode ? page.pageMargin
                                                 : MD.Token.spacing.small
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.leftMargin: rail.visible ? rail.x + rail.width : 0
            clip: true

            // Plain Flickable + Column (not ListView). ListView + JS-array model
            // dropped shelf rows after tab/stack transitions; nested non-interactive
            // ListView previously left contentY stuck. Three shelves don't need
            // virtualization - only the horizontal carousels inside each row do.
            DiscoverFeed {
                id: discoverFeed
                anchors.fill: parent
                anchors.leftMargin: page.pageMargin
                anchors.rightMargin: page.pageMargin
                anchors.bottomMargin: page.pageMargin
                visible: page.discoveryMode
                page: content.page
                onOpenGame: function (id) { content.page.openGame(id) }
                onVisibleChanged: if (visible) forceActiveFocus()
            }

            Flickable {
                id: discoveryFlick
                anchors.fill: parent
                visible: false
                clip: true
                contentWidth: width
                contentHeight: discoveryColumn.height
                boundsBehavior: Flickable.StopAtBounds
                pixelAligned: true

                // v2: Discover is the feed below; the old shelves are gone.
                Item { id: discoveryColumn; height: 0 }

                ScrollBar.vertical: MD.ScrollBar {
                    policy: ScrollBar.AsNeeded
                }

                onContentHeightChanged: Qt.callLater(content.clampDiscoveryScroll)
                onHeightChanged: Qt.callLater(content.clampDiscoveryScroll)
                onVisibleChanged: {
                    if (visible)
                        Qt.callLater(content.fixViewport)
                }
            }

            CatalogScrollViews {
                id: catalogScrollViews
                anchors.fill: parent
                visible: !page.discoveryMode
                page: content.page
                pageMargin: page.pageMargin
            }
        }

        Item {
            anchors.fill: catalogScrollClip
            visible: page.catalogEmpty && !page.discoveryMode
            z: 1

            CatalogEmptyResults {
                anchors.fill: parent
                page: content.page
                pageMargin: page.pageMargin
                onChooseSources: button => {
                    if (rail.item)
                        rail.item.refining = true
                    else
                        chooser.showFilters(true, button)
                }
            }
        }
    }

    CatalogNoSourcesPanel {
        anchors.fill: parent
        visible: page.noSources
        page: content.page
        pageMargin: page.pageMargin
    }
}
