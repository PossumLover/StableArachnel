import QtQuick

Item {
    property var calls: []
    property bool browseOnly: false
    property bool browseAllMode: true
    property real peekLeftEdge: 0
    signal openGame(string id)
    signal openCatalog()
    signal openDownloads()
    signal openSettings()
    signal addSourceRequested()
    signal openFullCatalog(string query)
    function captureBrowseScroll(entry) { calls.push(["capture", entry]) }
    function restoreBrowseScroll() { calls.push(["restore"]) }
    function fixViewport() { calls.push(["viewport"]) }
    function showBrowseAll(query) { calls.push(["browse", query]) }
    function focusSearch() { calls.push(["focus"]) }
    function open(section, createSource) { calls.push(["settings", section, createSource]) }
}
