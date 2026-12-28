#pragma once

#include "library_health.h"

#include <QObject>
#include <QUrl>
#include <QVariant>
#include <atomic>
#include <functional>
#include <memory>

class CoreFlowTests;

namespace arachnel::core {

struct GameLaunchTarget;
struct CatalogEntry;
struct JobEntry;
class CoverImageCache;
class LibraryModel;
class LibraryStore;
class CatalogFacade;
class SettingsStore;
class SourcePluginModel;
class JobStore;
class LibraryController;
class LaunchController;
class PluginHost;
class ProtonManager;
class GameMetadataService;
class GameUpdateService;
class AchievementService;
class RuntimeDependencyService;

class LibraryFacade : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool gameRunning READ gameRunning NOTIFY runningGameChanged)
    Q_PROPERTY(QString runningGameId READ runningGameId NOTIFY runningGameChanged)
    Q_PROPERTY(QString runningGameTitle READ runningGameTitle NOTIFY runningGameChanged)
    Q_PROPERTY(QString runningGameCoverUrl READ runningGameCoverUrl NOTIFY runningGameChanged)
    Q_PROPERTY(bool runtimeSetupInProgress READ runtimeSetupInProgress NOTIFY runtimeSetupChanged)
    Q_PROPERTY(QString runtimeSetupGameId READ runtimeSetupGameId NOTIFY runtimeSetupChanged)
    Q_PROPERTY(QString runtimeSetupTitle READ runtimeSetupTitle NOTIFY runtimeSetupChanged)
    Q_PROPERTY(QString runtimeSetupCoverUrl READ runtimeSetupCoverUrl NOTIFY runtimeSetupChanged)
    Q_PROPERTY(QString runtimeSetupStatus READ runtimeSetupStatus NOTIFY runtimeSetupChanged)

public:
    struct Services {
        LibraryModel& library;
        LibraryStore& libraryStore;
        SettingsStore& settings;
        SourcePluginModel& sources;
        JobStore& jobStore;
        LibraryController* libraryController;
        LaunchController* launchController;
        PluginHost* pluginHost;
        ProtonManager* protonManager;
        CoverImageCache* coverCache;
        GameMetadataService* metadataService;
        GameUpdateService* gameUpdates;
        const bool& quitRequested;
        CatalogFacade& catalogFacade;
    };
    struct Hooks {
        std::function<bool(const QString&)> sourceUpdating;
    };
    LibraryFacade(Services services, Hooks hooks, QObject* parent);

    bool gameRunning() const;
    bool launchPendingForMods() const;
    QString runningGameId() const;
    QString runningGameTitle() const;
    QString runningGameCoverUrl() const;
    bool runtimeSetupInProgress() const { return m_runtimeSetupInProgress; }
    QString runtimeSetupGameId() const { return m_runtimeSetupGameId; }
    QString runtimeSetupTitle() const { return m_runtimeSetupTitle; }
    QString runtimeSetupCoverUrl() const { return m_runtimeSetupCoverUrl; }
    QString runtimeSetupStatus() const { return m_runtimeSetupStatus; }
    /** Answer an `arachnel-cli:launch-request/` payload (`--launch`); empty for any other. */
    QString answerCliLaunch(const QString& payload);

    Q_INVOKABLE void launchGame(const QString& gameId, const QString& optionId = {});
    Q_INVOKABLE void launchGameWithOption(const QString& gameId, const QString& optionId, bool rememberChoice = false);
    Q_INVOKABLE QVariantList gameLaunchOptions(const QString& gameId) const;
    Q_INVOKABLE void setGameSelectedLaunchOption(const QString& gameId, const QString& optionId);
    Q_INVOKABLE void stopRunningGame();
    Q_INVOKABLE void setGamePlayStatus(const QString& gameId, const QString& status);
    Q_INVOKABLE void refreshGameAchievements(const QString& gameId, bool force = false);
    Q_INVOKABLE QVariantMap gameAchievements(const QString& gameId) const;
    Q_INVOKABLE QString gameLaunchLog() const;
    Q_INVOKABLE QString gameLaunchLog(const QString& gameId) const;
    Q_INVOKABLE QString gameLaunchLogHeadline(const QString& gameId) const;
    Q_INVOKABLE bool hasGameLaunchLog(const QString& gameId) const;
    Q_INVOKABLE void copyGameLaunchLog();
    Q_INVOKABLE void copyGameLaunchLog(const QString& gameId);
    Q_INVOKABLE void copyGameLaunchLogForIssue(const QString& gameId);
    Q_INVOKABLE void saveGameLaunchLog();
    Q_INVOKABLE void saveGameLaunchLog(const QString& gameId);
    Q_INVOKABLE void setGameAutoUpdate(const QString& entryId, bool enabled);
    Q_INVOKABLE void setGameForceVrFloor(const QString& entryId, bool enabled);
    Q_INVOKABLE void setGameLaunchArgs(const QString& entryId, const QString& args);
    Q_INVOKABLE void setGameExecutableOverride(const QString& entryId, const QString& path);
    Q_INVOKABLE void setGameProtonId(const QString& entryId, const QString& protonId);
    Q_INVOKABLE void setGameArtituxMode(const QString& entryId, const QString& mode);
    Q_INVOKABLE void setGameCompatibilityMode(const QString& entryId, const QString& mode, const QUrl& dll = {});
    Q_INVOKABLE void setGameOnlineFixEnabled(const QString& entryId, bool enabled);
    Q_INVOKABLE void importGameOnlineFixPackage(const QString& entryId, const QUrl& folder);
    Q_INVOKABLE void restoreGameOnlineFixPackage(const QString& entryId);
    /** Force Valve's shift+tab overlay on for an Online Fix game (SOFL-style). */
    Q_INVOKABLE void setGameSteamOverlayForced(const QString& entryId, bool forced);
    /** Store optional [EOS] settings for the bundled UC-ONLINE2 EOS_custom plugin. */
    Q_INVOKABLE bool setGameUcSettings(const QString& entryId, const QVariantMap& config);
    Q_INVOKABLE void switchGameToSteamFix(const QString& entryId);
    /** Unsteam: second Steam compatibility layer; installs its payload on first use. */
    Q_INVOKABLE void setGameUnsteamEnabled(const QString& entryId, bool enabled);
    Q_INVOKABLE void setGameAddonEnabled(const QString& entryId, const QString& addonId, bool enabled);
    Q_INVOKABLE void openGameFolder(const QString& gameId);
    Q_INVOKABLE void createGameDesktopShortcut(const QString& gameId);
    Q_INVOKABLE void createGameStartMenuShortcut(const QString& gameId);
    Q_INVOKABLE void addGameToSteam(const QString& gameId);
    Q_INVOKABLE QString browseGameExecutable(const QString& currentPath = {},
                                             const QString& preferredDir = {});
    Q_INVOKABLE QVariantMap gameRuntimeContainerInfo(const QString& gameId) const;
    Q_INVOKABLE void openGameRuntimeContainer(const QString& gameId);
    Q_INVOKABLE void removeGame(const QString& gameId, bool deleteFiles = true);
    Q_INVOKABLE void scanInstalledGames();
    Q_INVOKABLE bool isEntryPlayable(const QString& entryId) const;
    Q_INVOKABLE QVariantList libraryHealth(const QString& entryId) const;
    Q_INVOKABLE void toggleBookmark(const QString& entryId);
    Q_INVOKABLE void cancelRuntimeSetup();

    bool prepareAutomaticCompatibility(const QString& entryId, QString& summary);
    void syncLibraryFromStore();
    void queueLibraryHealthRefresh(const QString& gameId);
    /** Run the health checks held back while their game had a job in progress. */
    void resumeDeferredLibraryHealth();
    void touchLastPlayed(const QString&);
    void ensureRuntimeDependenciesForGame(const LibraryGame&, std::function<void(bool)>);

