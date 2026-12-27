pragma Singleton
import QtQml

QtObject {
    property var dlcRows: []
    property var submitted: []
    function gameDlc(id) { return dlcRows }
    function installGameDlc(id, ids) { submitted = [id].concat(ids); return "job" }
    function canRetryJobInstall(id) { return false }
    function canManualInstallJob(id) { return false }
    property string cacheState: "checking"
    signal torboxCacheChanged()
    function torboxCacheStatus(hash) { return cacheState }
    function checkTorboxCache(id) {}
    property var offerList: []
    function installOffersForEntry(id) { return offerList }
}
