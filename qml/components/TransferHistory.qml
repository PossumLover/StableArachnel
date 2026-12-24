import QtQuick
import QtQuick.Layouts
import Qcm.Material as MD

Rectangle {
    id: root

    required property bool active
    readonly property int capacity: 60
    readonly property bool sampling: active && fresh && visible && enabled && counters.size > 0
    readonly property real currentRate: samples.length ? samples[samples.length - 1] : 0
    readonly property real peakRate: Math.max(0, ...samples)
    property var samples: []
    property var counters: new Map()
    property bool fresh: false
    property real lastSampleMs: 0

    visible: counters.size > 0
    implicitHeight: content.implicitHeight + 2 * MD.Token.spacing.small
    radius: MD.Token.shape.corner.large
    color: MD.Token.color.surface_container

    Accessible.role: Accessible.Graphic
    Accessible.name: qsTr("Download speed")
    Accessible.description: {
        if (!samples.length)
            return qsTr("Measuring download speed…")
        let idle = 0
        for (let i = samples.length - 1; i >= 0 && samples[i] === 0; --i)
            ++idle
        const summary = qsTr("Current %1, peak %2 over the last %3 seconds.")
                .arg(formatRate(currentRate)).arg(formatRate(peakRate)).arg(samples.length)
        return idle ? summary + " " + qsTr("No data received for %1 seconds.").arg(idle) : summary
    }

    function formatRate(rate) {
        const units = ["B", "KB", "MB", "GB", "TB"]
        let unit = 0
        while (rate >= 1024 && unit < units.length - 1) {
            rate /= 1024
            ++unit
        }
        return qsTr("%1 %2/s").arg(rate.toLocaleString(Qt.locale(), "f", unit ? 1 : 0))
                .arg(units[unit])
    }

    // Track individual counters, never the difference between two queue totals.
    // A resumed job may already contain gigabytes when it first appears.
    function addJob(next, job) {
        const bytes = job.bytesDownloaded
        if (job.status !== "downloading" || !job.jobId || !Number.isFinite(bytes) || bytes < 0)
            return
        const key = JSON.stringify([job.jobId, job.createdAt, job.sourceId, job.totalBytes])
        const previous = counters.get(key)
        const continuous = previous && bytes >= previous.bytes && !(previous.restarting && bytes > 0)
        // A reset to zero may be followed by restoring the saved offset.
        const restarting = bytes === 0 && previous && (previous.bytes > 0 || previous.restarting)
        next.set(key, { bytes: bytes, baseline: continuous ? previous.baseline : null,
                        restarting: restarting })
    }

    function updateGroups(groups) {
        if (!active)
            return
        const next = new Map()
        for (const group of groups) {
            addJob(next, group)
            for (const addon of group.addons ?? [])
                addJob(next, addon)
        }
        counters = next
        fresh = true
        if (!next.size) {
            samples = []
            return
        }
        if (sampling) {
            for (const counter of next.values()) {
                if (counter.baseline !== null)
                    return
            }
            reset(Date.now())
        }
    }

    function reset(now) {
        samples = []
        lastSampleMs = now
        for (const counter of counters.values())
            counter.baseline = counter.bytes
    }

    function sample(now) {
        if (!sampling)
            return
        const elapsed = now - lastSampleMs
        // A suspended process or clock correction breaks the one-second scale.
        if (elapsed <= 0 || elapsed > 2500) {
            reset(now)
            return
        }
        if (elapsed < 500)
            return
        let delta = 0
        for (const counter of counters.values()) {
            if (counter.baseline !== null)
                delta += counter.bytes - counter.baseline
            counter.baseline = counter.bytes
        }
        lastSampleMs = now
        samples = samples.slice(1 - capacity).concat(delta * 1000 / elapsed)
    }

    // Freeze the strip on focus loss so the list doesn't shift. On return,
    // wait for the page's first fresh snapshot before starting the clock.
    onSamplingChanged: {
        if (sampling)
            reset(Date.now())
    }
    onActiveChanged: {
        if (!active)
            fresh = false
    }

    Timer {
        interval: 1000
        running: root.sampling
        repeat: true
        onTriggered: root.sample(Date.now())
    }

    RowLayout {
        id: content
        anchors.fill: parent
        anchors.margins: MD.Token.spacing.small
        anchors.leftMargin: MD.Token.spacing.medium
        anchors.rightMargin: MD.Token.spacing.medium
        spacing: MD.Token.spacing.medium

        ColumnLayout {
            Layout.fillWidth: false
            Layout.preferredWidth: 132
            Layout.minimumWidth: 0
            spacing: 0
            MD.Label {
                Layout.fillWidth: true
                text: qsTr("Download speed")
                typescale: MD.Token.typescale.label_medium
                color: MD.Token.color.on_surface_variant
                elide: Text.ElideRight
                Accessible.ignored: true
            }
            MD.Label {
                Layout.fillWidth: true
                text: root.samples.length ? root.formatRate(root.currentRate) : "—"
                typescale: MD.Token.typescale.title_medium
                color: MD.Token.color.primary
                elide: Text.ElideRight
                Accessible.ignored: true
            }
        }

        Item {
            id: plot
            Layout.fillWidth: true
            Layout.minimumWidth: 2 * root.capacity
            Layout.preferredHeight: 36
            clip: true

            Repeater {
                objectName: "speedBars"
                model: root.capacity
                Rectangle {
                    required property int index
                    readonly property int offset: index - root.capacity + root.samples.length
                    readonly property real step: plot.width / root.capacity
                    readonly property real rate: root.samples[offset] ?? 0
                    x: index * step
                    anchors.bottom: parent.bottom
                    width: Math.max(1, step - Math.min(2, step * 0.25))
                    height: Math.max(2, plot.height * rate / Math.max(1, root.peakRate))
                    radius: Math.min(2, width / 2)
                    color: offset < 0 ? MD.Token.color.outline_variant : MD.Token.color.primary
                    opacity: index === root.capacity - 1 ? 1 : 0.7
                }
            }
        }

        ColumnLayout {
            visible: root.width >= 480
            Layout.fillWidth: false
            Layout.preferredWidth: 128
            spacing: 0
            MD.Label {
                Layout.fillWidth: true
                text: qsTr("Last 60 s")
                typescale: MD.Token.typescale.label_medium
                horizontalAlignment: Text.AlignRight
                color: MD.Token.color.on_surface_variant
                elide: Text.ElideRight
                Accessible.ignored: true
            }
            MD.Label {
                Layout.fillWidth: true
                text: root.samples.length ? qsTr("Peak %1").arg(root.formatRate(root.peakRate)) : "—"
                typescale: MD.Token.typescale.label_medium
                horizontalAlignment: Text.AlignRight
                elide: Text.ElideRight
                Accessible.ignored: true
            }
        }
    }
}
