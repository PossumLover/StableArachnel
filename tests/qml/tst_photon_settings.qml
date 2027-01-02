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
                   nickname: "Nick", mode: "cloud", effectiveMode: "cloud", verboseLog: true })
        pluginPresent: true
        photonDetected: true
        components: ["Realtime", "Voice", "Fusion"]
        canSave: true
    }

    TestCase {
        name: "PhotonSettings"
        when: windowShown

        function init() {
            panel.expanded = false
            panel.components = ["Realtime", "Voice", "Fusion"]
            panel.config = ({ realtimeAppId: "11111111-1111-4111-8111-111111111111",
                              voiceAppId: "22222222-1111-4111-8111-222222222222", fusionAppId: "",
                              nickname: "Nick", mode: "cloud", effectiveMode: "cloud", verboseLog: true })
            panel.configComplete = false
            panel.pluginPresent = true
            LibraryFacade.acceptEos = true
        }

        function test_detection() {
            const status = findChild(panel, "photonStatus")
            verify(status.visible)
            verify(status.text.includes("Incomplete"))
            panel.configComplete = true
            verify(status.text.includes("Custom Photon application settings saved"))
            panel.config = ({ mode: "keep-game-app", effectiveMode: "keep-game-app" })
            verify(status.text.includes("Keep game app"))
            panel.configComplete = false
            panel.config = ({ mode: "automatic", effectiveMode: "cloud" })
            verify(status.text.includes("No Photon application configured"))
            panel.pluginPresent = false
            verify(status.text.includes("detected"))
            panel.pluginPresent = true
            panel.config = ({ realtimeAppId: "11111111-1111-4111-8111-111111111111", voiceAppId: "22222222-1111-4111-8111-222222222222", fusionAppId: "",
                              nickname: "Nick", mode: "cloud", effectiveMode: "cloud", verboseLog: true })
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

        function test_localModeAndCloudFallback() {
            panel.components = ["PUN", "Voice"]
            panel.config = ({ mode: "automatic", effectiveMode: "local",
                              realtimeAppId: "11111111-1111-4111-8111-111111111111",
                              voiceAppId: "22222222-1111-4111-8111-222222222222" })
            panel.configComplete = true
            panel.expanded = true
            const selector = findChild(panel, "photonModeSelector")
            const realtime = findChild(panel, "photonRealtimeAppId")
            const voice = findChild(panel, "photonVoiceAppId")
            const fusion = findChild(panel, "photonFusionAppId")
            verify(!realtime.visible && !voice.visible && !fusion.visible)
            verify(findChild(panel, "photonLocalWarning").visible)
            const cloud = selector.model.findIndex(item => item.value === "cloud")
            verify(cloud >= 0)
            selector.activated(cloud)
            verify(realtime.visible && voice.visible && !fusion.visible)
            verify(findChild(panel, "photonModeWarning").visible)
            compare(realtime.text, "11111111-1111-4111-8111-111111111111")
            const local = selector.model.findIndex(item => item.value === "local")
            selector.activated(local)
            verify(!realtime.visible && !voice.visible)
            findChild(panel, "savePhotonSettings").clicked()
            compare(LibraryFacade.eosValues.mode, "local")
            compare(LibraryFacade.eosValues.realtimeAppId, "11111111-1111-4111-8111-111111111111")
        }

        function test_backendAvailability() {
            panel.components = ["Fusion", "Realtime"]
            panel.config = ({ mode: "automatic", effectiveMode: "cloud" })
            panel.expanded = true
            const selector = findChild(panel, "photonModeSelector")
            verify(!selector.model.some(item => item.value === "local"))
            panel.components = ["Bolt", "Realtime"]
            panel.config = ({ mode: "automatic", effectiveMode: "local" })
            verify(!selector.model.some(item => item.value === "cloud"))
            verify(selector.model.some(item => item.value === "local"))
            verify(selector.model.some(item => item.value === "keep-game-app"))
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
            compare(LibraryFacade.eosValues.mode, "cloud")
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
