import QtQuick

Item {
    property var calls: []
    signal confirmed(string entryId, string title, var selectedAddonIds)
    function openForEntry() { calls.push(Array.prototype.slice.call(arguments)) }
}
