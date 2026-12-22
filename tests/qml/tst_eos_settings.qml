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

        function test_detection() {
            const status = findChild(panel, "eosStatus")
            verify(!status.visible)
            panel.sdkDetected = true
            verify(status.visible)
            verify(status.text.includes("Incomplete"))
            panel.configComplete = true
            verify(status.text.includes("settings saved"))
            panel.configComplete = false
            panel.pluginPresent = false
            verify(!status.text.includes("installed"))
            panel.pluginPresent = true
            panel.sdkDetected = false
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
