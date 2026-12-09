pragma Singleton
import QtQml

QtObject {
    property string savedGameStatus: ""
    property string savedGameId: ""
    function setGamePlayStatus(id, status) { savedGameId = id; savedGameStatus = status }
    property bool gameRunning: false
    property string runningGameId: ""
    property int achievementRefreshCount: 0
    property var achievementInfo: ({})
    signal gameAchievementsChanged(string gameId)
    function gameAchievements(gameId) { return achievementInfo }
    function refreshGameAchievements(gameId, force) { achievementRefreshCount++ }
}
