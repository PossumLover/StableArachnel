import QtQuick
import QtQuick.Layouts
import Arachnel.Core 1.0
import Qcm.Material as MD

ColumnLayout {
    id: panel

    required property string gameId
    required property var config
    required property bool pluginPresent
    property bool photonDetected: false
    property bool configComplete: false
    property string authUrl: "https://photon.lukewarmsodas.workers.dev"
    required property bool canSave
    property alias expanded: photonToggle.checked
    signal saved()

    readonly property bool hasCustomConfig: !!(config.realtimeAppId || config.voiceAppId
                                                 || config.fusionAppId || config.nickname)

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
            if (panel.config.keepGameApp)
                return qsTr("Photon components detected. Plugin installed. KeepGameApp is selected.")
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
            photonKeepGameApp.checked = !!cfg.keepGameApp
            photonVerboseLog.checked = !!cfg.verboseLog
        }
    }

    ColumnLayout {
        visible: photonToggle.checked
        Layout.fillWidth: true
        spacing: MD.Token.spacing.small

        MD.Label {
            Layout.fillWidth: true
            text: qsTr("Create a Realtime, Fusion or Voice Photon application, add a Custom Authentication provider at %1, uncheck rejection on authentication failure, and paste its App ID. Leave fields blank to use Sprout's shared Photon applications when available. The plugin reads these values in plain text from union-crax.ini while this mode is active.").arg(panel.authUrl)
            color: MD.Token.color.on_surface_variant
            typescale: MD.Token.typescale.body_small
            wrapMode: Text.WordWrap
        }

        FieldLabel { text: qsTr("Photon Realtime App ID") }
        AppIdField {
            id: photonRealtimeAppId
            objectName: "photonRealtimeAppId"
            Accessible.name: qsTr("Photon Realtime App ID")
            placeholderText: qsTr("Realtime or PUN application GUID")
        }
        FieldLabel { text: qsTr("Photon Voice App ID (optional)") }
        AppIdField {
            id: photonVoiceAppId
            objectName: "photonVoiceAppId"
            Accessible.name: qsTr("Photon Voice App ID")
            placeholderText: qsTr("Voice application GUID for voice-chat games")
        }
        FieldLabel { text: qsTr("Photon Fusion App ID") }
        AppIdField {
            id: photonFusionAppId
            objectName: "photonFusionAppId"
            Accessible.name: qsTr("Photon Fusion App ID")
            placeholderText: qsTr("Fusion application GUID")
        }
        MD.Label {
            id: guidError
            objectName: "photonGuidError"
            Layout.fillWidth: true
            readonly property bool invalid: !photonRealtimeAppId.valid || !photonVoiceAppId.valid
                                            || !photonFusionAppId.valid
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
            id: photonKeepGameApp
            label: qsTr("Keep game Photon App ID (KeepGameApp)")
        }
        OptionSwitch {
            id: photonVerboseLog
            label: qsTr("Verbose plugin log (VerboseLog)")
        }

        MD.Button {
            Layout.fillWidth: true
            mdState.type: MD.Enum.BtFilledTonal
            objectName: "savePhotonSettings"
            enabled: panel.canSave && !guidError.invalid
            text: qsTr("Save Photon settings")
            onClicked: {
                const values = {
                    photon: true,
                    realtimeAppId: photonRealtimeAppId.value,
                    voiceAppId: photonVoiceAppId.value,
                    fusionAppId: photonFusionAppId.value,
                    nickname: photonNickname.text,
                    keepGameApp: photonKeepGameApp.checked,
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
