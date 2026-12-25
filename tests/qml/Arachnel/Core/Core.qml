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
        property bool artituxEnabled: false
        signal debridChanged()
        property string torboxApiKey: ""
        property bool torboxEnabled: false
        property bool torboxChecking: false
        property string torboxStatus: ""
        function checkTorboxConnection() { torboxStatus = "Connected to TorBox" }
    }
    property QtObject artitux: QtObject {
        property bool available: false
        property string wrapperPath: ""
        property string version: ""
        property string targetVersion: "1.1.10"
        property bool cancellable: true
        property string kernelModuleState: "missing"
        function requested(mode, flagged, enabled) {
            return mode === "on" || (mode !== "off" && enabled && flagged)
        }
        function installKernelModule() {}
        function removeKernelModule() {}
        property bool busy: false
        property string action: ""
        property string statusText: ""
        property string errorText: ""
        property var checks: []
        property bool checked: false
        property bool ready: false
        property bool sysrootRecommended: false
        property string report: ""
        function refresh() {}
        function installOrUpdate() {}
        function generateSysroot() {}
        function cancel() {}
    }
    function openExternalUrl(url) {}
}
