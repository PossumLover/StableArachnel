import QtQuick
import QtQuick.Layouts

import Arachnel.Core 1.0
import Qcm.Material as MD

Item {
    id: root

    readonly property int minCardWidth: 160
    readonly property int metaHeight: 76
    readonly property bool libraryEmpty: Core.library.count === 0
    readonly property int pageMargin: Appearance.pageMargin
    readonly property int cardRadius: MD.Token.shape.corner.extra_large

    property string selectedSourceId: Core.sources.firstEnabledId

    property int libraryRevision: 0

    readonly property var heroGame: {
        void libraryRevision
        if (LibraryFacade.gameRunning && LibraryFacade.runningGameId.length)
            return Core.library.gameInfo(LibraryFacade.runningGameId)
        return Core.library.mostRecentGame()
    }

    readonly property bool featuredIsRunning: LibraryFacade.gameRunning
        && LibraryFacade.runningGameId === (root.heroGame?.gameId ?? "")
    readonly property bool showRunningHero: LibraryFacade.gameRunning
    readonly property bool heroHasRecentPlay: root.showRunningHero
        || !!(root.heroGame?.lastPlayedAt?.length)
    readonly property string heroEyebrow: showRunningHero
        ? qsTr("Playing now")
        : qsTr("Recently played")
    readonly property string heroTitle: {
        if (root.showRunningHero || root.heroHasRecentPlay)
            return root.heroGame?.title ?? ""
        return qsTr("Nothing played yet")
    }
    readonly property string heroCoverUrl: root.heroGame?.coverUrl ?? ""
    readonly property string heroGameId: root.heroGame?.gameId ?? ""
    readonly property bool heroHasUpdate: !!(root.heroGame?.hasUpdate)

    property int jobRevision: 0

    readonly property var featuredJob: {
        root.jobRevision
        if (!root.heroGameId.length)
            return ({})
        return Core.jobs.jobForEntry(root.heroGameId)
    }
    readonly property bool featuredShowJobStatus: root.heroGameId.length
        && !LibraryFacade.isEntryPlayable(root.heroGameId)
        && !!(featuredJob.jobId)
        && !((root.heroGame?.installPath ?? "").length)
        && (featuredJob.inProgress
            || featuredJob.status === "installing"
            || featuredJob.status === "completed")
    readonly property real featuredFillProgress: {
        if (!featuredShowJobStatus)
            return -1
        if (featuredJob.inProgress || featuredJob.status === "installing")
            return featuredJob.progress
        return 100
    }
    readonly property string featuredStatusLine: {
        if (!featuredShowJobStatus)
            return ""
        if (featuredJob.status === "installing") {
            if (featuredJob.detail && featuredJob.detail.length)
                return featuredJob.detail
            return qsTr("Installing %1%").arg(featuredJob.progress)
        }
        if (featuredJob.status === "completed" && !featuredJob.inProgress)
            return qsTr("Installing…")
        if (featuredJob.status === "paused")
            return qsTr("Paused · %1%").arg(featuredJob.progress)
        return qsTr("Downloading %1%").arg(featuredJob.progress)
    }

    signal openGame(string gameId)
    signal openCatalog()
    signal openDownloads()
    signal openSettings()
    signal addSourceRequested()

    function showInstalledGames() {
        shortcutsDialog.open()
    }

    Component.onCompleted: {
        CatalogFacade.prefetchCatalogCounts()
    }

    Connections {
        target: Core.jobs
        function onJobsChanged() { root.jobRevision++ }
    }

    Connections {
        target: Core.library
        function onLibraryChanged() { root.libraryRevision++ }
    }


    Item {
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: shortcutsBar.top
        clip: true

        LibraryEmptyState {
            anchors.fill: parent
            page: root
        }

        LibraryContent {
            anchors.fill: parent
            page: root
        }
    }

    Rectangle {
        id: shortcutsBar
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: shortcutActions.implicitHeight + 2 * MD.Token.spacing.small
        color: MD.Token.color.surface_container

        RowLayout {
            id: shortcutActions
            anchors.centerIn: parent
            width: parent.width - 2 * root.pageMargin
            spacing: MD.Token.spacing.small

            MD.Label {
                Layout.fillWidth: true
                typescale: MD.Token.typescale.title_medium
                text: qsTr("Game shortcuts (%1)").arg(ExternalGames.shortcuts.length)
                elide: Text.ElideRight
            }
            MD.Button {
                mdState.type: MD.Enum.BtFilledTonal
                text: ExternalGames.shortcuts.length ? qsTr("Open and search") : qsTr("Add shortcuts")
                onClicked: root.showInstalledGames()
            }
        }
    }

    ExternalGamesDialog {
        id: shortcutsDialog
        libraryFacade: LibraryFacade
        externalGames: ExternalGames
    }
}
