import QtQuick
import QtTest
import Arachnel.Core 1.0
import Qcm.Material as MD

MD.Pane {
    width: 840
    height: 400
    DownloadJobGroupCard { id: card; width: 800 }
    SettingsUpdatesPage { id: settings; anchors.fill: parent }
    TestCase {
        name: "DownloadMetadata"
        when: windowShown

        function test_downloadLimit() {
            const limit = findChild(settings, "downloadLimit")
            compare(limit.currentIndex, 1)
            mouseClick(limit, limit.width - 15, limit.height / 2)
            tryCompare(limit.popup, "visible", true)
            keyClick(Qt.Key_Up)
            keyClick(Qt.Key_Return)
            tryCompare(Core.settings, "maxConcurrentDownloads", 1)
            Core.settings.maxConcurrentDownloads = 2
        }

        function test_progressUsesMemoryOnly() {
            const probes = CatalogFacade.detailCalls
            for (let i = 0; i < 100; ++i) {
                card.group = {entryId: "installed", jobId: "first", progress: i,
                              status: i ? "downloading" : "queued"}
                compare(card.catalogTotalBytes, 2 * 1024 * 1024 * 1024)
            }
            card.group = {entryId: "other", jobId: "second", status: "starting"}
            compare(card.catalogTotalBytes, 512 * 1024 * 1024)
            compare(CatalogFacade.detailCalls, probes)
        }
    }
}
