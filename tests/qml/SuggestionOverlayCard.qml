import QtQuick

Item {
    property string friendName: ""
    property string gameId: ""
    property string gameTitle: ""
    property string fallbackCoverUrl: ""
    signal openRequested(string gameId)
    signal dismissed()
    visible: gameId.length > 0
}
