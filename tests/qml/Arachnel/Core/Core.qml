pragma Singleton
import QtQml

QtObject {
    property QtObject libraryView: QtObject {
        property string search: ""
        property string playStatus: ""
        property int sortMode: 0
    }
    property QtObject catalog: QtObject {
        property int sortMode: 0
        property int count: 100
    }
    property var sources: []
    property QtObject settings: QtObject {
        property bool hideAdultGames: true
        signal debridChanged()
        property string torboxApiKey: ""
        property bool torboxEnabled: false
        property bool torboxChecking: false
        property string torboxStatus: ""
        function checkTorboxConnection() { torboxStatus = "Connected to TorBox" }
    }
    function openExternalUrl(url) {}
}
