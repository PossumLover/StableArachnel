import QtQuick
import QtTest
import Arachnel.Core 1.0
import Qcm.Material as MD

MD.Pane {
    width: 480
    height: 1200
    UcPhotonSettings {
        id: panel
        width: parent.width
        gameId: "example"
        config: ({ realtimeAppId: "11111111-1111-4111-8111-111111111111", voiceAppId: "22222222-1111-4111-8111-222222222222", fusionAppId: "",
                   nickname: "Nick", keepGameApp: false, verboseLog: true })
        pluginPresent: true
        photonDetected: true
        canSave: true
    }

    TestCase {
        name: "PhotonSettings"
        when: windowShown

        function test_detection() {
            const status = findChild(panel, "photonStatus")
            verify(status.visible)
            verify(status.text.includes("Incomplete"))
            panel.configComplete = true
            verify(status.text.includes("Custom Photon application settings saved"))
            panel.config = ({ keepGameApp: true })
            verify(status.text.includes("KeepGameApp"))
            panel.configComplete = false
            panel.config = ({})
            verify(status.text.includes("No Photon application configured"))
            panel.pluginPresent = false
            verify(status.text.includes("detected"))
            panel.pluginPresent = true
            panel.config = ({ realtimeAppId: "11111111-1111-4111-8111-111111111111", voiceAppId: "22222222-1111-4111-8111-222222222222", fusionAppId: "",
                              nickname: "Nick", keepGameApp: false, verboseLog: true })
        }

        function test_invalidIds() {
            panel.expanded = true
            const save = findChild(panel, "savePhotonSettings")
            const error = findChild(panel, "photonGuidError")
            for (const name of ["photonRealtimeAppId", "photonVoiceAppId", "photonFusionAppId"]) {
                const field = findChild(panel, name)
                field.text = "bad-guid"
                verify(error.visible)
                verify(!save.enabled)
                field.text = "00000000-0000-0000-0000-000000000000"
                verify(!save.enabled)
                field.text = "  ABCDEF12-1234-4234-8234-123456789abc  "
                verify(save.enabled)
                field.text = ""
                verify(save.enabled)
                verify(!error.visible)
            }
            panel.expanded = false
        }

        function test_save() {
            panel.expanded = true
            const realtime = findChild(panel, "photonRealtimeAppId")
            const voice = findChild(panel, "photonVoiceAppId")
            const fusion = findChild(panel, "photonFusionAppId")
            const nickname = findChild(panel, "photonNickname")
            const save = findChild(panel, "savePhotonSettings")
            compare(realtime.text, "11111111-1111-4111-8111-111111111111")
            compare(voice.text, "22222222-1111-4111-8111-222222222222")
            compare(fusion.text, "")
            compare(nickname.text, "Nick")
            fusion.text = "33333333-1111-4111-8111-333333333333"
            save.clicked()
            verify(LibraryFacade.eosValues.photon)
            compare(LibraryFacade.eosValues.realtimeAppId, "11111111-1111-4111-8111-111111111111")
            compare(LibraryFacade.eosValues.voiceAppId, "22222222-1111-4111-8111-222222222222")
            compare(LibraryFacade.eosValues.fusionAppId, "33333333-1111-4111-8111-333333333333")
            compare(LibraryFacade.eosValues.nickname, "Nick")
            compare(LibraryFacade.eosValues.verboseLog, true)
            verify(!panel.expanded)

            panel.expanded = true
            LibraryFacade.acceptEos = false
            save.clicked()
            verify(panel.expanded)
            LibraryFacade.acceptEos = true
        }
    }
}
