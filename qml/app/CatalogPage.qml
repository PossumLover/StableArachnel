import QtQuick
import QtQuick.Layouts
import QtQuick.Controls
import QtCore

import Arachnel.Core 1.0
import Qcm.Material as MD

Item {
    id: root

    readonly property int cardWidth: 160
    readonly property int cardHeight: 268
    readonly property int listRowHeight: 80
    readonly property int pageMargin: Appearance.pageMargin
    readonly property int cardRadius: MD.Token.shape.corner.extra_large
    /** Rail width forwarded so screenshot peeks don't render over the nav rail. */
    property real peekLeftEdge: 0
    readonly property bool noSources: Core.sources.enabledCount === 0
    readonly property bool noSourceSelected: Array.from(CatalogFacade.activeCatalogSourceIds)
                                               .every(id => CatalogFacade.hiddenCatalogSourceIds.includes(id))
    readonly property bool catalogEmpty: root.noSourceSelected || Core.catalog.count === 0
    readonly property bool listViewMode: catalogPrefs.viewMode === 1

    readonly property var sortOptions: [
        { mode: 0, label: qsTr("Recently uploaded") },
        { mode: 1, label: qsTr("Oldest first") },
        { mode: 2, label: qsTr("Title A-Z") },
        { mode: 3, label: qsTr("Title Z-A") },
        { mode: 4, label: qsTr("Portable first") },
        { mode: 5, label: qsTr("Non-portable first") },
        { mode: 6, label: qsTr("Largest first") },
        { mode: 7, label: qsTr("Smallest first") }
    ]

    readonly property var typeFilterLabels: ({
        "-1": qsTr("All"),
        "0": qsTr("Portable"),
        "1": qsTr("Installer"),
        "2": qsTr("Online fix")
    })
    readonly property var sizeFilterLabels: ({
        "0": qsTr("Any size"),
        "1": qsTr("< 1 GB"),
        "2": qsTr("1-5 GB"),
        "3": qsTr("5-20 GB"),
        "4": qsTr("20+ GB")
    })
    readonly property var recencyFilterLabels: ({
        "0": qsTr("Any time"),
        "1": qsTr("Last 7 days"),
        "2": qsTr("Last 30 days"),
        "3": qsTr("Last 90 days"),
        "4": qsTr("Last year")
    })
    readonly property var playModeFilterLabels: ({
        "0": qsTr("Any players"),
        "1": qsTr("Single-player"),
        "2": qsTr("Multiplayer")
    })

    property string searchQuery: ""
    property real savedGridScrollY: 0
    property real savedListScrollY: 0
    property bool restoringFilters: false
    /** When true (Catalog tab), always show the full game list - never discovery shelves. */
    property bool browseOnly: false
    property bool browseAllMode: false
    // Defaults false so GridView can't bind 100k rows while Loader properties
    // (enabled / browseOnly) are still at Item defaults.
    property bool catalogModelReady: false
    // Search results arrive asynchronously: go back to the top once the new rows are in,
    // otherwise the old scroll offset points into a different list.
    property bool resetScrollOnResults: false

    readonly property bool discoveryMode: !root.browseOnly
                                         && !root.browseAllMode
                                         && root.searchQuery.length === 0
                                         && !root.noSources
                                         && !root.noSourceSelected

    signal openGame(string entryId)
    signal openSettings()
    signal addSourceRequested()
    /** Discover tab: open the Catalog tab (optionally with a search query). */
    signal openFullCatalog(string searchQuery)

    Settings {
        id: catalogPrefs
        category: "catalog"
        property int sortMode: 0
        property int viewMode: 0
        property int typeFilter: -1
        property int sizeFilter: 0
        property int recencyFilter: 0
        property bool hasAddonsFilter: false
        property string genreFilter: ""
        property string excludedGenres: ""
        property int playModeFilter: 0
    }

    function applySortMode(mode) {
        if (Core.catalog.sortMode === mode)
            return
        catalogPrefs.sortMode = mode
        root.resetScrollOnResults = true
        CatalogFacade.applyCatalogPresentation(mode, CatalogFacade.catalogTypeFilter, CatalogFacade.catalogSizeFilter,
                                      CatalogFacade.catalogRecencyFilter, CatalogFacade.catalogHasAddonsFilter,
                                      CatalogFacade.catalogGenreFilter, CatalogFacade.catalogPlayModeFilter)
        resetScroll()
    }

    function persistCatalogFilters() {
        if (root.restoringFilters)
            return
        catalogPrefs.typeFilter = CatalogFacade.catalogTypeFilter
        catalogPrefs.sizeFilter = CatalogFacade.catalogSizeFilter
        catalogPrefs.recencyFilter = CatalogFacade.catalogRecencyFilter
        catalogPrefs.hasAddonsFilter = CatalogFacade.catalogHasAddonsFilter
        catalogPrefs.genreFilter = CatalogFacade.catalogGenreFilter
        catalogPrefs.excludedGenres = Core.catalog.excludedGenres.join(",")
        catalogPrefs.playModeFilter = CatalogFacade.catalogPlayModeFilter
    }

    function restoreCatalogFilters() {
        root.restoringFilters = true
        Core.catalog.excludedGenres = catalogPrefs.excludedGenres.split(",")
        CatalogFacade.applyCatalogPresentation(catalogPrefs.sortMode, catalogPrefs.typeFilter, catalogPrefs.sizeFilter,
                                      catalogPrefs.recencyFilter, catalogPrefs.hasAddonsFilter,
                                      catalogPrefs.genreFilter, catalogPrefs.playModeFilter)
        catalogPrefs.genreFilter = CatalogFacade.catalogGenreFilter
        catalogPrefs.excludedGenres = Core.catalog.excludedGenres.join(",")
        root.restoringFilters = false
    }

    function ensureValidSource() {
        // Drops disabled chips and auto-selects the first enabled source if none left.
        CatalogFacade.pruneDisabledCatalogSources()
    }

    function resetScroll() { catalogContent.resetScroll() }
    // Dev (--memtour): step the Discover feed like the mouse wheel does.
    function discoverGo(delta) { catalogContent.discoverGo(delta) }

    function focusSearch() { catalogContent.focusSearch() }

    function fixViewport() { catalogContent.fixViewport() }

    function saveAndResetScroll() {
        // Save current scroll position of the view that's currently visible
        if (!root.listViewMode) {
            // Currently in grid mode, save grid scroll
            root.savedGridScrollY = catalogContent.gridContentY
        } else {
            // Currently in list mode, save list scroll
            root.savedListScrollY = catalogContent.listContentY
        }
    }

    function restoreScroll() {
        // Restore scroll position to the view that's now visible
        // Use a longer delay to ensure the view has fully updated
        Qt.callLater(function() {
            Qt.callLater(function() {
                if (root.listViewMode) {
                    // Switched to list mode, restore list scroll
                    catalogContent.listContentY = root.savedListScrollY
                } else {
                    // Switched to grid mode, restore grid scroll
                    catalogContent.gridContentY = root.savedGridScrollY
                }
            })
        })
    }

    // StackView push can zero contentY. Restore the exact offset so the opened
    // game stays mid-viewport (jumpToRow is only a fallback).
    property real savedBrowseScrollY: 0
    property int savedBrowseRow: -1
    property string savedBrowseEntryId: ""
    property bool hasBrowseScroll: false

    function captureBrowseScroll(entryId) {
        if (entryId && entryId.length)
            root.savedBrowseEntryId = entryId
        let y = 0
        if (root.discoveryMode)
            y = catalogContent.currentContentY
        else if (root.listViewMode)
            y = catalogContent.listContentY
        else
            y = catalogContent.gridContentY
        const row = catalogContent.firstVisibleRow()
        // Don't replace a real offset with 0 after StackView already wiped contentY.
        if (root.hasBrowseScroll && y <= 0 && root.savedBrowseScrollY > 0) {
            root.hasBrowseScroll = true
            return
        }
        root.savedBrowseScrollY = y
        root.savedBrowseRow = row
        root.hasBrowseScroll = true
    }

    function restoreBrowseScroll() {
        if (!root.hasBrowseScroll)
            return
        catalogContent.restoreBrowsePlace(root.savedBrowseEntryId, root.savedBrowseRow,
                                          root.savedBrowseScrollY, root.listViewMode)
    }

    function applyCatalogSearch(query) {
        if (!CatalogFacade.activeCatalogSourceIds.length)
            return
        // Discover tab: searching belongs in the full Catalog tab.
        if (!root.browseOnly && query.length > 0) {
            root.searchQuery = ""
            catalogContent.searchText = ""
            root.openFullCatalog(query)
            return
        }
        root.searchQuery = query
        if (root.browseOnly) {
            root.browseAllMode = true
        } else if (query.length > 0) {
            root.browseAllMode = true
        } else if (CatalogFacade.catalogActiveFilterCount === 0) {
            root.browseAllMode = false
        }
        CatalogFacade.applyCatalogSearch(query)
        root.resetScrollOnResults = true
        catalogContent.resetScroll()
    }

    function showBrowseAll(query) {
        root.browseAllMode = true
        const q = query || ""
        if (!q && CatalogFacade.catalogActiveFilterCount > 0)
            CatalogFacade.clearCatalogFilters()
        root.searchQuery = q
        catalogContent.searchText = q
        CatalogFacade.applyCatalogSearch(q)
        root.resetScrollOnResults = true
        catalogContent.resetScroll()
    }

    Component.onCompleted: {
        if (root.browseOnly) {
            root.restoreCatalogFilters()
            root.browseAllMode = true
        } else if (Core.catalog.sortMode !== catalogPrefs.sortMode)
            root.applySortMode(catalogPrefs.sortMode)
        CatalogFacade.prefetchCatalogCounts()
        if (CatalogFacade.activeCatalogSourceIds.length === 0)
            root.ensureValidSource()
        if (CatalogFacade.catalogDiscovery && !root.browseOnly)
            CatalogFacade.catalogDiscovery.refresh()
        Qt.callLater(function () { root.catalogModelReady = true })
    }

    Connections {
        target: CatalogFacade
        function onActiveCatalogSourceIdsChanged() {
            catalogContent.resetScroll()
        }
        function onCatalogFiltersChanged() {
            if (!root.browseOnly)
                return
            root.persistCatalogFilters()
            root.resetScrollOnResults = true
            catalogContent.resetScroll()
        }
    }

    Connections {
        target: Core.catalog
        function onModelReset() {
            if (!root.resetScrollOnResults)
                return
            root.resetScrollOnResults = false
            Qt.callLater(catalogContent.resetScroll)
        }
    }

    Connections {
        target: Core.sources
        function onSourcesChanged() {
            root.ensureValidSource()
        }
    }

    onListViewModeChanged: {
        saveAndResetScroll()
        restoreScroll()
    }

    CatalogPageContent {
        id: catalogContent
        anchors.fill: parent
        page: root
        prefs: catalogPrefs
    }
}
