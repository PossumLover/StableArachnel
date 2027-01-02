import QtQuick
import QtQuick.Layouts
import QtQuick.Controls
import Arachnel.Core 1.0
import Qcm.Material as MD

ColumnLayout {
    id: panel

    required property string gameId
    required property var config
    required property bool pluginPresent
    property bool photonDetected: false
    property var components: []
    property bool configComplete: false
    property string authUrl: "https://photon.lukewarmsodas.workers.dev"
    required property bool canSave
    property alias expanded: photonToggle.checked
    signal saved()

    readonly property bool hasRealtime: components.includes("Realtime") || components.includes("PUN")
    readonly property bool hasVoice: components.includes("Voice")
    readonly property bool hasFusion: components.includes("Fusion")
    readonly property bool localSupported: config.localSupported ?? (!hasFusion && (hasRealtime || components.includes("Bolt")))
    readonly property bool cloudSupported: config.cloudSupported ?? (hasFusion || (hasRealtime && !components.includes("Bolt")))
    readonly property string savedMode: config.mode ?? "automatic"
    readonly property string effectiveMode: config.effectiveMode ?? (localSupported ? "local" : "cloud")
    property string selectedMode: savedMode
    readonly property string previewMode: selectedMode === "automatic"
        ? (localSupported ? "local" : cloudSupported ? "cloud" : "keep-game-app") : selectedMode
    readonly property bool usingCloud: previewMode === "cloud"
    readonly property bool selectionAvailable: selectedMode === "automatic" || selectedMode === "keep-game-app"
        || (selectedMode === "local" && localSupported) || (selectedMode === "cloud" && cloudSupported)
    readonly property bool hasCustomConfig: !!(config.realtimeAppId || config.voiceAppId || config.fusionAppId)

    component AppIdField: AppTextField {
        Layout.fillWidth: true
        readonly property string value: text.trim()
        readonly property bool valid: !value || (value !== "00000000-0000-0000-0000-000000000000"
            && /^[\da-f]{8}-(?:[\da-f]{4}-){3}[\da-f]{12}$/i.test(value))
    }

    component FieldLabel: MD.Label {
        Layout.fillWidth: true
        typescale: MD.Token.typescale.label_large
    }

    component OptionSwitch: RowLayout {
        id: option
        required property string label
        property alias checked: toggle.checked

        Layout.fillWidth: true
        spacing: MD.Token.spacing.medium
        MD.Label {
            Layout.fillWidth: true
            text: option.label
            typescale: MD.Token.typescale.body_large
            wrapMode: Text.WordWrap
        }
        MD.Switch {
            id: toggle
            Accessible.name: option.label
        }
    }

    onVisibleChanged: {
        if (!visible)
            expanded = false
    }

    spacing: MD.Token.spacing.small

    MD.Label {
        objectName: "photonStatus"
        Layout.fillWidth: true
        visible: panel.photonDetected
        text: {
            if (!panel.pluginPresent)
                return qsTr("Photon components detected.")
            if (panel.config.pendingMigration)
                return qsTr("Photon will switch to Local mode on the next launch.")
            if (panel.effectiveMode === "local")
                return qsTr("Photon components detected. Plugin installed. Local mode is selected.")
            if (panel.effectiveMode === "keep-game-app")
                return qsTr("Photon components detected. Plugin installed. Keep game app is selected.")
            if (panel.configComplete && panel.hasCustomConfig)
                return qsTr("Photon components detected. Plugin installed. Custom Photon application settings saved.")
            if (panel.configComplete)
                return qsTr("Photon components detected. Plugin installed. Shared Photon application configured.")
            if (panel.hasCustomConfig)
                return qsTr("Photon components detected. Plugin installed. Incomplete Photon application settings stay in Sprout.")
            return qsTr("Photon components detected. No Photon application configured.")
        }
        typescale: MD.Token.typescale.body_small
        color: MD.Token.color.on_surface_variant
        wrapMode: Text.WordWrap
    }

    MD.Label {
        Layout.fillWidth: true
        visible: !panel.pluginPresent && panel.configComplete
        text: qsTr("photon_universal.dll is missing or unreadable. Sprout will try to repair it at launch.")
        color: MD.Token.color.error
        wrapMode: Text.WordWrap
    }

    MD.Label {
        objectName: "photonLocalWarning"
        Layout.fillWidth: true
        visible: panel.effectiveMode === "local" && panel.configComplete
        text: qsTr("Every player needs Local mode enabled. Older Sprout or UC-ONLINE2 setups using Photon apps cannot join local sessions.")
        color: MD.Token.color.on_surface_variant
        typescale: MD.Token.typescale.body_small
        wrapMode: Text.WordWrap
    }

    MD.Button {
        id: photonToggle
        Layout.fillWidth: true
        checkable: true
        mdState.type: MD.Enum.BtText
        icon.name: checked ? MD.Token.icon.expand_less : MD.Token.icon.expand_more
        text: qsTr("Photon plugin settings")
        onCheckedChanged: {
            if (!checked)
                return
            const cfg = panel.config
            photonRealtimeAppId.text = cfg.realtimeAppId ?? ""
            photonVoiceAppId.text = cfg.voiceAppId ?? ""
            photonFusionAppId.text = cfg.fusionAppId ?? ""
            photonNickname.text = cfg.nickname ?? ""
            panel.selectedMode = panel.savedMode
            photonVerboseLog.checked = !!cfg.verboseLog
        }
    }

    ColumnLayout {
        visible: photonToggle.checked
        Layout.fillWidth: true
        spacing: MD.Token.spacing.small

        FieldLabel { text: qsTr("Photon multiplayer mode") }
        MD.ComboBox {
            id: modeSelector
            objectName: "photonModeSelector"
            Layout.fillWidth: true
            Accessible.name: qsTr("Photon multiplayer mode")
            textRole: "label"
            valueRole: "value"
            implicitContentWidthPolicy: ComboBox.WidestText
            model: {
                const modes = [{ label: qsTr("Automatic (recommended)"), value: "automatic" }]
                if (panel.localSupported || panel.savedMode === "local")
                    modes.push({ label: panel.localSupported ? qsTr("Local (Steam relay)") : qsTr("Local (unavailable)"), value: "local" })
                if (panel.cloudSupported || panel.savedMode === "cloud")
                    modes.push({ label: panel.cloudSupported ? qsTr("Cloud (shared or custom apps)") : qsTr("Cloud (unavailable)"), value: "cloud" })
                modes.push({ label: qsTr("Keep game app"), value: "keep-game-app" })
                return modes
            }
            currentIndex: model.findIndex(item => item.value === panel.selectedMode)
            onActivated: function(index) {
                if (index >= 0 && index < count)
                    panel.selectedMode = model[index].value
                currentIndex = Qt.binding(() => model.findIndex(item => item.value === panel.selectedMode))
            }
        }

        MD.Label {
            objectName: "photonModeWarning"
            Layout.fillWidth: true
            visible: panel.selectedMode !== panel.savedMode || !panel.selectionAvailable || panel.previewMode === "local"
            text: !panel.selectionAvailable
                ? qsTr("This mode is unavailable for the detected Photon backend. Select an available mode.")
                : panel.previewMode === "local"
                    ? qsTr("Local mode uses Steam to connect players. Everyone must enable it. Older Photon app configurations cannot join local sessions.")
                    : qsTr("Changing multiplayer modes can prevent you from joining your previous group. Everyone must select compatible Photon settings.")
            color: MD.Token.color.on_surface_variant
            typescale: MD.Token.typescale.body_small
            wrapMode: Text.WordWrap
        }

        MD.Label {
            Layout.fillWidth: true
            visible: panel.usingCloud
            text: qsTr("Create a Realtime, Fusion or Voice Photon application, add a Custom Authentication provider at %1, uncheck rejection on authentication failure, and paste its App ID. Leave fields blank to use Sprout's shared Photon applications when available. The plugin reads these values in plain text from union-crax.ini while this mode is active.").arg(panel.authUrl)
            color: MD.Token.color.on_surface_variant
            typescale: MD.Token.typescale.body_small
            wrapMode: Text.WordWrap
        }

        FieldLabel { visible: panel.usingCloud && panel.hasRealtime; text: qsTr("Photon Realtime App ID") }
        AppIdField {
            id: photonRealtimeAppId
            visible: panel.usingCloud && panel.hasRealtime
            enabled: visible
            objectName: "photonRealtimeAppId"
            Accessible.name: qsTr("Photon Realtime App ID")
            placeholderText: qsTr("Realtime or PUN application GUID")
        }
        FieldLabel { visible: panel.usingCloud && panel.hasVoice; text: qsTr("Photon Voice App ID (optional)") }
        AppIdField {
            id: photonVoiceAppId
            visible: panel.usingCloud && panel.hasVoice
            enabled: visible
            objectName: "photonVoiceAppId"
            Accessible.name: qsTr("Photon Voice App ID")
            placeholderText: qsTr("Voice application GUID for voice-chat games")
        }
        FieldLabel { visible: panel.usingCloud && panel.hasFusion; text: qsTr("Photon Fusion App ID") }
        AppIdField {
            id: photonFusionAppId
            visible: panel.usingCloud && panel.hasFusion
            enabled: visible
            objectName: "photonFusionAppId"
            Accessible.name: qsTr("Photon Fusion App ID")
            placeholderText: qsTr("Fusion application GUID")
        }
        MD.Label {
            id: guidError
            objectName: "photonGuidError"
            Layout.fillWidth: true
            readonly property bool invalid: (photonRealtimeAppId.visible && !photonRealtimeAppId.valid)
                || (photonVoiceAppId.visible && !photonVoiceAppId.valid)
                || (photonFusionAppId.visible && !photonFusionAppId.valid)
            visible: invalid
            text: qsTr("Enter a valid GUID for each App ID or leave it blank.")
            color: MD.Token.color.error
            wrapMode: Text.WordWrap
        }
        FieldLabel { text: qsTr("Nickname (optional)") }
        AppTextField {
            id: photonNickname
            objectName: "photonNickname"
            Layout.fillWidth: true
            Accessible.name: qsTr("Nickname")
            placeholderText: qsTr("Leave blank to use your Steam name")
        }

        OptionSwitch {
            id: photonVerboseLog
            label: qsTr("Verbose plugin log (VerboseLog)")
        }

        MD.Button {
            Layout.fillWidth: true
            mdState.type: MD.Enum.BtFilledTonal
            objectName: "savePhotonSettings"
            enabled: panel.canSave && panel.selectionAvailable && !guidError.invalid
            text: qsTr("Save Photon settings")
            onClicked: {
                const values = {
                    photon: true,
                    mode: panel.selectedMode,
                    realtimeAppId: photonRealtimeAppId.valid ? photonRealtimeAppId.value : (panel.config.realtimeAppId ?? ""),
                    voiceAppId: photonVoiceAppId.valid ? photonVoiceAppId.value : (panel.config.voiceAppId ?? ""),
                    fusionAppId: photonFusionAppId.valid ? photonFusionAppId.value : (panel.config.fusionAppId ?? ""),
                    nickname: photonNickname.text,
                    verboseLog: photonVerboseLog.checked
                }
                if (LibraryFacade.setGameUcSettings(panel.gameId, values)) {
                    panel.expanded = false
                    panel.saved()
                }
            }
        }
    }
}
