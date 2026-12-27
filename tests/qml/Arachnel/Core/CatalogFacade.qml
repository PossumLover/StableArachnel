pragma Singleton
import QtQml

QtObject {
    signal catalogAddonsReady(string id)
    property bool delayDlc: false
    function ensureCatalogAddons(id) { return !delayDlc }
    signal entryMetadataChanged(string entryId)
    function requestCatalogCover(id) {}
    property int detailCalls: 0
    signal catalogCountsChanged()
    property int catalogActiveFilterCount: 0
    property int catalogTypeFilter: -1
    property int catalogSizeFilter: 0
    property int catalogRecencyFilter: 0
    property bool catalogHasAddonsFilter: false
    property string catalogGenreFilter: ""
    property int catalogPlayModeFilter: 0
    property var hiddenCatalogSourceIds: []
    property var availableCatalogGenres: ["Action", "Strategy", "Puzzle"]
    property var catalogGenreCounts: ({"": 1200, Action: 900, Strategy: 30, Puzzle: 2})
    property bool catalogLoading: false
    property bool catalogPartial: false
    function entryDetails(id) { detailCalls++; return { sourceId: "details-source" } }
    function catalogGenreLabel(genre) { return genre }
}
