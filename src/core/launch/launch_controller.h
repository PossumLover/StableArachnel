#pragma once

#include "library_model.h"
#include "wine_error_probe.h"
#ifdef Q_OS_WIN
#include "steam_registration.h"
#endif

#include <QDateTime>
#include <QElapsedTimer>
#include <QProcess>
#include <QPointer>
#include <QObject>
#include <QStringList>
#include <QTimer>
#include <functional>
#include <optional>

class CoreFlowTests;

namespace arachnel::core {

struct GameDetection;
struct ResolvedLaunch;
struct LaunchInfo;
struct ReFixInstall;
struct FixLayoutScan;
struct OnlineFixOverlayState;
enum class SteamApiMode;

class PluginHost;
class ProtonManager;
class SettingsStore;
class SteamlessService;

class LaunchController : public QObject
{
    Q_OBJECT

public:
    struct Hooks {
        std::function<void(const QString&)> notice;
        std::function<bool(const QString&, QString&)> prepareCompatibility;
        std::function<void(const LibraryGame&, std::function<void(bool)>)> ensureRuntime;
        std::function<void(const QString&)> touchLastPlayed;
        std::function<void(const QString&, const UcPhotonConfig&)> savePhotonPreference;
        std::function<void(const QString&, qint64, qint64, bool)> playtimeProgress;
        std::function<void(const QString& gameId, bool enabled)> setOnlineFixEnabled;
        std::function<void(const QString& gameId, const QString& optionId)> setSelectedLaunchOption;
        /** Resolve the installed Artitux wrapper now; empty when it is not available. */
        std::function<QString()> artituxWrapper;
    };

    LaunchController(LibraryModel* library, SettingsStore* settings, PluginHost* plugins,
                     ProtonManager* protons, SteamlessService* steamless, Hooks hooks,
                     QObject* parent = nullptr);
    bool gameRunning() const { return !m_gameId.isEmpty(); }
    /** A launch is getting its runtime ready; Play ignores clicks until it starts. */
    bool launchPending() const { return m_launchPending; }
    QString runningGameId() const { return m_gameId; }
    QString runningGameTitle() const { return m_gameTitle; }
    QString runningGameCoverUrl() const { return m_gameCoverUrl; }

    QString launchLogText() const;
    QString launchLogText(const QString& gameId) const;
    QString launchLogHeadline(const QString& gameId) const;
    QString launchLogFilePath() const;
    QString launchLogFilePath(const QString& gameId) const;
    bool hasLaunchLog(const QString& gameId) const;

    QVector<GameLaunchOption> availableLaunchOptions(const QString& gameId) const;
    void launchGame(const QString& gameId, const QString& optionId = {});
    void setGameSelectedLaunchOption(const QString& gameId, const QString& optionId);
    void stopRunningGame();

signals:
    void runningGameChanged();
    /** Emitted when a tracked session ends. elapsedMs is monotonic time since markRunning.
     *  suppressQuickExitLog: OF auto-retry or the user closed the game - don't pop the log. */
    void launchSessionEnded(const QString& gameId, qint64 elapsedMs, bool suppressQuickExitLog);
    void launchOptionSelectionRequested(const QString& gameId,
                                        const QVector<arachnel::core::GameLaunchOption>& options);

private:
    friend class ::CoreFlowTests;

