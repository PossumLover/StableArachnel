import QtQuick
import QtTest
import Qcm.Material as MD

MD.Pane {
    id: host
    width: 640
    height: 160

    Item {
        id: page
        anchors.fill: parent

        TransferHistory {
            id: history
            width: parent.width
            active: true
        }
    }

    TestCase {
        name: "TransferHistory"
        when: windowShown

        function job(id, bytes, status = "downloading") {
            return { jobId: id, status: status, bytesDownloaded: bytes, totalBytes: 1000000000 }
        }

        function tick(elapsed = 1000) {
            history.sample(history.lastSampleMs + elapsed)
        }

        function init() {
            host.width = 640
            page.visible = true
            page.enabled = true
            history.active = true
            history.updateGroups([])
        }

        function test_plotLayout_data() {
            return [{ tag: "wide", width: 900 }, { tag: "compact", width: 360 }]
        }

        function test_plotLayout(data) {
            host.width = data.width
            history.updateGroups([job("game", 100)])
            history.updateGroups([job("game", 300)])
            tick()
            history.updateGroups([job("game", 400)])
            tick()

            const bars = findChild(history, "speedBars")
            const plot = bars.parent
            tryVerify(() => history.width === data.width && plot.width >= data.width * 0.4)
            const peak = bars.itemAt(history.capacity - 2)
            const latest = bars.itemAt(history.capacity - 1)
            verify(peak.x + peak.width <= latest.x)
            compare(peak.height, plot.height)
            compare(latest.height, plot.height / 2)
        }

        function test_ratesAndBound() {
            let bytes = 500000
            history.updateGroups([job("game", bytes)])
            verify(history.sampling)
            compare(history.samples.length, 0)
            bytes += 6000
            history.updateGroups([job("game", bytes)])
            tick(1500)
            compare(history.currentRate, 4000)
            tick()
            compare(history.currentRate, 0)
            compare(history.peakRate, 4000)
            verify(history.Accessible.description.length > 0)
            for (let i = 1; i <= 61; ++i) {
                bytes += i
                history.updateGroups([job("game", bytes)])
                tick()
            }
            compare(history.samples.length, 60)
            compare(history.samples[0], 2)
            compare(history.peakRate, 61)
            compare(history.currentRate, 61)
        }

        function test_parallelJobsAndSharedAddon() {
            const first = job("a", 100)
            const second = job("b", 300)
            const addon = job("dlc", 8000)
            first.addons = [addon]
            second.addons = [addon]
            history.updateGroups([first, second])
            first.bytesDownloaded += 10
            second.bytesDownloaded += 20
            addon.bytesDownloaded += 30
            history.updateGroups([second, first])
            tick()
            compare(history.currentRate, 60)

            first.bytesDownloaded += 15
            addon.status = "paused"
            history.updateGroups([first, job("new", 900000)])
            tick()
            compare(history.currentRate, 15)
        }

        function test_restartAndReplacement() {
            history.updateGroups([job("a", 100)])
            history.updateGroups([job("a", 200)])
            tick()
            compare(history.currentRate, 100)
            history.updateGroups([job("a", 0)])
            history.updateGroups([job("a", 700000)])
            tick()
            compare(history.currentRate, 0)
            history.updateGroups([job("a", 700020)])
            tick()
            compare(history.currentRate, 20)
            history.updateGroups([job("b", 800000)])
            tick()
            compare(history.currentRate, 0)
            const replacement = job("b", 900000)
            replacement.createdAt = "later"
            history.updateGroups([replacement])
            tick()
            compare(history.currentRate, 0)
        }

        function test_idleAndInactive() {
            for (const status of ["paused", "queued", "starting", "metadata", "checking",
                                  "moving", "installing", "seeding", "completed", "failed"]) {
                history.updateGroups([job("a", 100, status)])
                verify(!history.sampling)
                verify(!history.visible)
            }
            history.updateGroups([job("a", 100)])
            page.visible = false
            verify(!history.sampling)
            page.visible = true
            verify(history.sampling)
            page.enabled = false
            verify(!history.sampling)
            page.enabled = true
            history.updateGroups([job("a", 200)])
            tick()
            compare(history.currentRate, 100)
            history.active = false
            verify(!history.sampling)
            history.updateGroups([job("a", 400000)])
            tick()
            compare(history.samples.length, 1)
            history.active = true
            verify(!history.sampling)
            history.updateGroups([job("a", 500000)])
            verify(history.sampling)
            tick()
            compare(history.currentRate, 0)
            history.updateGroups([])
            verify(!history.sampling)
            compare(history.samples.length, 0)
        }

        function test_clockDiscontinuity() {
            history.updateGroups([job("a", 100)])
            history.updateGroups([job("a", 100000)])
            tick(30000)
            compare(history.samples.length, 0)
            history.updateGroups([job("a", 100100)])
            tick(-1000)
            compare(history.samples.length, 0)
            tick()
            compare(history.currentRate, 0)
        }
    }
}
