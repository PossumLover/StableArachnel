import QtQuick
import QtTest
import Arachnel.Core 1.0
import Qcm.Material as MD

MD.Pane {
    width: 640
    height: 1000
    font.family: "Nunito"
    FontLoader { source: "Nunito-Regular.ttf" }
    GameAchievementsPanel { id: panel; width: 600; gameId: "game" }
    PlaytimeLabel { id: playtime; visible: false }
    TestCase {
        name: "GameActivity"
        when: windowShown
        function test_missing_save_keeps_progress_unknown() {
            const rows = Array.from({length: 6}, (_, i) =>
                ({name: "A" + i, title: "A", description: "", icon: "", unlocked: false}))
            LibraryFacade.achievementInfo = {rows: rows, total: 6, unlocked: 0, localFileFound: false,
                                    checkedPaths: ["game/achievements.json"]}
            LibraryFacade.gameAchievementsChanged("game")
            tryCompare(findChild(panel, "achievementProgress"), "text", "6 achievements")
            verify(findChild(panel, "achievementSearch").visible)
            verify(!findChild(panel, "achievementFilter").visible)
            const secret = {name: "secret", title: "Hidden achievement", description: "", icon: "", hidden: true}
            LibraryFacade.achievementInfo = {rows: [secret], total: 1, localFileFound: false}
            LibraryFacade.gameAchievementsChanged("game")
            tryCompare(findChild(panel, "achievementProgress"), "text", "1 achievement")
            verify(findChild(panel, "hiddenAchievements").visible)
            verify(findChild(panel, "achievement-secret") === null)
            panel.showLocations = true
            LibraryFacade.achievementInfo = {rows: rows.slice(0, 5), total: 5, unlocked: 0, localFileFound: true}
            LibraryFacade.gameAchievementsChanged("game")
            tryCompare(findChild(panel, "achievementProgress"), "text", "0/5 unlocked")
            verify(!findChild(panel, "hiddenAchievements").visible)
            verify(!findChild(panel, "achievementSearch").visible)
            verify(!findChild(panel, "achievementFilter").visible)
        }
        function test_failed_refresh() {
            const status = findChild(panel, "achievementStatus")
            const cached = "Couldn't refresh achievement details. Showing the saved list."
            const empty = "Could not load achievement details."
            LibraryFacade.achievementInfo = {rows: [{name: "A", title: "A", description: "", icon: ""}], error: cached}
            LibraryFacade.gameAchievementsChanged("game")
            tryCompare(status, "text", cached)
            verify(status.visible && findChild(panel, "achievement-A").visible)
            LibraryFacade.achievementInfo = {rows: [], error: empty}
            LibraryFacade.gameAchievementsChanged("game")
            tryCompare(status, "text", empty)
            verify(status.visible && findChild(panel, "refreshAchievements").enabled)
        }
        function test_playtime_and_achievements() {
            playtime.durationMs = 7260000
            compare(playtime.durationText, "2 h 1 min")
            playtime.durationMs = 1
            compare(playtime.durationText, "Less than a minute")
            const rows = []
            for (let i = 0; i < 8; i++)
                rows.push({name: "A" + i, title: "Achievement " + i, description: "Example", icon: "", unlocked: i < 2})
            rows.unshift({name: "secret", title: "Hidden achievement", description: "", icon: "", unlocked: false, hidden: true})
            LibraryFacade.achievementInfo = {rows: rows, total: 9, unlocked: 2, localFileFound: true}
            LibraryFacade.gameAchievementsChanged("game")
            wait(20)
            const bar = findChild(panel, "achievementProgressBar")
            verify(bar.visible && !bar.indeterminate)
            compare(bar.value, 2 / 9)
            compare(findChild(panel, "achievementProgress").text, "2/9 unlocked")
            const hidden = findChild(panel, "hiddenAchievements")
            verify(hidden && hidden.visible)
            compare(hidden.text, "1 hidden achievement")
            compare(findChild(panel, "expandAchievements").text, "Show all (8)")
            verify(findChild(panel, "achievement-A4") !== null)
            verify(findChild(panel, "achievement-A5") === null)
            mouseClick(findChild(panel, "expandAchievements"))
            wait(20)
            verify(findChild(panel, "achievement-A7") !== null)
            verify(findChild(panel, "achievement-secret") === null)
            panel.search = "Hidden"
            compare(panel.filteredRows.length, 0)
            verify(hidden.visible)
            panel.search = ""
            const filter = findChild(panel, "achievementFilter")
            mouseClick(filter)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Return)
            wait(20)
            compare(panel.filteredRows.length, 2)
            verify(!hidden.visible)
            verify(findChild(panel, "achievement-A2") === null)
            mouseClick(findChild(panel, "achievementSearch"))
            keyClick(Qt.Key_1)
            compare(panel.filteredRows.length, 1)
            verify(findChild(panel, "achievement-A0") === null)
            verify(findChild(panel, "achievement-A1") !== null)
            const before = LibraryFacade.achievementRefreshCount
            mouseClick(findChild(panel, "refreshAchievements"))
            compare(LibraryFacade.achievementRefreshCount, before + 1)
        }
    }
}
