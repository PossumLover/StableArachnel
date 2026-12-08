import QtQuick

Item {
    property var calls: []
    property var installEntry
    signal backToAddons(string entryId, string title, var selectedAddonIds)
    function openForEntry() { calls.push(Array.prototype.slice.call(arguments)) }
}