signals:
    void installedGamesScanStarted();
    void installedGamesScanFinished(int added, int skipped, int inaccessible, const QString& message);
    void libraryHealthChanged(const QString& gameId);
    void runningGameChanged();
    void launchSessionEnded(const QString& gameId, qint64 elapsedMs, bool suppressQuickExitLog);
    void gameAchievementsChanged(const QString& gameId);
    void launchOptionSelectionRequested(const QString& gameId, const QVariantList& options);
    void runtimeSetupChanged();
    void noticeRequested(const QString& message);

private:
    friend class ::CoreFlowTests;
    void wireLaunchSignals();
    void wireAchievements();
    void refreshGameAchievementsForSession(const QString& gameId, bool force, bool notifyUnlocks);
    bool applyCompatibility(const QString& entryId, const QString& selection, const QUrl& dll,
                            const QVariantMap& details);
    void changeGameOnlineFixPackage(const QString& entryId, const QString& folder, bool restore);
    void syncLibraryHealth();
    void enrichLibraryGameCover(LibraryGame&) const;
    void startLibraryHealthCheck();
    GameLaunchTarget resolveShortcutTarget(const LibraryGame& game) const;
    void setRuntimeSetupActive(const LibraryGame&, const QString&);
    void clearRuntimeSetup();

    Services m_services;
    Hooks m_hooks;
    bool m_scanningInstalledGames = false;
    QHash<QString, LibraryHealthResult> m_libraryHealth;
    QHash<QString, LibraryHealthCheckMode> m_pendingLibraryHealth;
    /** Checks for games with a job in progress: their files are mid-write until it ends. */
    QHash<QString, LibraryHealthCheckMode> m_deferredLibraryHealth;
    bool m_libraryHealthScheduled = false;
    bool m_libraryHealthRunning = false;
    QHash<QString, QString> m_achievementFallbackIds;
    AchievementService* m_achievements = nullptr;
    RuntimeDependencyService* m_runtimeDependencyService = nullptr;
    bool m_runtimeSetupInProgress = false;
    std::shared_ptr<std::atomic_bool> m_runtimeCancel;
    QString m_runtimeSetupGameId;
    QString m_runtimeSetupTitle;
    QString m_runtimeSetupCoverUrl;
    QString m_runtimeSetupStatus;
};

} // namespace arachnel::core
