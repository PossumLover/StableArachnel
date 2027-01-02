import QtQuick
import QtQuick.Layouts
import QtQuick.Controls
import QtQuick.Dialogs as Dialogs

import Arachnel.Core 1.0
import Qcm.Material as MD

MD.BottomSheet {
    id: root

    sheetType: MD.Enum.BottomSheetModal
    dismissOnDragDown: false

    property string gameId: ""
    property int detailsRevision: 0

    readonly property var info: {
        const _rev = root.detailsRevision
        if (!gameId.length)
            return ({})
        const details = CatalogFacade.entryDetails(gameId)
        return details || ({})
    }
    readonly property bool externalReFix: !!root.info.refixMode
    readonly property bool managed: !!root.info.managedSteamApi
    readonly property bool playable: {
        const _rev = root.detailsRevision
        return gameId.length > 0 && LibraryFacade.isEntryPlayable(gameId)
    }
    readonly property bool installed: {
        const _rev = root.detailsRevision
        if (root.playable)
            return true
        if (!gameId.length)
            return false
        const lib = Core.library.gameInfo(gameId)
        return ((lib.installPath ?? "")).length > 0
    }
    readonly property bool inLibrary: {
        if (!gameId.length)
            return false
        const lib = Core.library.gameInfo(gameId)
        return (lib.gameId ?? "").length > 0
    }
    readonly property bool onLinux: Qt.platform.os === "linux"
    // Hidden rows still bind, and a list can report length with a missing [0].
    readonly property var availableLaunchOptions: {
        const _rev = root.detailsRevision
        if (!root.gameId.length)
            return []
        const raw = LibraryFacade.gameLaunchOptions(root.gameId)
        if (!raw || raw.length === undefined)
            return []
        const out = []
        for (let i = 0; i < raw.length; ++i) {
            const opt = raw[i]
            if (opt)
                out.push(opt)
        }
        return out
    }
    readonly property var soleLaunchOption: {
        const opts = root.availableLaunchOptions
        if (!opts || opts.length !== 1)
            return null
        return opts[0] || null
    }
    readonly property string currentSelectedLaunchOption: root.info?.selectedLaunchOptionId ?? ""
    readonly property var installedComponents: {
        const _rev = root.detailsRevision
        const raw = root.info?.components
        if (raw === undefined || raw === null)
            return []
        const len = raw.length !== undefined ? raw.length : 0
        const out = []
        for (let i = 0; i < len; ++i) {
            const c = raw[i]
            if (c && c.installed)
                out.push(c)
        }
        return out
    }

    /** Installed Steam/plugin DLC components for this game. */
    readonly property int installedDlcCount: {
        const _rev = root.detailsRevision
        const raw = root.info?.components
        const len = raw && raw.length !== undefined ? raw.length : 0
        let n = 0
        for (let i = 0; i < len; ++i) {
            const c = raw[i]
            if (c && c.installed)
                ++n
        }
        return n
    }
    readonly property bool isInstalling: {
        const job = Core.jobs.jobForEntry(gameId)
        return job.status === "installing"
    }
    readonly property bool readyToInstall: !root.playable
        && (Core.jobs.jobForEntry(gameId).status === "completed")
        && InstallFacade.entryDownloadFilesExist(gameId)
    readonly property bool downloadFailed: {
        const job = Core.jobs.jobForEntry(gameId)
        return job.status === "failed" || job.status === "cancelled"
    }
    readonly property bool installFailed: {
        const job = Core.jobs.jobForEntry(gameId)
        return !root.downloadFailed && !!(job.installFailed)
    }
    readonly property string sourceLabel: {
        const sid = info.sourceId ?? ""
        if (!sid.length)
            return ""
        if (info.sourceName && info.sourceName.length && info.sourceName !== sid)
            return info.sourceName
        return Core.sources.nameForId(sid)
    }
    readonly property bool canVerifyFiles: {
        const _rev = root.detailsRevision
        return root.gameId.length > 0 && InstallFacade.canVerifyGameFiles(root.gameId)
    }
    readonly property bool verifyingFiles: {
        const _rev = root.detailsRevision
        return root.gameId.length > 0 && InstallFacade.isVerifyingGameFiles(root.gameId)
    }
    readonly property bool canForceUpdate: {
        const _rev = root.detailsRevision
        return root.gameId.length > 0 && InstallFacade.canForceUpdate(root.gameId)
    }
    readonly property bool gameBusy: {
        const _rev = root.detailsRevision
        return !!(Core.jobs.jobForEntry(root.gameId).inProgress)
            || (LibraryFacade.gameRunning && LibraryFacade.runningGameId === root.gameId)
            || (LibraryFacade.runtimeSetupInProgress && LibraryFacade.runtimeSetupGameId === root.gameId)
    }

    function openForGame(id) {
        dlcPanel.expanded = false
        installationDetails.checked = false
        eosSettings.expanded = false
        photonSettings.expanded = false
        runtimePanel.expanded = false
        gameId = id
        // Steamidra's marker can contain packs missing from the library.
        // Opening the picker must not overwrite it with that partial list.
        if (root.info.sourceId !== "steamidra" && !root.gameBusy && InstallFacade.healInstalledAddons)
            InstallFacade.healInstalledAddons(id)
        detailsRevision++
        open()
    }

    function applyExecutable(path) {
        LibraryFacade.setGameExecutableOverride(root.gameId, path)
        // Show what was saved: the full path, or the previous one if the file was not found.
        root.detailsRevision++
        exeField.text = root.info?.executableOverride ?? ""
    }

    function confirmVerify(id, hasUpdate) {
        verifyDialog.entryId = id
        verifyDialog.withUpdate = hasUpdate
        verifyDialog.open()
    }

    function confirmForceUpdate(id) {
        forceUpdateDialog.entryId = id
        forceUpdateDialog.open()
    }

    Connections {
        target: Core.library
        function onLibraryChanged() { root.detailsRevision++ }
    }

    // File probes in entryDetails are expensive. Refresh only for transitions
    // of this game, after the job store has caught up with the model.
    property string jobKey: ""
    function refreshJobState() {
        if (!visible || !gameId.length)
            return
        const job = Core.jobs.jobForEntry(gameId)
        const key = gameId + "|" + (job.jobId || "") + "|" + (job.status || "")
        if (jobKey !== key) {
            jobKey = key
            detailsRevision++
        }
    }
    Connections {
        target: Core.jobs
        enabled: root.visible
        function onJobsChanged() { Qt.callLater(root.refreshJobState) }
    }
    onClosed: dlcPanel.expanded = false

    onOpened: {
        if (root.onLinux)
            Core.refreshAvailableProtons()
        launchArgsField.text = root.info?.launchArgs ?? ""
        exeField.text = root.info?.executableOverride ?? ""
    }

    component SectionTitle: MD.Label {
        Layout.fillWidth: true
        typescale: MD.Token.typescale.title_medium
        color: MD.Token.color.on_surface
    }

    component FieldLabel: MD.Label {
        Layout.fillWidth: true
        typescale: MD.Token.typescale.label_large
    }

    function launchCommand(option) {
        if (!option)
            return ""
        const args = option.arguments
        return [option.executable, Array.isArray(args) ? args.join(" ") : args].filter(Boolean).join(" ")
    }

    ColumnLayout {
        x: MD.Token.spacing.large
        width: root.sheetWidth - 2 * MD.Token.spacing.large
        spacing: MD.Token.spacing.large

        RowLayout {
            Layout.fillWidth: true
            ColumnLayout {
                Layout.fillWidth: true
                spacing: MD.Token.spacing.extra_small
                MD.Label {
                    visible: !!root.info.title
                    text: qsTr("Game settings")
                    typescale: MD.Token.typescale.label_medium
                    color: MD.Token.color.on_surface_variant
                }
                MD.Label {
                    Layout.fillWidth: true
                    text: root.info.title || qsTr("Game settings")
                    typescale: MD.Token.typescale.headline_small
                    wrapMode: Text.WordWrap
                }
            }
            MD.IconButton {
                icon.name: MD.Token.icon.close
                Accessible.name: qsTr("Close")
                MD.ToolTip { visible: parent.hovered; text: qsTr("Close") }
                onClicked: root.close()
            }
        }

        ColumnLayout {
            visible: root.playable
            Layout.fillWidth: true
            spacing: MD.Token.spacing.small
            SectionTitle { text: qsTr("Launch") }
            FieldLabel {
                visible: root.availableLaunchOptions.length > 0
                text: qsTr("Launch mode")
            }
            MD.Label {
                visible: !!root.soleLaunchOption
                text: root.soleLaunchOption?.title || qsTr("Default")
                typescale: MD.Token.typescale.body_medium
            }
            MD.Label {
                Layout.fillWidth: true
                visible: !!root.soleLaunchOption && text.length > 0
                text: root.launchCommand(root.soleLaunchOption)
                wrapMode: Text.WrapAnywhere
                color: MD.Token.color.on_surface_variant
                typescale: MD.Token.typescale.body_small
            }
            MD.ButtonGroup { id: modeGroup }
            MD.RadioButton {
                Layout.fillWidth: true
                visible: root.availableLaunchOptions.length > 1
                enabled: !root.externalReFix
                MD.ButtonGroup.group: modeGroup
                text: qsTr("Ask each time")
                checked: root.currentSelectedLaunchOption === ""
                onClicked: LibraryFacade.setGameSelectedLaunchOption(root.gameId, "")
            }
            Repeater {
                model: root.availableLaunchOptions.length > 1 ? root.availableLaunchOptions : []
                ColumnLayout {
                    id: launchOption
                    required property var modelData
                    Layout.fillWidth: true
                    spacing: 0
                    MD.RadioButton {
                        Layout.fillWidth: true
                        enabled: !root.externalReFix
                        MD.ButtonGroup.group: modeGroup
                        text: launchOption.modelData.title || qsTr("Option %1").arg(launchOption.modelData.id)
                        checked: root.currentSelectedLaunchOption === launchOption.modelData.id
                        onClicked: LibraryFacade.setGameSelectedLaunchOption(root.gameId, launchOption.modelData.id)
                    }
                    MD.Label {
                        Layout.fillWidth: true
                        Layout.leftMargin: MD.Token.spacing.extra_large
                        visible: text.length > 0
                        text: root.launchCommand(launchOption.modelData)
                        typescale: MD.Token.typescale.body_small
                        color: MD.Token.color.on_surface_variant
                        wrapMode: Text.WrapAnywhere
                    }
                }
            }
            FieldLabel { text: qsTr("Launch arguments") }
            AppTextField {
                id: launchArgsField
                Layout.fillWidth: true
                Accessible.name: qsTr("Launch arguments")
                onEditingFinished: LibraryFacade.setGameLaunchArgs(root.gameId, text)
            }

            RowLayout {
                visible: root.onLinux && root.installed
                Layout.fillWidth: true
                ColumnLayout {
                    Layout.fillWidth: true
                    FieldLabel { text: qsTr("Force floor-level tracking (WiVRn)") }
                    MD.Label {
                        Layout.fillWidth: true
                        text: qsTr("Use if the floor appears at eye level. This temporarily changes the shared WiVRn origin during VR play.")
                        typescale: MD.Token.typescale.body_small
                        color: MD.Token.color.on_surface_variant
                        wrapMode: Text.WordWrap
                    }
                }
                MD.Switch {
                    Accessible.name: qsTr("Force floor-level tracking (WiVRn)")
                    checked: !!root.info.forceVrFloor
                    onToggled: {
                        LibraryFacade.setGameForceVrFloor(root.gameId, checked)
                        root.detailsRevision++
                        checked = Qt.binding(() => !!root.info.forceVrFloor)
                    }
                }
            }

            FieldLabel { text: qsTr("Executable") }
            RowLayout {
                Layout.fillWidth: true
                enabled: !root.managed
                spacing: MD.Token.spacing.small

                AppTextField {
                    id: exeField
                    Accessible.name: qsTr("Executable")
                    Layout.fillWidth: true
                    placeholderText: (root.info.defaultExecutableName ?? "").length > 0
                                     ? qsTr("Default: %1").arg(root.info.defaultExecutableName)
                                     : qsTr("Custom executable (optional)")
                    onEditingFinished: root.applyExecutable(text)
                }

                MD.IconButton {
                    Layout.alignment: Qt.AlignVCenter
                    mdState.type: MD.Enum.IBtStandard
                    icon.name: MD.Token.icon.folder_open
                    Accessible.name: qsTr("Browse")
                    onClicked: {
                        const path = LibraryFacade.browseGameExecutable(
                            exeField.text, root.info.installPath || "")
                        if (path.length)
                            root.applyExecutable(path)
                    }
                }
            }

            MD.Label {
                Layout.fillWidth: true
                visible: (root.info.defaultExecutable ?? "").length > 0 && !exeField.text.length
                text: qsTr("Default executable: %1").arg(root.info.defaultExecutable)
                color: MD.Token.color.on_surface_variant
                typescale: MD.Token.typescale.body_small
                wrapMode: Text.WrapAnywhere
            }
        }

        MD.Divider { Layout.fillWidth: true; visible: root.playable && compatibility.visible }
        ColumnLayout {
            id: compatibility
            visible: root.installed || (root.onLinux && root.gameId.length > 0)
            Layout.fillWidth: true
            spacing: MD.Token.spacing.small
            SectionTitle { text: qsTr("Compatibility") }

            readonly property bool hasWindowsSteamGame: root.installed && !!root.info.windowsExecutable
                && ((root.info.steamAppId ?? "").length > 0 || /^steam-[0-9]+$/.test(root.gameId))
            readonly property bool canChangeMode: !root.gameBusy && !root.verifyingFiles && !root.info.installUnavailable

            RowLayout {
                Layout.fillWidth: true
                visible: root.installed && (root.externalReFix || compatibilitySelector.count > 1)
                spacing: MD.Token.spacing.medium

                MD.Label {
                    Layout.fillWidth: true
                    text: qsTr("Mode")
                    typescale: MD.Token.typescale.body_large
                }

                CompatibilitySelector {
                    id: compatibilitySelector
                    enabled: compatibility.canChangeMode && !root.externalReFix
                    automaticAvailable: !!root.info.automaticTarget
                    automatic: !!root.info.automaticMode
                    hasOnlineFix: !!root.info.onlineFixCanToggle
                    hasSteamApi: compatibility.hasWindowsSteamGame || root.managed
                    installedMode: root.info.compatibilityMode || "original"
                    onModeRequested: function(mode) {
                        LibraryFacade.setGameCompatibilityMode(root.gameId, mode)
                        root.detailsRevision++
                    }
                }
            }

            PlaytestHistory { id: compatibilityPrefs }

            MD.Label {
                Layout.fillWidth: true
                visible: root.installed && !!root.info.separateMultiplayerSaves
                text: qsTr("Separate save folders detected. UC-ONLINE2 uses uco_cloud and Online Fix uses FreeTP/UserSaves. Switch back to the same mode to load its saves.")
                wrapMode: Text.Wrap
                typescale: MD.Token.typescale.body_small
                color: MD.Token.color.on_surface_variant
            }

            CompatibilityAdvice {
                Layout.fillWidth: true
                visible: root.installed && !!root.info.automaticTarget && (automatic || current !== "offline")
                enabled: compatibility.canChangeMode
                details: root.info
                results: compatibilityPrefs.readResults()
                onResultChangedByUser: function(key, result) {
                    compatibilityPrefs.record(key, result)
                    root.detailsRevision++
                }
                onApplyMode: function(mode) {
                    LibraryFacade.setGameCompatibilityMode(root.gameId, mode)
                    root.detailsRevision++
                }
            }

            GameDetectionSummary {
                id: detection
                Layout.fillWidth: true
                details: root.info
                visible: root.installed && text.length > 0
            }

            ReFixPanel {
                Layout.fillWidth: true
                visible: root.externalReFix || (compatibilitySelector.originalTools && compatibility.hasWindowsSteamGame)
                enabled: compatibility.canChangeMode
                mode: root.info.compatibilityMode || "original"
                issue: root.info.refixIssue || ""
                onReleasesRequested: Core.openExternalUrl("https://github.com/Coronitaa/ReFix/releases")
                onRefreshRequested: {
                    CatalogFacade.entryDetails(root.gameId, true)
                    root.detailsRevision++
                }
            }

            MD.Label {
                Layout.fillWidth: true
                visible: root.managed && !root.externalReFix
                text: root.info.compatibilityMode === "uc-online2"
                      ? qsTr("Start Steam with the account that owns this game. UC-ONLINE2 uses Spacewar (480) for multiplayer and saves locally. Select Original files before changing the executable.")
                      : qsTr("Select Original files before changing the executable.")
                color: MD.Token.color.on_surface_variant
                typescale: MD.Token.typescale.body_small
                wrapMode: Text.WordWrap
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: MD.Token.spacing.medium
                visible: root.installed && !!root.info.steamOverlayCanToggle
                    && (compatibilitySelector.onlineTools || root.info.compatibilityMode === "uc-online2")

                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: MD.Token.spacing.extra_small

                    MD.Label {
                        Layout.fillWidth: true
                        text: qsTr("Steam overlay (Shift+Tab)")
                        typescale: MD.Token.typescale.body_large
                    }

                    MD.Label {
                        Layout.fillWidth: true
                        text: qsTr("Enable the overlay in Steam too. If the game freezes at startup, try turning this off.")
                        color: MD.Token.color.on_surface_variant
                        typescale: MD.Token.typescale.body_small
                        wrapMode: Text.WordWrap
                    }
                }

                MD.Switch {
                    Accessible.name: qsTr("Steam overlay (Shift+Tab)")
                    enabled: compatibility.canChangeMode
                    checked: !!(root.info.steamOverlayForced)
                    onToggled: {
                        LibraryFacade.setGameSteamOverlayForced(root.gameId, checked)
                        root.detailsRevision++
                        checked = Qt.binding(() => !!root.info.steamOverlayForced)
                    }
                }
            }

            MD.Label {
                Layout.fillWidth: true
                visible: root.installed && root.info.compatibilityMode === "uc-online2"
                         && root.info.steamOverlayCanToggle === false && !root.externalReFix
                text: qsTr("Sprout cannot verify union-crax.ini. Review it before launching. To reset, select Original files, then select UC-ONLINE2 again. Sprout keeps a copy of edited settings.")
                color: MD.Token.color.error
                typescale: MD.Token.typescale.body_small
                wrapMode: Text.WordWrap
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: MD.Token.spacing.medium
                visible: root.installed && root.info.compatibilityMode === "uc-online2"
                         && !!root.info.steamOverlayCanToggle && !root.externalReFix

                MD.Label {
                    Layout.fillWidth: true
                    text: qsTr("List installed and enabled Steam DLC at launch")
                    typescale: MD.Token.typescale.body_large
                    wrapMode: Text.WordWrap
                }
                MD.Switch {
                    Accessible.name: qsTr("List installed and enabled Steam DLC at launch")
                    enabled: compatibility.canChangeMode
                    checked: !!root.info.ucListInstalledDlc
                    onToggled: {
                        LibraryFacade.setGameUcSettings(root.gameId, { listInstalledDlc: checked })
                        root.detailsRevision++
                        checked = Qt.binding(() => !!root.info.ucListInstalledDlc)
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: MD.Token.spacing.medium
                visible: root.installed && root.info.compatibilityMode === "uc-online2"
                         && !!root.info.steamOverlayCanToggle && !root.externalReFix

                MD.Label {
                    Layout.fillWidth: true
                    text: qsTr("Show friends as playing this game (RealFriendGame)")
                    typescale: MD.Token.typescale.body_large
                    wrapMode: Text.WordWrap
                }
                MD.Switch {
                    Accessible.name: qsTr("Show friends as playing this game (RealFriendGame)")
                    enabled: compatibility.canChangeMode
                    checked: !!root.info.ucRealFriendGame
                    onToggled: {
                        LibraryFacade.setGameUcSettings(root.gameId, { realFriendGame: checked })
                        root.detailsRevision++
                        checked = Qt.binding(() => !!root.info.ucRealFriendGame)
                    }
                }
            }

            UcEosSettings {
                id: eosSettings
                Layout.fillWidth: true
                visible: root.installed && !!root.info.ucEosConfigAvailable
                gameId: root.gameId
                config: root.info.ucEosConfig || ({})
                sdkDetected: !!root.info.eosSdkDetected
                configComplete: !!root.info.ucEosConfigComplete
                pluginPresent: !!root.info.ucEosPluginPresent
                canSave: compatibility.canChangeMode && !!root.info.steamOverlayCanToggle
                onSaved: root.detailsRevision++
            }

            UcPhotonSettings {
                id: photonSettings
                Layout.fillWidth: true
                visible: root.installed && !!root.info.ucPhotonConfigAvailable
                gameId: root.gameId
                config: root.info.ucPhotonConfig || ({})
                components: root.info.photonComponents ?? []
                photonDetected: components.length > 0
                configComplete: !!root.info.ucPhotonConfigComplete
                pluginPresent: !!root.info.ucPhotonPluginPresent
                authUrl: root.info.ucPhotonAuthUrl || "https://photon.lukewarmsodas.workers.dev"
                canSave: compatibility.canChangeMode && !!root.info.steamOverlayCanToggle
                onSaved: root.detailsRevision++
            }

            MD.Label {
                Layout.fillWidth: true
                visible: root.info.compatibilityMode === "uc-online2"
                         && (root.info.photonComponents ?? []).length > 0
                         && !root.info.ucPhotonConfigAvailable
                text: qsTr("The game keeps its own Photon service. Test a private room to confirm multiplayer.")
                color: MD.Token.color.on_surface_variant
                typescale: MD.Token.typescale.body_small
                wrapMode: Text.WordWrap
            }

            MD.Button {
                visible: root.installed && compatibilitySelector.offlineTools
                enabled: compatibility.canChangeMode
                mdState.type: MD.Enum.BtText
                text: qsTr("Choose a custom Offline Mode DLL")
                onClicked: {
                    offlineDllPicker.entryId = root.gameId
                    offlineDllPicker.open()
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: MD.Token.spacing.medium
                visible: root.installed && compatibilitySelector.onlineTools && !!root.info.canSwitchToSteamFix
                enabled: compatibility.canChangeMode

                MD.Label {
                    Layout.fillWidth: true
                    text: qsTr("If the game won't start, hangs, or Online Fix shows an error, try SteamFix instead. Online Fix is backed up.")
                    color: MD.Token.color.on_surface_variant
                    typescale: MD.Token.typescale.body_small
                    wrapMode: Text.WordWrap
                }

                MD.Button {
                    mdState.type: MD.Enum.BtFilledTonal
                    text: qsTr("Use SteamFix")
                    onClicked: {
                        LibraryFacade.switchGameToSteamFix(root.gameId)
                        root.detailsRevision++
                    }
                }
            }

            MD.Button {
                mdState.type: MD.Enum.BtFilledTonal
                visible: root.installed && (compatibilitySelector.originalTools || compatibilitySelector.onlineTools)
                enabled: !root.gameBusy && !root.verifyingFiles && !root.info.installUnavailable
                text: root.info.onlineFixPackageBackup ? qsTr("Restore pre-import files")
                                                       : qsTr("Import Online Fix package")
                onClicked: {
                    packageDialog.entryId = root.gameId
                    packageDialog.gameTitle = root.info.title ?? root.gameId
                    packageDialog.restore = !!root.info.onlineFixPackageBackup
                    if (packageDialog.restore)
                        packageDialog.open()
                    else
                        packagePicker.open()
                }
            }

            ColumnLayout {
                visible: root.onLinux && root.gameId.length > 0
                Layout.fillWidth: true
                spacing: MD.Token.spacing.small
                MD.Label {
                    text: qsTr("Proton")
                    typescale: MD.Token.typescale.title_small
                }

                MD.Label {
                    Layout.fillWidth: true
                    text: qsTr("Override Proton for this game. Default uses Settings → Launch.")
                    color: MD.Token.color.on_surface_variant
                    typescale: MD.Token.typescale.body_small
                    wrapMode: Text.WordWrap
                }

                Flow {
                    Layout.fillWidth: true
                    spacing: MD.Token.spacing.small

                    MD.FilterChip {
                        text: qsTr("Default")
                        checked: !(root.info.protonId ?? "").length
                        onClicked: LibraryFacade.setGameProtonId(root.gameId, "")
                    }

                    Repeater {
                        model: Core.availableProtons

                        MD.FilterChip {
                            required property var modelData

                            text: modelData.name
                            checked: (root.info.protonId ?? "") === modelData.id
                            onClicked: LibraryFacade.setGameProtonId(root.gameId, modelData.id)
                        }
                    }
                }
            }
            ColumnLayout {
                visible: root.onLinux && root.installed && root.gameId.length > 0
                Layout.fillWidth: true
                spacing: MD.Token.spacing.small

                MD.Label {
                    text: qsTr("Denuvo runtime (Artitux)")
                    typescale: MD.Token.typescale.title_small
                }

                MD.Label {
                    Layout.fillWidth: true
                    text: qsTr("Run this game through Artitux. Default uses Artitux for DRM-marked games when enabled in Settings → Launch.")
                    color: MD.Token.color.on_surface_variant
                    typescale: MD.Token.typescale.body_small
                    wrapMode: Text.WordWrap
                }

                Flow {
                    Layout.fillWidth: true
                    spacing: MD.Token.spacing.small

                    MD.FilterChip {
                        text: qsTr("Default")
                        checked: !(root.info.artituxMode ?? "").length
                        onClicked: LibraryFacade.setGameArtituxMode(root.gameId, "")
                    }

                    MD.FilterChip {
                        text: qsTr("On")
                        checked: (root.info.artituxMode ?? "") === "on"
                        onClicked: LibraryFacade.setGameArtituxMode(root.gameId, "on")
                    }

                    MD.FilterChip {
                        text: qsTr("Off")
                        checked: (root.info.artituxMode ?? "") === "off"
                        onClicked: LibraryFacade.setGameArtituxMode(root.gameId, "off")
                    }
                }

                MD.Label {
                    Layout.fillWidth: true
                    visible: !!(root.info.hasDrm || root.info.drmFlagged)
                    text: qsTr("Sprout marks this game as DRM-protected, so Default runs it through Artitux when the global setting is on.")
                    color: MD.Token.color.on_surface_variant
                    typescale: MD.Token.typescale.body_small
                    wrapMode: Text.WordWrap
                }

                MD.Label {
                    Layout.fillWidth: true
                    visible: !!root.info.usesProton && Core.artitux.checked && !Core.artitux.ready
                            && Core.artitux.requested(root.info.artituxMode ?? "",
                                                      !!root.info.drmFlagged, Core.settings.artituxEnabled)
                    text: qsTr("Artitux requirements are not met yet. Check them in Settings → Launch.")
                    color: MD.Token.color.error
                    typescale: MD.Token.typescale.body_small
                    wrapMode: Text.WordWrap
                }
            }
            GameSettingsRuntimePanel {
                id: runtimePanel
                Layout.fillWidth: true
                page: root
            }
        }

        MD.Divider { Layout.fillWidth: true }
        ColumnLayout {
            Layout.fillWidth: true
            spacing: MD.Token.spacing.small
            SectionTitle { text: qsTr("Files and updates") }
            GameDlcPanel {
                id: dlcPanel
                Layout.fillWidth: true
                visible: root.installed && root.info.sourceId === "steamidra"
                gameId: root.gameId
                gameTitle: root.info.title || ""
                busy: root.gameBusy
                blocked: root.externalReFix || !!root.info.installUnavailable
                revision: root.detailsRevision
            }
            RowLayout {
                Layout.fillWidth: true
                visible: root.installed
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: MD.Token.spacing.extra_small
                    MD.Label {
                        text: qsTr("Automatic updates")
                        typescale: MD.Token.typescale.body_large
                    }
                    MD.Label {
                        Layout.fillWidth: true
                        text: root.externalReFix ? qsTr("Updates paused while ReFix is installed.") : qsTr("Updates start after the catalog loads.")
                        color: MD.Token.color.on_surface_variant
                        typescale: MD.Token.typescale.body_small
                        wrapMode: Text.WordWrap
                    }
                }
                MD.Switch {
                    Accessible.name: qsTr("Automatic updates")
                    enabled: !root.externalReFix
                    checked: !root.externalReFix && root.info.autoUpdate !== false
                    onToggled: LibraryFacade.setGameAutoUpdate(root.gameId, checked)
                }
            }
            MD.Label {
                Layout.fillWidth: true
                Layout.topMargin: MD.Token.spacing.small
                visible: root.installed
                text: {
                    if (root.verifyingFiles) return qsTr("Verifying files")
                    if (LibraryFacade.gameRunning && LibraryFacade.runningGameId === root.gameId) return qsTr("Stop the game to verify its files.")
                    if (LibraryFacade.runtimeSetupInProgress && LibraryFacade.runtimeSetupGameId === root.gameId) return qsTr("Wait for setup to finish.")
                    if (root.gameBusy) return qsTr("Wait for the current task to finish.")
                    if (root.info.installUnavailable) return qsTr("Game folder unavailable.")
                    if (root.externalReFix) return qsTranslate("ReFix", "Use the official ReFix uninstaller before changing modes, updating or verifying files.")
                    if (root.managed) return qsTranslate("OfflineMode", "Select Original files before verifying game files.")
                    if (!root.canVerifyFiles) return qsTr("Verification is unavailable for this installation.")
                    return qsTr("Repair missing or damaged files.")
                }
                color: MD.Token.color.on_surface_variant
                typescale: MD.Token.typescale.body_small
                wrapMode: Text.WordWrap
            }
            Flow {
                Layout.fillWidth: true
                visible: root.installed
                spacing: MD.Token.spacing.small
                MD.Button {
                    mdState.type: MD.Enum.BtFilledTonal
                    text: qsTr("Verify files")
                    icon.name: MD.Token.icon.fact_check
                    enabled: root.canVerifyFiles && !root.gameBusy && !root.verifyingFiles
                    onClicked: root.confirmVerify(root.gameId, !!root.info.hasUpdate)
                }
                MD.Button {
                    visible: root.canForceUpdate
                    mdState.type: MD.Enum.BtText
                    text: qsTr("Force update")
                    icon.name: MD.Token.icon.refresh
                    enabled: root.canForceUpdate && !root.gameBusy && !root.verifyingFiles
                    onClicked: root.confirmForceUpdate(root.gameId)
                }
                MD.Button {
                    mdState.type: MD.Enum.BtText
                    text: qsTr("Open game folder")
                    icon.name: MD.Token.icon.folder_open
                    onClicked: LibraryFacade.openGameFolder(root.gameId)
                }
            }
            MD.Button {
                id: installationDetails
                mdState.type: MD.Enum.BtText
                text: qsTr("Installation details")
                icon.name: checked ? MD.Token.icon.expand_less : MD.Token.icon.expand_more
                checkable: true
            }
            ColumnLayout {
                Layout.fillWidth: true
                visible: installationDetails.checked
                spacing: MD.Token.spacing.small
                Repeater {
                    model: [
                        { label: qsTr("Source"), value: root.sourceLabel },
                        { label: qsTr("Version"), value: root.info.version ?? "" },
                        { label: qsTr("Size"), value: root.info.sizeLabel || "-" },
                        {
                            label: qsTr("DLC"),
                            value: root.installedDlcCount > 0
                                   ? String(root.installedDlcCount)
                                   : qsTr("None")
                        },
                        { label: qsTr("Install type"), value: root.info.installKindLabel ?? "" },
                        { label: qsTr("Game engine"), value: detection.engine },
                        { label: qsTr("Executable type"), value: detection.platform },
                        { label: qsTr("Multiplayer components"), value: detection.components },
                        { label: qsTr("Steam API files"), value: (root.info.steamApiPaths ?? []).join("\n") },
                        {
                            label: qsTr("Compatibility mode"),
                            value: compatibilitySelector.activeLabel || root.info.compatibilityMode || qsTr("Original files")
                        },
                        {
                            label: qsTr("Online Fix"),
                            value: root.info.onlineFixRelevant
                                   ? (root.info.onlineFixLabel || qsTr("Not installed"))
                                   : qsTr("Not needed")
                        },
                        {
                            label: qsTr("Steamless"),
                            value: root.info.steamlessRelevant
                                   ? (root.info.steamlessLabel || qsTr("Not needed"))
                                   : qsTr("Not needed")
                        },
                        {
                            label: qsTr("Install path"),
                            value: root.playable
                                   ? (root.info.installPath || "-")
                                   : (root.isInstalling
                                          ? qsTr("Installing…")
                                          : root.readyToInstall || root.installFailed
                                            || root.downloadFailed
                                          ? qsTr("Waiting to install")
                                          : qsTr("-"))
                        },
                        {
                            label: qsTr("Download"),
                            value: root.info.downloadPath || "-"
                        }
                    ]

                    RowLayout {
                        required property var modelData
                        visible: !!modelData.value && modelData.value !== "-"
                        Layout.fillWidth: true
                        spacing: MD.Token.spacing.small

                        // One third / two thirds by stretch: sizing from parent.width here
                        // made the row re-lay itself out ("recursive rearrange").
                        MD.Label {
                            Layout.fillWidth: true
                            Layout.preferredWidth: 0
                            Layout.horizontalStretchFactor: 1
                            Layout.alignment: Qt.AlignTop
                            wrapMode: Text.WordWrap
                            text: modelData.label
                            color: MD.Token.color.on_surface_variant
                            typescale: MD.Token.typescale.body_medium
                        }

                        MD.Label {
                            Layout.fillWidth: true
                            Layout.preferredWidth: 0
                            Layout.horizontalStretchFactor: 2
                            text: modelData.value
                            typescale: MD.Token.typescale.body_medium
                            wrapMode: Text.WrapAnywhere
                        }
                    }
                }
            }
        }

        MD.Divider { Layout.fillWidth: true; visible: root.installed }
        ColumnLayout {
            visible: root.installed
            Layout.fillWidth: true
            spacing: MD.Token.spacing.small
            SectionTitle { text: qsTr("Shortcuts") }
            Flow {
                Layout.fillWidth: true
                spacing: MD.Token.spacing.small
                MD.Button {
                    text: qsTr("Create shortcut")
                    mdState.type: MD.Enum.BtFilledTonal
                    icon.name: MD.Token.icon.expand_more
                    onClicked: shortcuts.open()
                    MD.Menu {
                        id: shortcuts
                        y: parent.height
                        autoClose: true
                        MD.MenuItem {
                            text: qsTr("Desktop shortcut")
                            onTriggered: LibraryFacade.createGameDesktopShortcut(root.gameId)
                        }
                        MD.MenuItem {
                            text: qsTr("Start menu shortcut")
                            onTriggered: LibraryFacade.createGameStartMenuShortcut(root.gameId)
                        }
                    }
                }
                MD.Button {
                    text: qsTr("Add to Steam")
                    mdState.type: MD.Enum.BtText
                    icon.name: MD.Token.icon.sports_esports
                    onClicked: LibraryFacade.addGameToSteam(root.gameId)
                }
            }
        }
        Item { Layout.preferredHeight: MD.Token.spacing.extra_small }
    }

    Dialogs.FileDialog {
        id: offlineDllPicker
        property string entryId
        title: qsTr("Choose a Steam API DLL")
        nameFilters: [qsTr("Steam API DLLs (steam_api.dll steam_api64.dll)")]
        onAccepted: {
            LibraryFacade.setGameCompatibilityMode(entryId, "offline", selectedFile)
            root.detailsRevision++
        }
    }

    Dialogs.FolderDialog {
        id: packagePicker
        title: qsTr("Choose the extracted Online Fix package folder")
        onAccepted: {
            packageDialog.folder = selectedFolder
            packageDialog.open()
        }
    }

    MD.Dialog {
        id: packageDialog
        parent: Overlay.overlay
        modal: true
        width: Math.min(440, Overlay.overlay ? Overlay.overlay.width - 48 : 440)
        property string entryId
        property string gameTitle
        property bool restore
        property url folder
        title: restore ? qsTr("Restore pre-import files?") : qsTr("Import package for %1?").arg(gameTitle)
        contentItem: MD.Label {
            wrapMode: Text.WrapAnywhere
            text: packageDialog.restore
                  ? qsTr("Restore the previous files for %1 and remove files added by the import. This replaces later edits to those files.").arg(packageDialog.gameTitle)
                  : qsTr("Sprout will copy the contents of this folder into %1 and back up files it replaces.\n\n%2").arg(packageDialog.gameTitle).arg(packageDialog.folder.toString())
        }
        footer: MD.DialogButtonBox {
            MD.Button {
                text: qsTr("Cancel")
                mdState.type: MD.Enum.BtText
                DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
                onClicked: packageDialog.close()
            }
            MD.Button {
                text: packageDialog.restore ? qsTr("Restore") : qsTr("Import")
                mdState.type: MD.Enum.BtFilled
                DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
                onClicked: {
                    packageDialog.close()
                    if (packageDialog.restore)
                        LibraryFacade.restoreGameOnlineFixPackage(packageDialog.entryId)
                    else
                        LibraryFacade.importGameOnlineFixPackage(packageDialog.entryId, packageDialog.folder)
                    root.detailsRevision++
                }
            }
        }
    }

    MD.Dialog {
        id: verifyDialog
        parent: Overlay.overlay
        modal: true
        width: Math.min(440, Overlay.overlay ? Overlay.overlay.width - 48 : 440)
        title: qsTr("Verify game files?")

        property string entryId: ""
        property bool withUpdate: false
        property bool dlcRisk: false

        onAboutToShow: {
            dlcRisk = InstallFacade.catalogUpdateHasDlcRisk(entryId)
        }

        contentItem: ColumnLayout {
            spacing: MD.Token.spacing.medium
            width: verifyDialog.width - verifyDialog.horizontalPadding * 2

            MD.Label {
                Layout.fillWidth: true
                text: qsTr("Every file is checked against the source. Missing or damaged files are downloaded again, and modded game files go back to the originals.")
                wrapMode: Text.WordWrap
                typescale: MD.Token.typescale.body_medium
                color: MD.Token.color.on_surface_variant
            }

            MD.Label {
                Layout.fillWidth: true
                visible: verifyDialog.withUpdate
                text: verifyDialog.dlcRisk
                      ? qsTr("The available update is installed too. The source lists some of your installed DLC as unavailable.")
                      : qsTr("The available update is installed too.")
                wrapMode: Text.WordWrap
                typescale: MD.Token.typescale.body_medium
                color: verifyDialog.dlcRisk ? MD.Token.color.error : MD.Token.color.on_surface_variant
            }
        }

        footer: Item {
            implicitHeight: verifyFooterRow.implicitHeight + MD.Token.spacing.medium

            MD.DialogButtonBox {
                id: verifyFooterRow
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top

                MD.Button {
                    mdState.type: MD.Enum.BtText
                    text: qsTr("Cancel")
                    DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
                    onClicked: verifyDialog.close()
                }

                MD.Button {
                    mdState.type: MD.Enum.BtFilled
                    text: qsTr("Verify")
                    DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
                    onClicked: {
                        const id = verifyDialog.entryId
                        verifyDialog.close()
                        // Close the sheet so the game page shows the progress.
                        if (root.visible)
                            root.close()
                        InstallFacade.verifyGameFiles(id)
                    }
                }
            }
        }
    }

    MD.Dialog {
        id: forceUpdateDialog
        parent: Overlay.overlay
        modal: true
        width: Math.min(440, Overlay.overlay ? Overlay.overlay.width - 48 : 440)
        title: qsTr("Force update?")

        property string entryId: ""
        property bool dlcRisk: false

        onAboutToShow: {
            dlcRisk = InstallFacade.forceUpdateDlcRisk(entryId)
        }

        contentItem: ColumnLayout {
            spacing: MD.Token.spacing.medium
            width: forceUpdateDialog.width - forceUpdateDialog.horizontalPadding * 2

            MD.Label {
                Layout.fillWidth: true
                text: qsTr("Every file is checked against the source's latest manifests. Missing or changed files are downloaded again, even when no update is shown.")
                wrapMode: Text.WordWrap
                typescale: MD.Token.typescale.body_medium
                color: MD.Token.color.on_surface_variant
            }

            MD.Label {
                Layout.fillWidth: true
                visible: forceUpdateDialog.dlcRisk
                text: qsTr("The source lists some of your installed DLC as unavailable. Updating may break them.")
                wrapMode: Text.WordWrap
                typescale: MD.Token.typescale.body_medium
                color: MD.Token.color.error
            }
        }

        footer: Item {
            implicitHeight: forceUpdateFooterRow.implicitHeight + MD.Token.spacing.medium

            MD.DialogButtonBox {
                id: forceUpdateFooterRow
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top

                MD.Button {
                    mdState.type: MD.Enum.BtText
                    text: qsTr("Cancel")
                    DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
                    onClicked: forceUpdateDialog.close()
                }

                MD.Button {
                    mdState.type: MD.Enum.BtFilled
                    text: qsTr("Force update")
                    DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
                    onClicked: {
                        const id = forceUpdateDialog.entryId
                        forceUpdateDialog.close()
                        if (root.visible)
                            root.close()
                        InstallFacade.forceUpdateCatalogEntry(id)
                    }
                }
            }
        }
    }
}
