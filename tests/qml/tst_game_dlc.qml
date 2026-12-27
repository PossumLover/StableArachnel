import QtQuick
import QtTest
import Arachnel.Core 1.0
import Qcm.Material as MD

MD.Pane {
    width: 620
    height: 660
    GameDlcPanel {
        id: panel
        width: 580
        gameId: "game"
        gameTitle: "City"
        busy: false
        blocked: false
        revision: 0
    }
    TestCase {
        name: "InstalledDlc"
        when: windowShown
        function init() {
            panel.expanded = false
            panel.gameId = "game"
            panel.busy = false
            InstallFacade.submitted = []
            InstallFacade.dlcRows = [
                {id: "steam-1", title: "City - Old", installed: true, available: true},
                {id: "steam-2", title: "City - Park", installed: false, available: true},
                {id: "steam-3", title: "City - Port", installed: false, available: false}
            ]
            CatalogFacade.delayDlc = false
        }
        function test_chooseAndSearch() {
            mouseClick(findChild(panel, "manageDlc"))
            tryVerify(() => !!findChild(panel, "dlc-2"))
            compare(panel.installedCount, 1)
            verify(!findChild(panel, "dlc-1").enabled)
            verify(!findChild(panel, "dlc-3").enabled)
            mouseClick(findChild(panel, "dlc-2"))
            compare(panel.selected.length, 1)
            const search = findChild(panel, "dlcSearch")
            search.text = "OLD"
            compare(panel.matches.length, 1)
            search.text = "2"
            compare(panel.matches[0].id, "steam-2")
            const add = findChild(panel, "installDlc")
            panel.busy = true
            verify(!add.enabled)
            panel.busy = false
            mouseClick(add)
            compare(InstallFacade.submitted, ["game", "steam-2"])
            compare(panel.selected.length, 0)
        }
        function test_activeAndDelayed() {
            CatalogFacade.delayDlc = true
            panel.busy = true
            InstallFacade.dlcRows = [{id: "steam-4", title: "", requested: true, available: true}]
            panel.expanded = true
            verify(panel.loading)
            CatalogFacade.catalogAddonsReady("other")
            verify(panel.loading)
            CatalogFacade.catalogAddonsReady("game")
            verify(!panel.loading)
            compare(panel.requestedCount, 1)
            tryVerify(() => !!findChild(panel, "dlc-4"))
            verify(!findChild(panel, "dlc-4").enabled)
            panel.gameId = "another"
            verify(!panel.expanded)
            compare(panel.rows.length, 0)
        }
    }
}
