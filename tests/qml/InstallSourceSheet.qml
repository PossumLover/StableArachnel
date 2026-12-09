import QtQuick

Item {
    property var calls: []
    signal sourceChosen(string entryId, string offerEntryId, string sourceId, string title)
    function openForEntry() { calls.push(Array.prototype.slice.call(arguments)) }
}
