pragma Singleton
import QtQml

QtObject {
    function canRetryJobInstall(id) { return false }
    function canManualInstallJob(id) { return false }
    property string cacheState: "checking"
    signal torboxCacheChanged()
    function torboxCacheStatus(hash) { return cacheState }
    function checkTorboxCache(id) {}
    property var offerList: []
    function installOffersForEntry(id) { return offerList }
}
