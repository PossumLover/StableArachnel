import QtQuick
import QtQml
import QtQuick.Layouts
import QtQuick.Controls
import QtQuick.Shapes
import QtQuick.Window

import Arachnel.Core 1.0
import Qcm.Material as MD

MD.ApplicationWindow {
    id: root

    visible: true
    width: 1450
    height: 900
    // Small enough for half-screen Win+Arrow snapping on a 1920 px display (960 px wide).
    minimumWidth: 900
    minimumHeight: 680
    title: Qt.application.displayName
    color: MD.Token.color.surface_container
    flags: windowChrome.flags

    readonly property bool customTitleBar: windowChrome.customTitleBar

    WindowChrome { id: windowChrome }

    MD.MProp.textColor: MD.MProp.color.on_surface
    MD.MProp.backgroundColor: MD.MProp.color.surface_container

    property int windowClass: MD.Token.window_class.select_type(width)
    MD.MProp.size.windowClass: windowClass

    Timer {
        id: windowClassTimer
        interval: 200
        onTriggered: {
            const next = MD.Token.window_class.select_type(root.width)
            if (next !== root.windowClass)
                root.windowClass = next
        }
    }
    onWidthChanged: windowClassTimer.restart()

    // Dev: `--screenshot <file.png> [--page <index>] [--open <view>] [--delay <ms>]`
    // opens a page, waits for covers and animations to settle, saves the window and
    // quits. <view> is `settings`, `settings:<section>` or `details:<gameId>`. Used to
    // review the look headless (see scripts/dev/screenshot.sh).
    Timer {
        id: screenshotTimer
        property string path: ""
        property int page: -1
        property string view: ""
        property int stage: 0
        repeat: false
        onTriggered: {
            if (stage === 0 && page >= 0) {
                appNavigation.goToPage(page)
                stage = 1
                interval = 2500
                start()
                return
            }
            if (stage <= 1 && view.length > 0) {
                const sep = view.indexOf(":")
                const kind = sep < 0 ? view : view.slice(0, sep)
                const arg = sep < 0 ? "" : view.slice(sep + 1)
                if (kind === "settings")
                    settingsSheet.openSection(arg)
                else if (kind === "details")
                    root.openGameDetails(arg, false)
                stage = 2
                interval = 3500
                start()
                return
            }
            const ok = Core.saveWindowScreenshot(screenshotTimer.path)
            console.info("[screenshot] " + (ok ? "saved " : "FAILED ") + screenshotTimer.path)
            Qt.quit()
        }
        Component.onCompleted: {
            const args = Qt.application.arguments
            const at = args.indexOf("--screenshot")
            if (at < 0 || at + 1 >= args.length)
                return
            path = args[at + 1]
            const pageAt = args.indexOf("--page")
            if (pageAt >= 0 && pageAt + 1 < args.length)
                page = parseInt(args[pageAt + 1])
            const viewAt = args.indexOf("--open")
            if (viewAt >= 0 && viewAt + 1 < args.length)
                view = args[viewAt + 1]
            const delayAt = args.indexOf("--delay")
            interval = (delayAt >= 0 && delayAt + 1 < args.length) ? parseInt(args[delayAt + 1]) : 6000
            start()
        }
    }

    // Dev: `--memtour <rounds>` walks the pages and runs catalog searches (each loads a fresh
    // set of covers), logging "[memtour] <step>" so a run with ARACHNEL_MEMLOG=1 shows what
    // browsing costs and whether it is ever given back. Quits when done.
    Timer {
        id: memTourTimer
        property var steps: []
        property int at: 0
        interval: 2500
        repeat: true
        onTriggered: {
            if (at >= steps.length) {
                stop()
                console.info("[memtour] done")
                Qt.quit()
                return
            }
            const step = steps[at++]
            console.info("[memtour] " + step)
            if (step.indexOf("search:") === 0)
                appNavigation.openCatalogWithQuery(step.slice(7))
            else if (step.indexOf("page:") === 0)
                appNavigation.goToPage(parseInt(step.slice(5)))
            else if (step === "feed:next") {
                const pages = pageStack.currentItem
                if (pages && pages.discoverPage)
                    pages.discoverPage.discoverGo(1)
            }
        }
        Component.onCompleted: {
            const args = Qt.application.arguments
            const at = args.indexOf("--memtour")
            if (at < 0)
                return
            const rounds = at + 1 < args.length ? Math.max(1, parseInt(args[at + 1]) || 1) : 1
            const queries = ["a", "e", "dark", "space", "war", "sim", "the", "of", "and", "s",
                             "re", "ma", "co", "pro", "fa"]
            let plan = ["wait", "wait", "wait", "wait"]
            for (let r = 0; r < rounds; ++r) {
                plan.push("page:1", "wait", "wait")
                for (let c = 0; c < 6; ++c)
                    plan.push("feed:next", "wait")
                plan.push("page:2", "wait")
                for (let q = 0; q < queries.length; ++q)
                    plan.push("search:" + queries[(q + r * 3) % queries.length])
                plan.push("page:0", "wait", "page:5", "wait", "page:0", "idle", "idle", "idle", "idle")
            }
            steps = plan
            start()
        }
    }

    property bool detailsOpen: pageStack.depth > 1
    property bool detailsFromCatalog: false
    readonly property int downloadBadge: Core.jobs.activeCount + (Core.pluginAutoUpdating ? 1 : 0)

    AppNavigation { id: appNavigation; navigator: pageStack }

    function openGameDetails(gameId, fromCatalog) {
        // Capture before push - StackView hide can zero catalog contentY.
        if (fromCatalog && pageStack.currentItem
                && pageStack.currentItem.captureActiveCatalogScroll)
            pageStack.currentItem.captureActiveCatalogScroll(gameId)
        appNavigation.detailsGameId = gameId
        root.detailsFromCatalog = !!fromCatalog
        pageStack.navigatePush(detailsPageComponent, {
                                   "gameId": gameId,
                                   "fromCatalog": !!fromCatalog
                               })
    }

    function raiseMainWindow() {
        if (root.visibility === Window.Minimized || root.visibility === Window.Hidden)
            root.showNormal()
        else
            root.show()
        root.raise()
        root.requestActivate()
        // Windows often blocks Qt raise when focus came from a second instance;
        // Core retries with native SetForegroundWindow.
        Core.forceActivateMainWindow()
    }

    function handleDeepLink(gameId) {
        const id = (gameId || "").trim()
        if (!id.length)
            return
        root.raiseMainWindow()
        root.openGameDetails(id, true)
        Core.consumePendingDeepLink()
    }

    function closeGameDetails() {
        if (pageStack.canPop)
            pageStack.navigatePop()
        appNavigation.detailsGameId = ""
        Qt.callLater(function () {
            if (pageStack.currentItem && pageStack.currentItem.fixCatalogViewports)
                pageStack.currentItem.fixCatalogViewports()
            if (pageStack.currentItem && pageStack.currentItem.restoreActiveCatalogScroll)
                pageStack.currentItem.restoreActiveCatalogScroll()
        })
    }

    function showStartupDialogs() {
        if (!Core.settings.onboardingCompleted)
            Qt.callLater(function () { onboardingSheet.openWizard() })
        else if (Core.hasPendingCrashReport())
            Qt.callLater(function () { crashReportDialog.open() })
    }

    Component.onCompleted: {
        Appearance.apply()
        if (Qt.platform.os === "linux")
            Core.refreshProtonLatestRelease()
        if (!LibraryRecovery.pending)
            showStartupDialogs()
        // After first paint, warm Discover/Catalog so the first rail click isn't a cold create.
        catalogWarmTimer.start()
        if ((Core.pendingDeepLinkGameId || "").length > 0) {
            const id = Core.pendingDeepLinkGameId
            Qt.callLater(function () { root.handleDeepLink(id) })
        }
        Qt.callLater(function () {
            suggestionOverlay.updateSuggestionOverlay()
        })
    }

    Timer {
        id: catalogWarmTimer
        interval: 600
        repeat: false
        onTriggered: {
            // Defer page creation until catalog loading and app updates have finished.
            if (CatalogFacade.catalogLoading || Core.appUpdater.downloading) {
                catalogWarmTimer.interval = 800
                catalogWarmTimer.start()
                return
            }
            if (pageStack.currentItem && pageStack.currentItem.warmCatalogLoaders)
                pageStack.currentItem.warmCatalogLoaders()
        }
    }

    // Hang watchdog writes a pending report while the app is still alive.
    Timer {
        interval: 4000
        running: root.active && !LibraryRecovery.pending
        repeat: true
        onTriggered: {
            if (!Core.hasPendingCrashReport())
                return
            if (crashReportDialog.opened || crashReportDialog.visible)
                return
            if (onboardingSheet.item && onboardingSheet.item.visible)
                return
            crashReportDialog.open()
        }
    }

    onClosing: function (close) {
        close.accepted = false
        root.hide()
        Core.requestQuit()
    }

    Connections {
        target: Core
        function onUserNoticeChanged() {
            if (Core.userNotice.length > 0)
                snackbar.show(Core.userNotice)
        }
        function onDeepLinkRequested(gameId) {
            root.handleDeepLink(gameId)
        }
        function onActivationRequested() {
            root.raiseMainWindow()
        }
    }

    Connections {
        target: LibraryFacade
        function onRunningGameChanged() {
            // In Steam Gaming Mode the launcher is a fullscreen surface that
            // otherwise keeps focus over a freshly booted game. Step aside so
            // the game window takes focus; restore when the game exits.
            if (LibraryFacade.gameRunning && Core.gamingMode)
                root.hide()
            else if (!LibraryFacade.gameRunning)
                root.raiseMainWindow()
        }
        function onLaunchOptionSelectionRequested(gameId, options) {
            selectLaunchOptionDialog.openForGame(gameId, options)
        }
    }

    Connections {
        target: Core.appUpdater
        function onUpdateCheckFinished(available, latestVersion) {
            if (available && !Core.appUpdater.downloading)
                appUpdateSheet.openForVersion(latestVersion)
        }
    }

    readonly property var navModel: [
        {
            name: qsTr("Library"),
            icon: MD.Token.icon.sports_esports
        },
        {
            name: qsTr("Discover"),
            icon: MD.Token.icon.auto_awesome
        },
        {
            name: qsTr("Browse"),
            icon: MD.Token.icon.explore
        },
        {
            name: qsTr("Friends"),
            icon: MD.Token.icon.groups
        },
        {
            name: qsTr("Favorites"),
            icon: MD.Token.icon.favorite
        },
        {
            name: qsTr("Downloads"),
            icon: MD.Token.icon.downloading,
            showDownloadBadge: true
        }
    ]

    // Main rail tabs stay mounted after first open; keep the crossfade snappy.
    readonly property int mainTabDuration: AppMotion.fast

    Component {
        id: mainPagesComponent
        MainPages {
            window: root
            navigation: appNavigation
            peekLeftEdge: navRail.width
        }
    }

    Component {
        id: detailsPageComponent
        GameDetailsPage {
            transformOrigin: Item.Center
            onBackRequested: root.closeGameDetails()
            onOpenSourcePicker: function (entryId, title) {
                catalogInstall.sourceSheet.openForEntry(entryId, title)
            }
            onOpenAddonPicker: function (entryId, title) {
                catalogInstall.addonSheet.openForEntry(entryId, title)
            }
            onOpenInstallPicker: function (entryId, title, selectedAddonIds, sourceId) {
                catalogInstall.openInstallPicker(entryId, title, selectedAddonIds, sourceId)
            }
            onOpenSteamidraTrust: steamidraTrustSheet.openTrust()
            onOpenSourcesRequested: settingsSheet.openSources()
            onProtonRequired: protonRequiredDialog.open()
        }
    }

    // Ctrl+1..6 jump between the rail tabs, Ctrl+, opens settings.
    Instantiator {
        model: root.navModel.length
        delegate: Shortcut {
            required property int index
            sequence: "Ctrl+" + (index + 1)
            onActivated: appNavigation.goToPage(index)
        }
    }

    Shortcut {
        sequence: "Ctrl+,"
        onActivated: settingsSheet.openSettings()
    }

    Shortcut {
        sequence: "Ctrl+K"
        onActivated: appNavigation.openCatalogSearch()
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        focus: true

        // Esc closes game details. Popups take the key first, so a dialog never also
        // navigates back.
        Keys.onEscapePressed: function (event) {
            if (root.detailsOpen) {
                root.closeGameDetails()
                event.accepted = true
            }
        }

        AppTitleBar {
            visible: root.customTitleBar
            Layout.fillWidth: true
            window: root
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0

            AppNavDrawer {
                id: navRail
                Layout.fillHeight: true
                model: root.navModel
                currentIndex: appNavigation.pageIndex
                downloadBadge: root.downloadBadge
                narrowWindow: root.width < 1100
                showRunningGame: LibraryFacade.gameRunning && !(appNavigation.pageIndex === 0 && !root.detailsOpen)
                onActivated: function (index) { appNavigation.goToPage(index) }
                onSettingsRequested: settingsSheet.openSettings()
                onSearchRequested: appNavigation.openCatalogSearch()
            }

            ColumnLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.topMargin: MD.Token.spacing.small
                Layout.leftMargin: MD.Token.spacing.small
                Layout.rightMargin: MD.Token.spacing.small
                Layout.bottomMargin: MD.Token.spacing.small
                spacing: 0

                MD.Pane {
                    id: mainPane
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    padding: 0
                    radius: MD.Token.shape.corner.extra_large
                    corners: MD.Util.corners(radius)
                    backgroundColor: MD.Token.color.surface

                    Item {
                        id: mainPaneClip
                        anchors.fill: parent
                        clip: true

                        // A corner mask avoids re-rendering the whole pane into an offscreen texture.
                        Shape {
                            id: cornerMask
                            anchors.fill: parent
                            z: 1000
                            preferredRendererType: Shape.CurveRenderer
                            readonly property real r: Math.min(mainPane.radius, width / 2, height / 2)

                            ShapePath {
                                fillRule: ShapePath.OddEvenFill
                                fillColor: root.color
                                strokeColor: "transparent"
                                strokeWidth: 0

                                startX: 0
                                startY: 0
                                PathLine { x: cornerMask.width; y: 0 }
                                PathLine { x: cornerMask.width; y: cornerMask.height }
                                PathLine { x: 0; y: cornerMask.height }
                                PathLine { x: 0; y: 0 }

                                PathMove { x: cornerMask.r; y: 0 }
                                PathLine { x: cornerMask.width - cornerMask.r; y: 0 }
                                PathArc {
                                    x: cornerMask.width; y: cornerMask.r
                                    radiusX: cornerMask.r; radiusY: cornerMask.r
                                    direction: PathArc.Clockwise
                                }
                                PathLine { x: cornerMask.width; y: cornerMask.height - cornerMask.r }
                                PathArc {
                                    x: cornerMask.width - cornerMask.r; y: cornerMask.height
                                    radiusX: cornerMask.r; radiusY: cornerMask.r
                                    direction: PathArc.Clockwise
                                }
                                PathLine { x: cornerMask.r; y: cornerMask.height }
                                PathArc {
                                    x: 0; y: cornerMask.height - cornerMask.r
                                    radiusX: cornerMask.r; radiusY: cornerMask.r
                                    direction: PathArc.Clockwise
                                }
                                PathLine { x: 0; y: cornerMask.r }
                                PathArc {
                                    x: cornerMask.r; y: 0
                                    radiusX: cornerMask.r; radiusY: cornerMask.r
                                    direction: PathArc.Clockwise
                                }
                            }
                        }

                        Image {
                            id: meadowHills
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.bottom: parent.bottom
                            height: Math.min(220, parent.height * 0.26)
                            source: MD.Token.isDarkTheme ? "qrc:/art/hills-dark.png"
                                                           : "qrc:/art/hills-light.png"
                            fillMode: Image.PreserveAspectCrop
                            verticalAlignment: Image.AlignBottom
                            horizontalAlignment: Image.AlignLeft
                            sourceSize.width: 2400
                            opacity: MD.Token.isDarkTheme ? 0.85 : 0.9
                            smooth: true
                        }

                        PageNavigator {
                            id: pageStack
                            anchors.fill: parent
                            clip: true
                            initialItem: mainPagesComponent
                        }
                    }
                }
            }
        }
    }

    WindowResizeEdges {
        anchors.fill: parent
        visible: root.customTitleBar
        window: root
        z: 1000
    }

    QtObject {
        id: settingsSheet
        function openSettings() { appNavigation.openSettingsSection("", false) }
        function openPlugins() { appNavigation.openSettingsSection("plugins", false) }
        function openSources(createSource) { appNavigation.openSettingsSection("sources", !!createSource) }
        function openFriends() { appNavigation.openSettingsSection("friends", false) }
        function openLaunch() {
            if (Qt.platform.os === "linux")
                appNavigation.openSettingsSection("launch", false)
        }
    }

    Loader {
        id: onboardingSheet
        anchors.fill: parent
        active: false
        sourceComponent: Component {
            OnboardingSheet {
                anchors.fill: parent
                onFinished: {
                    if (Core.hasPendingCrashReport())
                        Qt.callLater(function () { crashReportDialog.open() })
                }
            }
        }
        function openWizard() { active = true; item.openWizard() }
    }

    CatalogInstallFlow {
        id: catalogInstall
        anchors.fill: parent
        installFacade: InstallFacade
        core: Core
        navigator: pageStack
        protonDialog: protonRequiredDialog
    }

    SteamidraTrustSheet {
        id: steamidraTrustSheet
        anchors.fill: parent
    }

    ProtonRequiredDialog {
        id: protonRequiredDialog
        onOpenLaunchSettings: settingsSheet.openLaunch()
    }

    SelectLaunchOptionDialog {
        id: selectLaunchOptionDialog
    }

    LibraryRecoveryDialog {
        onClosed: root.showStartupDialogs()
    }

    CrashReportDialog {
        id: crashReportDialog
    }

    AppUpdateSheet {
        id: appUpdateSheet
        anchors.fill: parent
        z: 1900
    }

    AppUpdateProgressOverlay {
        anchors.fill: parent
    }

    PluginInstallOverlay {
        anchors.fill: parent
    }

    AppSnackbar {
        id: snackbar
        anchors.fill: parent
        anchors.leftMargin: navRail.width
        z: 3200
    }

    // Global incoming suggestions: card overlay, works regardless of which tab/page is open.
    FriendSuggestionOverlay {
        id: suggestionOverlay
        social: Core.social
        z: 3300
        anchors.right: parent.right
        anchors.rightMargin: 20
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 20
        onDetailsRequested: function (gameId, fromCatalog) { root.openGameDetails(gameId, fromCatalog) }
    }

}