    bool rejectLaunchWhileRunning(const QString& gameId) const;
    void prepareInstallForLaunch(LibraryGame& gameCopy);
    void launchAfterRuntime(const LibraryGame& gameCopy);
    void launchWithRuntime(const LibraryGame& gameCopy);
    bool prepareSteamApiLaunch(const LibraryGame& game, LaunchInfo& info,
                              const OnlineFixOverlayState& overlay, SteamApiMode mode);
    void logUcComponents(const QString& installPath, const GameDetection& detected);
    void runSteamless(const LibraryGame& game);
    /** The plugin's launch with the user's option and installscript applied; nothing for a Steam Store launch. */
    std::optional<LaunchInfo> buildLaunchInfo(const LibraryGame& game);
    std::optional<LaunchInfo> buildLaunchInfo(const LibraryGame& game, const ReFixInstall& refix);
    /** Puts the fix where the executable finds it and applies it to info. */
    WineErrorWatchHints prepareOnlineFix(const LibraryGame& game, LaunchInfo& info,
                                         FixLayoutScan& fixLayout,
                                         const OnlineFixOverlayState& overlayBefore);
    void startSteamIfFixNeedsIt(const LibraryGame& game, const LaunchInfo& info,
                                const FixLayoutScan& fixLayout);
    void prepareVrRuntime(ResolvedLaunch& resolved);
    bool applyVrLaunchMode(const LibraryGame& game, LaunchInfo& info);
    void logLaunchSummary(const LibraryGame& game, const ResolvedLaunch& resolved,
                          const FixLayoutScan* fixLayout);
    void startResolvedLaunch(const LibraryGame& gameCopy, ResolvedLaunch& resolved,
                             bool watchOnlineFix, const WineErrorWatchHints& watchHints);
    bool m_launchPending = false;
    void markRunning(const LibraryGame& game, qint64 processId, bool watchingOnlineFix,
                     const WineErrorWatchHints& watchHints);
    void clearRunning(bool allowOnlineFixFallback, bool suppressQuickExitLog = false,
                      int exitCode = -1, bool discardPlaytime = false);
    QString combinedLaunchLog() const;
    QString gameLogWithCapture(const QString& gameId) const;
    void appendGameDiagnostics(QStringList& extras, const LibraryGame& game) const;
    void appendPlayerLogDiagnostics(QStringList& extras, const LibraryGame* game,
                                    const QString& gameId) const;
    qint64 recordSessionEnd(const QString& endedId, bool cleanQuit);
    void resetRunningState();
    void handleEarlySessionExit(const QString& endedId, bool retryWithoutOnlineFix);
    void checkpointPlaytime(qint64 elapsedMs, bool ended, bool discard);
    void pollRunningGame();
    bool pollOnlineFixSelfProtection();
    bool pollOnlineFixLaunchFailure();
    void queueRunningGameExit(int exitCode);
    /** Online Fix refused the game ("Self-protection failed"): switch to SteamFix. */
    void handleOnlineFixSelfProtection(const QString& gameId);
    void handleOnlineFixLaunchFailure(const QString& gameId, const QString& reason);
    void terminateTrackedLaunch();
    void logLine(const QString& line);
    LibraryModel* m_library;
    SettingsStore* m_settings;
    PluginHost* m_plugins;
    ProtonManager* m_protons = nullptr;
    SteamlessService* m_steamless = nullptr;
    Hooks m_hooks;
    QString m_gameId;
    QString m_gameTitle;
    QString m_gameCoverUrl;
    qint64 m_processId = 0;
#ifdef Q_OS_WIN
    SteamExitCleanup m_steamCleanup;
    QTimer m_steamExitTimer;
    void observeSteamGame();
    void finishSteamCleanup();
#endif
    QTimer* m_timer = nullptr;
    QString m_logGameId;
    QStringList m_launchLogLines;
    QDateTime m_launchStartedAt;
    QDateTime m_ucLogStartedAt;
    QString m_ucCompatDataPath;
    QElapsedTimer m_sessionClock;
    qint64 m_creditedPlaytimeMs = 0;
    QString m_lastSessionGameId;
    qint64 m_lastSessionElapsedMs = -1;
    bool m_watchingOnlineFix = false;
    void startSteamShim(const QString& compatDataPath, const ResolvedLaunch& resolved);
    void stopSteamShim();

    bool m_onlineFixFallbackUsed = false;
    /** Self-protection scan is done for this launch (acted, or nothing to scan). */
    bool m_selfProtectionHandled = false;
    /** How far into the launch log the self-protection scan has read. */
    qint64 m_selfProtectionScanOffset = 0;
    void startRecenterHelper(bool launchVr, bool forceFloor, const ResolvedLaunch& resolved);
#if defined(Q_OS_LINUX)
    QPointer<QProcess> m_recenterHelper;
#endif
    /** steam.exe stub kept alive beside an Unsteam game; see startSteamShim(). */
    QProcess* m_steamShim = nullptr;
    bool m_relaunchWithoutOnlineFix = false;
    bool m_sawGameExecutable = false;
    bool m_userStopped = false;
    QDateTime m_onlineFixWatchUntil;
    WineErrorWatchHints m_watchHints;
};

} // namespace arachnel::core
