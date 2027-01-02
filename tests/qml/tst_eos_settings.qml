import QtQuick
import QtTest
import Arachnel.Core 1.0
import Qcm.Material as MD

MD.Pane {
    width: 480
    height: 960
    UcEosSettings {
        id: panel
        width: parent.width
        gameId: "example"
        config: ({ hasClientSecret: true, productId: "product" })
        pluginPresent: true
        canSave: true
    }

    TestCase {
        name: "EosSettings"
        when: windowShown

        function init() {
            panel.expanded = false
            panel.sdkDetected = false
            panel.configComplete = false
            panel.pluginPresent = true
            panel.config = ({ hasClientSecret: true, productId: "product" })
            LibraryFacade.acceptEos = true
        }

        function test_detection() {
            const status = findChild(panel, "eosStatus")
            verify(!status.visible)
            panel.sdkDetected = true
            verify(status.visible)
            verify(status.text.includes("Incomplete"))
            panel.configComplete = true
            verify(status.text.includes("custom Epic app"))
            panel.configComplete = false
            panel.config = ({ useCustomApp: false })
            verify(status.text.includes("built-in Epic app"))
            panel.pluginPresent = false
            verify(!status.text.includes("installed"))
            panel.pluginPresent = true
            panel.sdkDetected = false
        }

        function test_builtInAndCustomConfirmation() {
            panel.sdkDetected = true
            panel.config = ({ useCustomApp: false, effectiveApp: "built-in",
                              steamAccounts: true, steamAccountsDefault: true,
                              productId: "saved-product", hasClientSecret: true })
            panel.expanded = true
            const custom = findChild(panel, "eosCustomApp")
            const secret = findChild(panel, "eosClientSecret")
            const dialog = findChild(panel, "eosCustomAppConfirmation")
            verify(!custom.checked && !secret.visible)
            verify(findChild(panel, "eosStatus").text.includes("built-in Epic app"))
            custom.checked = true
            custom.toggled(true)
            tryVerify(() => dialog.visible)
            verify(!custom.checked && !secret.visible)
            findChild(dialog, "cancelEosCustomApp").clicked()
            tryVerify(() => !dialog.visible)
            verify(!custom.checked)
            custom.checked = true
            custom.toggled(true)
            tryVerify(() => dialog.visible)
            findChild(dialog, "confirmEosCustomApp").clicked()
            tryVerify(() => !dialog.visible)
            verify(custom.checked && secret.visible)

            const steam = findChild(panel, "eosSteamAccounts")
            const anon = findChild(panel, "eosAnonAuth")
            verify(steam.checked)
            steam.checked = false
            anon.checked = true
            custom.checked = false
            findChild(panel, "saveEosSettings").clicked()
            compare(LibraryFacade.eosValues.useCustomApp, false)
            compare(LibraryFacade.eosValues.steamAccounts, false)
            compare(LibraryFacade.eosValues.anonAuth, true)
            compare(LibraryFacade.eosValues.productId, "saved-product")
            verify(!("clientSecret" in LibraryFacade.eosValues))
        }

        function test_keepReplaceAndRemoveSecret() {
            panel.expanded = true
            const secret = findChild(panel, "eosClientSecret")
            const clear = findChild(panel, "clearSecret")
            const save = findChild(panel, "saveEosSettings")
            compare(secret.text, "")
            save.clicked()
            compare(LibraryFacade.eosValues.productId, "product")
            verify(!("clientSecret" in LibraryFacade.eosValues))

            panel.expanded = true
            secret.text = "replacement"
            LibraryFacade.acceptEos = false
            save.clicked()
            verify(panel.expanded)
            compare(secret.text, "replacement")
            LibraryFacade.acceptEos = true
            save.clicked()
            compare(LibraryFacade.eosValues.clientSecret, "replacement")
            verify(!panel.expanded)
            compare(secret.text, "")

            panel.expanded = true
            clear.checked = true
            save.clicked()
            compare(LibraryFacade.eosValues.clientSecret, "")
        }
    }
}
