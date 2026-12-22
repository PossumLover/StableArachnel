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
        config: ({ realtimeAppId: "rt-guid", voiceAppId: "voice-guid", fusionAppId: "",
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
            panel.config = ({ realtimeAppId: "rt-guid", voiceAppId: "voice-guid", fusionAppId: "",
                              nickname: "Nick", keepGameApp: false, verboseLog: true })
        }

        function test_save() {
            panel.expanded = true
            const realtime = findChild(panel, "photonRealtimeAppId")
            const voice = findChild(panel, "photonVoiceAppId")
            const fusion = findChild(panel, "photonFusionAppId")
            const nickname = findChild(panel, "photonNickname")
            const save = findChild(panel, "savePhotonSettings")
            compare(realtime.text, "rt-guid")
            compare(voice.text, "voice-guid")
            compare(fusion.text, "")
            compare(nickname.text, "Nick")
            fusion.text = "fusion-guid"
            save.clicked()
            verify(LibraryFacade.eosValues.photon)
            compare(LibraryFacade.eosValues.realtimeAppId, "rt-guid")
            compare(LibraryFacade.eosValues.voiceAppId, "voice-guid")
            compare(LibraryFacade.eosValues.fusionAppId, "fusion-guid")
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
