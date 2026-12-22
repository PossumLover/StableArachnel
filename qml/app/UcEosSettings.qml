import QtQuick
import QtQuick.Layouts
import Arachnel.Core 1.0
import Qcm.Material as MD

ColumnLayout {
    id: panel

    required property string gameId
    required property var config
    required property bool pluginPresent
    property bool sdkDetected: false
    property bool configComplete: false
    required property bool canSave
    property alias expanded: eosToggle.checked
    signal saved()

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
        objectName: "eosStatus"
        Layout.fillWidth: true
        visible: panel.sdkDetected
        text: {
            if (!panel.pluginPresent)
                return qsTr("Epic Online Services SDK detected.")
            if (panel.config.keepGameApp)
                return qsTr("EOS SDK detected. Plugin installed. KeepGameApp is selected.")
            if (panel.configComplete)
                return qsTr("EOS SDK detected. Plugin installed. Custom application settings saved.")
            if (panel.config.productId || panel.config.sandboxId || panel.config.deploymentId
                    || panel.config.clientId || panel.config.hasClientSecret)
                return qsTr("EOS SDK detected. Plugin installed. Incomplete application settings stay in Sprout.")
            return qsTr("EOS SDK detected. Plugin installed. No custom application configured.")
        }
        typescale: MD.Token.typescale.body_small
        color: MD.Token.color.on_surface_variant
        wrapMode: Text.WordWrap
    }

    MD.Label {
        Layout.fillWidth: true
        visible: !panel.pluginPresent
        text: qsTr("EOS_custom.dll is missing or unreadable. Sprout will try to repair it at launch.")
        color: MD.Token.color.error
        wrapMode: Text.WordWrap
    }

    MD.Button {
        id: eosToggle
        Layout.fillWidth: true
        checkable: true
        mdState.type: MD.Enum.BtText
        icon.name: checked ? MD.Token.icon.expand_less : MD.Token.icon.expand_more
        text: qsTr("EOS_custom plugin settings")
        onCheckedChanged: {
            eosClientSecret.clear()
            clearSecret.checked = false
            if (!checked)
                return
            const cfg = panel.config
            eosProductId.text = cfg.productId ?? ""
            eosSandboxId.text = cfg.sandboxId ?? ""
            eosDeploymentId.text = cfg.deploymentId ?? ""
            eosClientId.text = cfg.clientId ?? ""
            eosDisplayName.text = cfg.displayName ?? ""
            eosKeepGameApp.checked = !!cfg.keepGameApp
            eosNoPresence.checked = !!cfg.noPresence
            eosVerboseLog.checked = !!cfg.verboseLog
        }
    }

    ColumnLayout {
        visible: eosToggle.checked
        Layout.fillWidth: true
        spacing: MD.Token.spacing.small

        MD.Label {
            Layout.fillWidth: true
            text: qsTr("Enter all five Epic credentials to redirect EOS. Partial entries stay in Sprout. The plugin reads complete credentials in plain text from union-crax.ini while this mode is active. KeepGameApp works without credentials.")
            color: MD.Token.color.on_surface_variant
            typescale: MD.Token.typescale.body_small
            wrapMode: Text.WordWrap
        }

        FieldLabel { text: qsTr("Epic Product ID") }
        AppTextField {
            id: eosProductId
            Layout.fillWidth: true
            Accessible.name: qsTr("Epic Product ID")
            placeholderText: qsTr("ProductId")
        }
        FieldLabel { text: qsTr("Epic Sandbox ID") }
        AppTextField {
            id: eosSandboxId
            Layout.fillWidth: true
            Accessible.name: qsTr("Epic Sandbox ID")
            placeholderText: qsTr("SandboxId")
        }
        FieldLabel { text: qsTr("Epic Deployment ID") }
        AppTextField {
            id: eosDeploymentId
            Layout.fillWidth: true
            Accessible.name: qsTr("Epic Deployment ID")
            placeholderText: qsTr("DeploymentId")
        }
        FieldLabel { text: qsTr("Epic Client ID") }
        AppTextField {
            id: eosClientId
            Layout.fillWidth: true
            Accessible.name: qsTr("Epic Client ID")
            placeholderText: qsTr("ClientId")
        }
        FieldLabel { text: qsTr("Epic Client Secret") }
        AppTextField {
            id: eosClientSecret
            objectName: "eosClientSecret"
            Layout.fillWidth: true
            Accessible.name: qsTr("Epic Client Secret")
            enabled: !clearSecret.checked
            placeholderText: panel.config.hasClientSecret ? qsTr("Leave blank to keep the saved secret") : qsTr("ClientSecret")
            echoMode: TextInput.Password
            inputMethodHints: Qt.ImhHiddenText | Qt.ImhSensitiveData | Qt.ImhNoPredictiveText
        }
        MD.Button {
            id: clearSecret
            objectName: "clearSecret"
            visible: !!panel.config.hasClientSecret
            checkable: true
            mdState.type: MD.Enum.BtText
            text: checked ? qsTr("Undo secret removal") : qsTr("Remove secret on save")
            onClicked: eosClientSecret.clear()
        }

        FieldLabel { text: qsTr("Display name") }
        AppTextField {
            id: eosDisplayName
            Layout.fillWidth: true
            Accessible.name: qsTr("Display name")
            placeholderText: qsTr("Player")
        }

        OptionSwitch {
            id: eosKeepGameApp
            label: qsTr("Keep game App ID (KeepGameApp)")
        }
        OptionSwitch {
            id: eosNoPresence
            label: qsTr("Disable EOS presence (NoPresence)")
        }
        OptionSwitch {
            id: eosVerboseLog
            label: qsTr("Verbose plugin log (VerboseLog)")
        }

        MD.Button {
            Layout.fillWidth: true
            mdState.type: MD.Enum.BtFilledTonal
            objectName: "saveEosSettings"
            enabled: panel.canSave
            text: qsTr("Save EOS settings")
            onClicked: {
                const values = {
                    productId: eosProductId.text,
                    sandboxId: eosSandboxId.text,
                    deploymentId: eosDeploymentId.text,
                    clientId: eosClientId.text,
                    displayName: eosDisplayName.text,
                    keepGameApp: eosKeepGameApp.checked,
                    noPresence: eosNoPresence.checked,
                    verboseLog: eosVerboseLog.checked
                }
                if (clearSecret.checked || eosClientSecret.text.length > 0)
                    values.clientSecret = clearSecret.checked ? "" : eosClientSecret.text
                if (LibraryFacade.setGameUcSettings(panel.gameId, values)) {
                    panel.expanded = false
                    panel.saved()
                }
            }
        }
    }
}
