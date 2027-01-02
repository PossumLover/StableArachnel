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
    property bool sdkDetected: false
    property bool configComplete: false
    required property bool canSave
    property alias expanded: eosToggle.checked
    signal saved()

    readonly property bool hasCustomDraft: !!(config.productId || config.sandboxId || config.deploymentId
                                              || config.clientId || config.hasClientSecret)
    readonly property bool customRequested: config.useCustomApp ?? hasCustomDraft
    readonly property string effectiveApp: config.effectiveApp ?? (config.keepGameApp ? "game"
        : customRequested && configComplete ? "custom" : "built-in")

    component FieldLabel: MD.Label {
        Layout.fillWidth: true
        typescale: MD.Token.typescale.label_large
    }

    component OptionSwitch: RowLayout {
        id: option
        required property string label
        property alias checked: toggle.checked
        signal toggled(bool checked)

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
            onToggled: option.toggled(checked)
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
            if (panel.effectiveApp === "game")
                return qsTr("EOS SDK detected. Plugin installed. Using the game's Epic app (KeepGameApp).")
            if (panel.effectiveApp === "custom")
                return qsTr("EOS SDK detected. Plugin installed. Using your custom Epic app.")
            if (panel.customRequested && panel.hasCustomDraft && !panel.configComplete)
                return qsTr("Using the built-in Epic app. Incomplete custom credentials stay in Sprout.")
            return qsTr("EOS SDK detected. Plugin installed. Using UC-ONLINE2's built-in Epic app.")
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
            eosCustomApp.checked = panel.customRequested
            eosNoPresence.checked = !!cfg.noPresence
            eosVerboseLog.checked = !!cfg.verboseLog
            eosAnonAuth.checked = !!cfg.anonAuth
            eosSteamAccounts.checked = !!cfg.steamAccounts
        }
    }

    ColumnLayout {
        visible: eosToggle.checked
        Layout.fillWidth: true
        spacing: MD.Token.spacing.small

        MD.Label {
            Layout.fillWidth: true
            text: qsTr("The built-in Epic app is ready to use. All players must use the same Epic app to find each other.")
            color: MD.Token.color.on_surface_variant
            typescale: MD.Token.typescale.body_small
            wrapMode: Text.WordWrap
        }

        OptionSwitch {
            id: eosKeepGameApp
            label: qsTr("Keep game App ID (KeepGameApp)")
        }

        OptionSwitch {
            id: eosCustomApp
            objectName: "eosCustomApp"
            label: qsTr("Use my own Epic app")
            enabled: !eosKeepGameApp.checked
            onToggled: function(enabled) {
                if (enabled) {
                    checked = false
                    customAppDialog.open()
                }
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            spacing: MD.Token.spacing.small
            visible: eosCustomApp.checked && !eosKeepGameApp.checked

            MD.Label {
                Layout.fillWidth: true
                text: qsTr("Enter all five credentials to use your own session pool. Partial entries stay in Sprout and the built-in app remains active. Complete credentials are written in plain text to union-crax.ini when your custom app is active.")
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
        }

        FieldLabel { text: qsTr("Display name") }
        AppTextField {
            id: eosDisplayName
            Layout.fillWidth: true
            Accessible.name: qsTr("Display name")
            placeholderText: qsTr("Player")
        }

        OptionSwitch {
            id: eosNoPresence
            label: qsTr("Disable EOS presence (NoPresence)")
        }
        OptionSwitch {
            id: eosAnonAuth
            objectName: "eosAnonAuth"
            label: qsTr("Anonymous Epic account login (AnonAuth)")
        }
        MD.Label {
            Layout.fillWidth: true
            text: qsTr("For games that require an Epic account login before EOS Connect, such as Risk of Rain 2.")
            color: MD.Token.color.on_surface_variant
            typescale: MD.Token.typescale.body_small
            wrapMode: Text.WordWrap
        }
        OptionSwitch {
            id: eosSteamAccounts
            objectName: "eosSteamAccounts"
            label: qsTr("Report a linked Steam account (SteamAccounts)")
        }
        MD.Label {
            Layout.fillWidth: true
            text: panel.config.steamAccountsDefault
                ? qsTr("Enabled by default for this game. You can turn it off if needed.")
                : qsTr("For games requiring a linked Steam account or rejecting anonymous players.")
            color: MD.Token.color.on_surface_variant
            typescale: MD.Token.typescale.body_small
            wrapMode: Text.WordWrap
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
                    useCustomApp: eosCustomApp.checked,
                    noPresence: eosNoPresence.checked,
                    verboseLog: eosVerboseLog.checked,
                    anonAuth: eosAnonAuth.checked,
                    steamAccounts: eosSteamAccounts.checked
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

    MD.Dialog {
        id: customAppDialog
        objectName: "eosCustomAppConfirmation"
        parent: Overlay.overlay
        modal: true
        width: Math.min(440, Overlay.overlay ? Overlay.overlay.width - 48 : 440)
        title: qsTr("Use your own Epic app?")
        contentItem: MD.Label {
            wrapMode: Text.WordWrap
            text: qsTr("A custom Epic app uses a different session pool from UC-ONLINE2's built-in app. Everyone you play with must use the same app. Use custom credentials only if you need your own session pool or quota.")
        }
        footer: MD.DialogButtonBox {
            MD.Button {
                objectName: "cancelEosCustomApp"
                text: qsTr("Cancel")
                mdState.type: MD.Enum.BtText
                DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
                onClicked: customAppDialog.close()
            }
            MD.Button {
                objectName: "confirmEosCustomApp"
                text: qsTr("Use custom app")
                mdState.type: MD.Enum.BtFilled
                DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
                onClicked: {
                    eosCustomApp.checked = true
                    customAppDialog.close()
                }
            }
        }
    }

}
