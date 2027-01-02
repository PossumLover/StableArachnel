#include "refix_install.h"
#include "launch_controller.h"
#include "steam_registration.h"
#include "steam_startup.h"
#include "mods/mod_manager.h"
#include "steam_api_mode.h"
#include "game_detection.h"
#include "uc_plugins.h"
#include "uc_log_diagnostics.h"

#include "crash_log.h"
#include "file_utils.h"
#include "launch_plan.h"
#include "launch_resolver.h"
#include "install_heuristics.h"
#include "online_fix_overlay.h"
#include "unsteam_overlay.h"

#include <QRegularExpression>
#include "plugin_host.h"
#include "plugin_interface.h"
#include "process_launcher.h"
#include "process_tracker.h"
#include "proton_manager.h"
#include "settings_store.h"
#include "steam_api_provision.h"
#include "steamless_service.h"
#include "vr_service.h"
#include "wine_error_probe.h"
#include "runtime/installscript_vdf.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QStandardPaths>
#include <QStringView>
#include <QSysInfo>
#include <QTimer>
#include <QVariantMap>

#include <algorithm>
#include <optional>

namespace arachnel::core {

namespace {
constexpr int kPollIntervalMs = 1500;
constexpr int kOnlineFixPollIntervalMs = 400;
constexpr int kOnlineFixWatchMs = 20000;
constexpr int kOnlineFixEarlyExitMs = 12000;
// Online Fix shows "Self-protection failed" before the game's engine starts, but a
// cold Proton + runtime start can take a while to get there.
constexpr int kSelfProtectionScanMs = 60000;

QString formatProcessExitCode(int exitCode)
{
    // -1 means no code was read. A Windows crash status such as 0xC0000005 arrives as a
    // negative int and still prints in hex below.
    if (exitCode == -1)
        return QCoreApplication::translate("Core", "n/a");
    const auto u = static_cast<quint32>(exitCode);
    if (u > 255)
        return QLatin1String("0x") + QString::number(u, 16).toUpper();
    return QString::number(exitCode);
}

bool exitCodeLooksLikeCrash(int exitCode)
{
    if (exitCode < 0)
        return false;
    const auto u = static_cast<quint32>(exitCode);
    if (u == 0xC000013A) // STATUS_CONTROL_C_EXIT - console close / Ctrl+C
        return false;
    if ((u & 0xF0000000u) == 0xC0000000u)
        return true;
    if (u == 0x40000015u) // STATUS_FATAL_APP_EXIT
        return true;
    const int sig = exitCode - 128;
    if (sig >= 1 && sig <= 31) {
        switch (sig) {
        case 1: // SIGHUP
        case 2: // SIGINT
        case 9: // SIGKILL
        case 15: // SIGTERM
            return false;
        default:
            return true;
        }
    }
    return false;
}

bool exitCodeLooksLikeCleanQuit(int exitCode)
{
    if (exitCode == 0)
        return true;
    if (static_cast<quint32>(exitCode) == 0xC000013Au)
        return true;
    const int sig = exitCode - 128;
    return sig == 1 || sig == 2 || sig == 15;
}

bool textLooksLikeGameCrash(const QString& text)
{
    const QString lower = text.toLower();
    static const QStringView keys[] = {
        u"assertion failed",
        u"fatal error",
        u"crash!!!",
        u"unhandled exception",
        u"access violation",
        u"segmentation fault",
        u"wine: unhandled",
    };
    for (const QStringView key : keys) {
        if (lower.contains(key))
            return true;
    }
    return false;
}

bool installRequiresOnlineFix(const QString& installPath)
{
    if (installPath.isEmpty())
        return false;
    const OnlineFixOverlayState overlay = detectOnlineFixOverlay(installPath);
    const QString ov = overlay.overlayDir.isEmpty() ? installPath : overlay.overlayDir;
    const QDir dir(ov);
    auto has = [&](const QString& name) {
        return dir.exists(name) || dir.exists(name + QStringLiteral(".arachnel-off"));
    };
    // FreeTP SteamFix and OF.me both need the overlay; disabling on early quit leaves
    // DRM/SteamAPI broken and matches the false "launched without OF" path in #62/#73.
    return has(QStringLiteral("SteamFix.ini")) || has(QStringLiteral("SteamFix64.dll"))
        || has(QStringLiteral("SteamFix32.dll")) || has(QStringLiteral("OnlineFix.ini"))
        || has(QStringLiteral("OnlineFix64.dll")) || has(QStringLiteral("OnlineFix.dll"))
        || has(QStringLiteral("OnlineFix32.dll"));
}

bool gameCrashed(int exitCode, const QString& log)
{
    return exitCodeLooksLikeCrash(exitCode) || textLooksLikeGameCrash(log);
}

bool sessionEndedCleanly(int exitCode, const QString& log, bool userStopped, bool sawExecutable)
{
    // SteamAPI_Init failure can exit 0 before the game opens.
    return !gameCrashed(exitCode, log)
        && (userStopped || (sawExecutable && exitCodeLooksLikeCleanQuit(exitCode)));
}

bool hasInstallPath(const LibraryGame* game)
{
    return game && !game->installPath.isEmpty();
}

bool installStillAvailable(const LibraryGame* current, const LibraryGame& prepared)
{
    return current && current->installPath == prepared.installPath
        && QFileInfo::exists(current->installPath);
}

void syncLaunchDlc(ISourcePlugin& plugin, const LibraryGame& game, const LaunchController::Hooks& hooks)
{
    QStringList enabled;
    enabled.reserve(game.components.size());
    for (const InstalledComponent& component : game.components) {
        if (component.installed && component.enabled)
            enabled.append(component.id);
    }
    if (!plugin.applySelectedDlc(game, enabled) && hooks.notice)
        hooks.notice(QCoreApplication::translate("Core", "Couldn't update DLC unlocks."));
}

constexpr int kPlayerLogMaxBytes = 16384;
constexpr int kPlayerLogMaxLines = 100;

QString readSteamAppId(const QString& installPath)
{
    if (installPath.isEmpty())
        return {};
    const QString path = QDir(installPath).filePath(QStringLiteral("steam_appid.txt"));
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return {};
    return QString::fromUtf8(file.readAll()).trimmed();
}

QString newestPlayerLog(const QString& root)
{
    if (root.isEmpty() || !QFileInfo::exists(root))
        return {};
    QString bestPath;
    QDateTime bestTime;
    QDirIterator it(root, {QStringLiteral("Player.log"), QStringLiteral("output_log.txt")},
                    QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        const QFileInfo info = it.fileInfo();
        if (!bestTime.isValid() || info.lastModified() > bestTime) {
            bestTime = info.lastModified();
            bestPath = info.absoluteFilePath();
        }
    }
    return bestPath;
}

QString smartLogTail(const QString& text)
{
    QStringList lines = text.split(QLatin1Char('\n'));
    while (!lines.isEmpty() && lines.last().trimmed().isEmpty())
        lines.removeLast();
    if (lines.isEmpty())
        return {};

    int crashIdx = -1;
    for (int i = lines.size() - 1; i >= 0; --i) {
        const QString& line = lines.at(i);
        if (line.contains(QLatin1String("Crash!!!"), Qt::CaseInsensitive)
            || line.contains(QLatin1String("Fatal error"), Qt::CaseInsensitive)
            || line.contains(QLatin1String("EXCEPTION_"), Qt::CaseInsensitive)
            || line.contains(QLatin1String("Unable to find type"), Qt::CaseInsensitive)) {
            crashIdx = i;
            break;
        }
    }
    if (crashIdx >= 0) {
        const int start = qMax(0, crashIdx - 45);
        return lines.mid(start).join(QLatin1Char('\n'));
    }
    if (lines.size() <= kPlayerLogMaxLines)
        return lines.join(QLatin1Char('\n'));
    return lines.mid(lines.size() - kPlayerLogMaxLines).join(QLatin1Char('\n'));
}

QString readFileTailUtf8(const QString& path, int maxBytes)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    const qint64 size = file.size();
    if (size > maxBytes)
        file.seek(size - maxBytes);
    return QString::fromUtf8(file.readAll());
}

// Unity stores the company and product in <game>_Data/app.info. Limit the
// lookup to this game's directory and never copy lobby codes or raw log text.
#ifdef Q_OS_WIN
QString unityPlayerLog(const QFileInfo& exe)
{
    const auto data = exe.dir().filePath(exe.completeBaseName() + QStringLiteral("_Data/app.info"));
    QFile metadata(data);
    if (!metadata.open(QIODevice::ReadOnly) || metadata.size() > 2048)
        return {};
    QDir folder(QDir::home().filePath(QStringLiteral("AppData/LocalLow")));
    for (int i = 0; i < 2; ++i) {
        const auto name = QString::fromUtf8(metadata.readLine(1024)).trimmed();
        if (name.isEmpty() || name == "." || name == ".." || name.contains('/')
            || name.contains('\\') || name.contains(':') || QFileInfo(folder, name).isSymLink()
            || !folder.cd(name))
            return {};
    }
    return folder.filePath(QStringLiteral("Player.log"));
}
#endif

QString eosFailureInLog(const QFileInfo& file, const QString& sample, const QDateTime& started)
{
    const auto rejected = QStringLiteral("EOS_Connect_ExternalTokenValidationFailed");
    const auto wrongApp = QStringLiteral("Steam Session Ticket rejected. Expected Steam App ID(s) [");
    // OnlineDebug.log spans launches. Its timestamps are local, with second precision.
    const bool persistent = file.fileName() == QStringLiteral("OnlineDebug.log");
    const auto firstSecond = started.addMSecs(-started.time().msec());
    for (const auto line : QStringView(sample).tokenize(u'\n')) {
        const bool mismatch = line.contains(wrongApp) && line.contains(QStringLiteral("], got ["));
        const bool verifyToken = line.contains(QStringLiteral("VerifyIdToken"), Qt::CaseInsensitive)
            && line.contains(QStringLiteral("No account info"), Qt::CaseInsensitive);
        const bool epicAuth = line.contains(QStringLiteral("EOS_Auth_ExternalAuthInvalid"));
        const bool presence = line.contains(QStringLiteral("Cannot create Lobby, user permissions do not allow it"), Qt::CaseInsensitive)
            || (line.contains(QStringLiteral("ValidateUserPlatformLoginStatus"))
                && line.contains(QStringLiteral("is invalid"), Qt::CaseInsensitive));
        if (!mismatch && !line.contains(rejected) && !verifyToken && !epicAuth && !presence)
            continue;
        if (persistent) {
            const auto stamp = QDateTime::fromString(line.left(21).toString(),
                                                     QStringLiteral("[yyyy.MM.dd-HH.mm.ss]"));
            if (!stamp.isValid() || stamp < firstSecond || stamp > QDateTime::currentDateTime())
                continue;
        }
        if (mismatch)
            return QStringLiteral("UC-ONLINE2 [%1] EOS rejected the Steam ticket for a different App ID.")
                .arg(file.fileName());
        if (verifyToken)
            return QStringLiteral("UC-ONLINE2 [%1] EOS VerifyIdToken failed: No account info.").arg(file.fileName());
        if (epicAuth)
            return QStringLiteral("UC-ONLINE2 [%1] EOS Epic account sign-in rejected (EOS_Auth_ExternalAuthInvalid).").arg(file.fileName());
        if (presence)
            return QStringLiteral("UC-ONLINE2 [%1] EOS lobby presence or linked-platform permission rejected.").arg(file.fileName());
        return QStringLiteral("UC-ONLINE2 [%1] EOS sign-in attempt rejected (%2).")
            .arg(file.fileName(), rejected);
    }
    return {};
}

QString steamFailureInLog(const QString& path, const QDateTime& started)
{
    const QFileInfo file(path);
    if (path.isEmpty() || !file.isFile() || file.isSymLink() || file.lastModified() < started)
        return {};
    const auto sample = readFileTailUtf8(path, 256 * 1024);
    const auto eos = eosFailureInLog(file, sample, started);
    if (!eos.isEmpty())
        return eos;
    if (file.fileName() == QStringLiteral("OnlineDebug.log"))
        return {};
    QString reason;
    if (sample.contains(QStringLiteral("Invalid APPID"), Qt::CaseInsensitive))
        reason = QStringLiteral("Invalid APPID");
    else if (sample.contains(QStringLiteral("Game restarting within Steam client, exiting")))
        reason = QStringLiteral("Game requested a Steam relaunch.");
    else if (sample.contains(QStringLiteral("Steam API failed to initialize!")))
        reason = QStringLiteral("Steamworks initialization failed.");
    else if (sample.contains(QStringLiteral("FizzySteamworks: Steam is unavailable")))
        reason = QStringLiteral("Steamworks unavailable. Hosting aborted.");
    else if (sample.contains(QStringLiteral("SteamAPI_InitEx() failed")))
        reason = QStringLiteral("SteamAPI_InitEx failed.");
    else if (sample.contains(QStringLiteral("Failed to initialize Steamworks system")))
        reason = QStringLiteral("Steamworks initialization failed.");
    if (reason.isEmpty())
        return {};
    if (sample.contains(QStringLiteral("k_ESteamAPIInitResult_FailedGeneric")))
        reason += QStringLiteral(" k_ESteamAPIInitResult_FailedGeneric");
    if (sample.contains(QStringLiteral("Online_InitializationFailed")))
        reason += QStringLiteral(" Online_InitializationFailed");
    return QStringLiteral("UC-ONLINE2 [%1] %2").arg(file.fileName(), reason);
}

QString ucSessionFailure(const LibraryGame* game, const QDateTime& started)
{
    if (!game || !started.isValid() || installedSteamApiMode(game->installPath) != SteamApiMode::UcOnline2)
        return {};
    const QFileInfo exe(managedSteamExecutable(game->installPath));
    if (!exe.isFile())
        return {};
    const auto native = steamFailureInLog(exe.dir().filePath(exe.completeBaseName() + ".log"), started);
#ifdef Q_OS_WIN
    if (native.isEmpty()) {
        const auto unity = steamFailureInLog(unityPlayerLog(exe), started);
        if (!unity.isEmpty())
            return unity;
        auto name = exe.completeBaseName();
        for (const auto& suffix : {QStringLiteral("-Win64-Shipping"), QStringLiteral("-Win32-Shipping")}) {
            if (name.endsWith(suffix, Qt::CaseInsensitive))
                name.chop(suffix.size());
        }
        QDir logs(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation));
        if (name.isEmpty() || name == "." || name == ".." || QFileInfo(logs, name).isSymLink()
            || !logs.cd(name) || QFileInfo(logs, "Saved").isSymLink() || !logs.cd("Saved"))
            return {};
        const auto online = steamFailureInLog(logs.filePath("OnlineDebug.log"), started);
        if (!online.isEmpty())
            return online;
        if (!QFileInfo(logs, "Logs").isSymLink() && logs.cd("Logs")) {
            const auto project = steamFailureInLog(logs.filePath(name + ".log"), started);
            if (!project.isEmpty() || name == exe.completeBaseName())
                return project;
            return steamFailureInLog(logs.filePath(exe.completeBaseName() + ".log"), started);
        }
    }
#endif
    return native;
}

UcLogDiagnostics ucSessionDiagnostics(const LibraryGame* game, const QDateTime& started,
                                      const QString& compatDataPath)
{
    UcLogDiagnostics result;
    if (!game || !started.isValid() || installedSteamApiMode(game->installPath) != SteamApiMode::UcOnline2)
        return result;
    const auto failure = ucSessionFailure(game, started);
    if (!failure.isEmpty()) {
        result.messages.append(failure);
        result.hasFailure = true;
    }
    for (const auto& path : ucPluginLogCandidates(compatDataPath)) {
        const auto plugin = readUcPluginDiagnostics(path, game->installPath, started, compatDataPath);
        for (const auto& message : plugin.messages) {
            if (!result.messages.contains(message))
                result.messages.append(message);
        }
        result.hasFailure = result.hasFailure || plugin.hasFailure;
    }
    return result;
}

#ifdef Q_OS_WIN
const auto steamActiveKey = QStringLiteral("HKEY_CURRENT_USER\\Software\\Valve\\Steam\\ActiveProcess");

quint32 registeredSteamPid()
{
    const QSettings active(steamActiveKey, QSettings::NativeFormat);
    const auto pid = active.value(QStringLiteral("pid")).toUInt();
    return pid && isSteamClientRunning(pid) ? pid : 0;
}
#endif

SteamStatus steamStatus()
{
    if (!isSteamClientRunning())
        return SteamStatus::Closed;
#ifdef Q_OS_WIN
    const QSettings active(steamActiveKey, QSettings::NativeFormat);
    const auto pid = active.value(QStringLiteral("pid")).toUInt();
    if (!pid)
        return SteamStatus::Starting;
    if (!isSteamClientRunning(pid))
        return SteamStatus::Mismatch;
#endif
    return SteamStatus::Ready;
}

QString steamProgress(SteamStatus status)
{
    if (status == SteamStatus::Closed)
        return QCoreApplication::translate("OfflineMode", "Starting Steam. Sign in if prompted.");
    if (status == SteamStatus::Mismatch)
        return QCoreApplication::translate("OfflineMode",
            "Steam registration is out of date. If no games are running, exit Steam now. Sprout will reopen it.");
    return QCoreApplication::translate("OfflineMode", "Waiting for Steam to finish starting.");
}

QString ucSteamClientError(SteamStatus status)
{
    if (status == SteamStatus::Closed)
        return QCoreApplication::translate("OfflineMode",
            "Start Steam and sign into the account that owns this game before launching with UC-ONLINE2.");
    if (status == SteamStatus::Starting)
        return QCoreApplication::translate("OfflineMode",
            "Steam is still starting. Finish updating or signing in, then press Play again.");
    if (status == SteamStatus::Mismatch)
        return QCoreApplication::translate("OfflineMode",
            "UC-ONLINE2 could not locate the active Steam client. Close your games, fully exit Steam, then reopen Steam and try again.");
    return {};
}

QString onlineFixStatusLabel(const OnlineFixOverlayState& state)
{
    if (!state.present)
        return QCoreApplication::translate("Core", "not installed");
    return state.enabled ? QCoreApplication::translate("Core", "enabled")
                         : QCoreApplication::translate("Core", "disabled");
}

#if defined(Q_OS_LINUX)
QString protonVersionName(ProtonManager& protons, SettingsStore* settings, const LibraryGame* game)
{
    const QString id = game && settings ? settings->resolvedProtonId(game->protonId, protons) : QString();
    return protons.activeVersionName(id);
}

QString playerLogHeadline(const QString& path)
{
    const QString sample = readFileTailUtf8(path, kPlayerLogMaxBytes);
    if (sample.contains(QLatin1String("Crash!!!"), Qt::CaseInsensitive)
        || sample.contains(QLatin1String("Fatal error"), Qt::CaseInsensitive))
        return QCoreApplication::translate("Core", "Player.log has a crash");
    return QCoreApplication::translate("Core", "Player.log found");
}
#endif
} // namespace

LaunchController::LaunchController(LibraryModel* library, SettingsStore* settings,
                                   PluginHost* plugins, ProtonManager* protons,
                                   SteamlessService* steamless, Hooks hooks, QObject* parent)
    : QObject(parent), m_library(library), m_settings(settings), m_plugins(plugins),
      m_protons(protons), m_steamless(steamless), m_hooks(std::move(hooks)),
      m_timer(new QTimer(this))
{
#ifdef Q_OS_WIN
    m_steamExitTimer.setInterval(250);
    connect(&m_steamExitTimer, &QTimer::timeout, this, &LaunchController::finishSteamCleanup);
#endif
    m_timer->setInterval(kPollIntervalMs);
    connect(m_timer, &QTimer::timeout, this, &LaunchController::pollRunningGame);
}

void LaunchController::markRunning(const LibraryGame& game, qint64 processId,
                                   bool watchingOnlineFix, const WineErrorWatchHints& watchHints)
{
    if (m_hooks.touchLastPlayed)
        m_hooks.touchLastPlayed(game.id);
    if (m_processId > 0 && m_processId != processId)
        ProcessTracker::release(m_processId);
    m_gameId = game.id;
    m_gameTitle = game.title;
    m_gameCoverUrl = game.coverUrl;
    m_processId = processId;
    m_launchStartedAt = QDateTime::currentDateTime();
    m_sessionClock.start();
    m_creditedPlaytimeMs = 0;
    m_watchingOnlineFix = watchingOnlineFix;
    m_watchHints = watchHints;
    m_sawGameExecutable = false;
    m_userStopped = false;
    // Only Online Fix raises "Self-protection failed"; nothing to scan otherwise.
    m_selfProtectionHandled = !watchingOnlineFix;
    m_selfProtectionScanOffset = 0;
    m_onlineFixWatchUntil =
        watchingOnlineFix ? m_launchStartedAt.addMSecs(kOnlineFixWatchMs) : QDateTime();
    m_timer->setInterval(watchingOnlineFix ? kOnlineFixPollIntervalMs : kPollIntervalMs);
    logLine(QCoreApplication::translate("Core", "Game process started (PID %1)")
                .arg(processId > 0 ? QString::number(processId)
                                   : QCoreApplication::translate("Core", "n/a")));
#ifdef Q_OS_WIN
    if (processId > 0 && installedSteamApiMode(game.installPath) == SteamApiMode::UcOnline2) {
        QTimer::singleShot(15000, this, [this, processId, started = m_launchStartedAt]() {
            if (m_processId != processId || m_launchStartedAt != started)
                return;
            const auto status = ProcessTracker::eosStatus(processId);
            if (status == ProcessTracker::EosStatus::PluginLoaded)
                logLine(QStringLiteral("EOS SDK and EOS_custom plugin loaded."));
            else if (status == ProcessTracker::EosStatus::SdkOnly)
                logLine(QStringLiteral("EOS SDK loaded. EOS_custom plugin not detected 15 seconds after launch."));
        });
    }
#endif
    emit runningGameChanged();
    processId > 0 ? m_timer->start() : m_timer->stop();
}

#ifdef Q_OS_WIN
void LaunchController::observeSteamGame()
{
    if (!m_steamCleanup.original)
        return;
    const QSettings active(steamActiveKey, QSettings::NativeFormat);
    m_steamCleanup.observe(m_processId, active.value(QStringLiteral("pid")).toUInt(),
        [](qint64 root, quint32 candidate) {
            return ProcessTracker::processTreePids(root).contains(candidate);
        });
}

void LaunchController::finishSteamCleanup()
{
    QSettings active(steamActiveKey, QSettings::NativeFormat);
    const auto result = m_steamCleanup.attempt(active, isSteamClientRunning);
    if (result == SteamExitCleanup::Result::Waiting) {
        if (!m_steamExitTimer.isActive()) {
            logLine(QStringLiteral("Waiting for the game process to finish closing."));
            m_steamExitTimer.start();
        }
        return;
    }
    m_steamExitTimer.stop();
    m_steamCleanup = {};
    if (result == SteamExitCleanup::Result::Restored)
        logLine(QStringLiteral("Restored Steam client registration after game exit."));
    else if (result == SteamExitCleanup::Result::TimedOut)
        logLine(QStringLiteral("Steam registration unchanged after waiting for game exit."));
}
#endif

void LaunchController::terminateTrackedLaunch()
{
    if (m_processId > 0) {
#ifdef Q_OS_WIN
        observeSteamGame();
#endif
        for (qint64 pid : relatedLaunchPids(m_processId, m_watchHints)) {
            if (pid > 0)
                ProcessTracker::terminateProcess(pid);
        }
        ProcessTracker::terminateProcess(m_processId);
    }
}

void LaunchController::checkpointPlaytime(qint64 elapsedMs, bool ended, bool discard)
{
    if (!m_hooks.playtimeProgress || m_gameId.isEmpty())
        return;
    if (!ended && elapsedMs - m_creditedPlaytimeMs < 30000)
        return;
    const qint64 credited = discard ? 0 : qMax<qint64>(0, elapsedMs);
    const qint64 delta = credited - m_creditedPlaytimeMs;
    m_creditedPlaytimeMs = credited;
    m_hooks.playtimeProgress(m_gameId, delta, credited, ended);
}

void LaunchController::clearRunning(bool allowOnlineFixFallback, bool suppressQuickExitLog,
                                    int exitCode, bool discardPlaytime)
{
    if (m_gameId.isEmpty())
        return;

    const bool cleanQuit = sessionEndedCleanly(exitCode, combinedLaunchLog(), m_userStopped,
                                              m_sawGameExecutable);

    logLine(QCoreApplication::translate("Core", "Game process exited (code %1)")
                .arg(formatProcessExitCode(exitCode)));

    const QString endedId = m_gameId;
    const qint64 elapsedMs = recordSessionEnd(endedId, cleanQuit);
    const bool earlyFailure = !cleanQuit && elapsedMs >= 0 && elapsedMs < kOnlineFixEarlyExitMs;
    const bool retryWithoutOnlineFix =
        allowOnlineFixFallback && m_watchingOnlineFix && !m_onlineFixFallbackUsed && earlyFailure;
    checkpointPlaytime(elapsedMs, true, discardPlaytime || retryWithoutOnlineFix || !m_sawGameExecutable
                       || (!cleanQuit && elapsedMs < 20000));
    resetRunningState();
    emit runningGameChanged();
    emit launchSessionEnded(endedId, elapsedMs,
                            suppressQuickExitLog || retryWithoutOnlineFix || cleanQuit);
    if (earlyFailure)
        handleEarlySessionExit(endedId, retryWithoutOnlineFix);
}

QString LaunchController::combinedLaunchLog() const
{
    QString combinedLog = m_launchLogLines.join(QLatin1Char('\n'));
    const QString capturePath = launchLogFilePath();
    if (!capturePath.isEmpty() && QFileInfo::exists(capturePath)) {
        QFile file(capturePath);
        if (file.open(QIODevice::ReadOnly | QIODevice::Text))
            combinedLog += QString::fromUtf8(file.readAll());
    }
    return combinedLog;
}

qint64 LaunchController::recordSessionEnd(const QString& endedId, bool cleanQuit)
{
    if (cleanQuit)
        logLine(QCoreApplication::translate("Core", "Stopped by the user"));
    const qint64 elapsedMs = m_sessionClock.isValid() ? m_sessionClock.elapsed() : 0;
    m_lastSessionGameId = endedId;
    m_lastSessionElapsedMs = elapsedMs;
    if (elapsedMs > 0) {
        logLine(QCoreApplication::translate("Core", "Session lasted %1 s")
                    .arg(QString::number(elapsedMs / 1000.0, 'f', 1)));
    }
    const auto diagnostics = ucSessionDiagnostics(m_library ? m_library->gameById(endedId) : nullptr,
        m_ucLogStartedAt.isValid() ? m_ucLogStartedAt : m_launchStartedAt,
        m_ucCompatDataPath);
    for (const auto& message : diagnostics.messages)
        logLine(message);
    if (!diagnostics.hasFailure && !cleanQuit && elapsedMs >= 0 && elapsedMs < 20000) {
        logLine(QCoreApplication::translate(
            "Core",
            "Exited quickly. If game output is empty, check Player.log in the diagnostics below."));
    }
    return elapsedMs;
}

void LaunchController::resetRunningState()
{
#if defined(Q_OS_LINUX)
    if (m_recenterHelper) {
        m_recenterHelper->closeWriteChannel();
        m_recenterHelper.clear();
    }
#endif
    stopSteamShim();
    const qint64 endedPid = m_processId;
#ifdef Q_OS_WIN
    if (m_steamCleanup.original) {
        const QSettings active(steamActiveKey, QSettings::NativeFormat);
        m_steamCleanup.begin(endedPid, active.value(QStringLiteral("pid")).toUInt());
        finishSteamCleanup();
    }
#endif
    m_gameId.clear();
    m_gameTitle.clear();
    m_gameCoverUrl.clear();
    m_processId = 0;
    m_launchStartedAt = {};
    m_ucLogStartedAt = {};
    m_ucCompatDataPath.clear();
    m_sessionClock.invalidate();
    m_watchingOnlineFix = false;
    m_onlineFixWatchUntil = {};
    m_watchHints = {};
    m_sawGameExecutable = false;
    m_userStopped = false;
    m_timer->setInterval(kPollIntervalMs);
    m_timer->stop();
    ProcessTracker::release(endedPid);
}

void LaunchController::handleEarlySessionExit(const QString& endedId, bool retryWithoutOnlineFix)
{
    if (retryWithoutOnlineFix) {
        QTimer::singleShot(0, this, [this, endedId]() {
            handleOnlineFixLaunchFailure(
                endedId,
                QCoreApplication::translate("Core", "Online Fix quit right after launch"));
        });
        return;
    }

    const LibraryGame* game = m_library ? m_library->gameById(endedId) : nullptr;
    if (!hasInstallPath(game) || inspectReFix(*game).present() || installedSteamApiMode(game->installPath) != SteamApiMode::Original)
        return;
    const OnlineFixOverlayState overlay = detectOnlineFixOverlay(game->installPath);
    if (overlay.present && !overlay.enabled && m_hooks.notice) {
        m_hooks.notice(QCoreApplication::translate(
            "Core",
            "Online Fix is off, and the game quit right after start. "
            "Turn it back on in game settings."));
    }
}

void LaunchController::handleOnlineFixSelfProtection(const QString& gameId)
{
    if (gameId.isEmpty() || !m_library)
        return;
    const LibraryGame* game = m_library->gameById(gameId);
    if (!hasInstallPath(game))
        return;

    logLine(QCoreApplication::translate(
        "Core", "Online Fix refused this game: \"Self-protection failed\" (error 4)"));

    if (!steamFixKitAvailable()) {
        logLine(QCoreApplication::translate("Core", "No SteamFix kit in %1 - cannot switch")
                    .arg(steamFixKitDir()));
        if (m_hooks.notice) {
            m_hooks.notice(QCoreApplication::translate(
                "Core",
                "Online Fix refused to run this game (self-protection error 4). Put a "
                "SteamFix kit (SteamFix64.dll + its winmm.dll) in %1 and Sprout will "
                "switch the game to it automatically.")
                               .arg(steamFixKitDir()));
        }
        return;
    }

    const QString executable = !m_watchHints.executablePath.isEmpty()
                                   ? m_watchHints.executablePath
                                   : game->executableOverride;
    const QString installPath = game->installPath;
    const QString appId = realSteamAppId(*game);

    // Close the blocked launch, error box included, before touching its files: on
    // Windows the game still has Online Fix's DLLs loaded, and a loaded DLL can't be
    // moved off its drive. A fresh launchGame() also resets the fallback state.
    terminateTrackedLaunch();
    clearRunning(false, true, -1, true);
    QTimer::singleShot(1500, this, [this, gameId, installPath, executable, appId]() {
        QString summary;
        QString error;
        if (!convertOnlineFixToSteamFix(gameId, scanFixLayout(installPath), executable, appId, &summary,
                                        &error)) {
            logLine(QCoreApplication::translate("Core", "Could not switch to SteamFix: %1")
                        .arg(error));
            if (m_hooks.notice) {
                m_hooks.notice(QCoreApplication::translate(
                    "Core", "Online Fix refused this game, and switching to SteamFix failed: %1")
                                   .arg(error));
            }
            return;
        }

        logLine(summary);
        if (m_hooks.notice) {
            m_hooks.notice(QCoreApplication::translate(
                "Core", "Online Fix refused this game, so it now uses SteamFix. Relaunching."));
        }
        launchGame(gameId);
    });
}

void LaunchController::handleOnlineFixLaunchFailure(const QString& gameId, const QString& reason)
{
    if (gameId.isEmpty() || m_onlineFixFallbackUsed)
        return;
    m_onlineFixFallbackUsed = true;
    logLine(reason);

    if (m_library) {
        const LibraryGame* game = m_library->gameById(gameId);
        if (game && installRequiresOnlineFix(game->installPath)) {
            logLine(QCoreApplication::translate(
                "Core", "This game needs Online Fix - not launching without it"));
            if (m_hooks.notice) {
                m_hooks.notice(QCoreApplication::translate(
                    "Core", "This game needs Online Fix. It quit right after start."));
            }
            return;
        }
    }

    logLine(QCoreApplication::translate(
        "Core", "Disabling Online Fix and launching without it"));

    if (m_hooks.setOnlineFixEnabled)
        m_hooks.setOnlineFixEnabled(gameId, false);

    if (m_hooks.notice) {
        m_hooks.notice(QCoreApplication::translate(
            "Core",
            "Online Fix failed to start this game - launched without it. "
            "You can turn Online Fix back on in game settings."));
    }

    terminateTrackedLaunch();
    clearRunning(false, true, -1, true);
    m_relaunchWithoutOnlineFix = true;
    QTimer::singleShot(350, this, [this, gameId]() { launchGame(gameId); });
}

void LaunchController::logLine(const QString& line)
{
    m_launchLogLines.append(line);
    arachnel::logDiagnostic(
        QStringLiteral("[launch:%1] %2").arg(m_logGameId.isEmpty() ? m_gameId : m_logGameId, line));
}

QString LaunchController::launchLogFilePath() const
{
    return launchLogFilePath(m_logGameId.isEmpty() ? m_gameId : m_logGameId);
}

QString LaunchController::launchLogFilePath(const QString& gameId) const
{
    QString id = gameId.trimmed();
    if (id.isEmpty())
        return {};
    for (QChar& ch : id) {
        if (!ch.isLetterOrNumber() && ch != QLatin1Char('-') && ch != QLatin1Char('_'))
            ch = QLatin1Char('_');
    }
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
        + QStringLiteral("/launch-%1.log").arg(id);
}

QString LaunchController::launchLogText() const
{
    return launchLogText(m_logGameId.isEmpty() ? m_gameId : m_logGameId);
}

QString LaunchController::launchLogHeadline(const QString& gameId) const
{
    if (gameId.isEmpty())
        return {};

    QStringList parts;
    if (m_gameId == gameId) {
        parts.append(QCoreApplication::translate("Core", "Running"));
    } else if (m_lastSessionGameId == gameId && m_lastSessionElapsedMs >= 0) {
        const QString secs = QString::number(m_lastSessionElapsedMs / 1000.0, 'f', 1);
        if (m_lastSessionElapsedMs < 20000) {
            parts.append(QCoreApplication::translate("Core", "Exited after %1 s").arg(secs));
        } else {
            parts.append(QCoreApplication::translate("Core", "Last session %1 s").arg(secs));
        }
    }

    const LibraryGame* game = m_library ? m_library->gameById(gameId) : nullptr;
    if (hasInstallPath(game)) {
        const auto refix = inspectReFix(*game);
        if (refix.present()) {
            parts.append(refix.playable() ? QStringLiteral("ReFix") : refix.issue());
        } else {
            const OnlineFixOverlayState of = detectOnlineFixOverlay(game->installPath);
            parts.append(QCoreApplication::translate("Core", "Online Fix: %1")
                             .arg(onlineFixStatusLabel(of)));
            if (m_steamless) {
                const QVariantMap steamless = SteamlessService::installInfo(game->installPath);
                parts.append(QCoreApplication::translate("Core", "Steamless: %1")
                                 .arg(steamless.value(QStringLiteral("steamlessLabel")).toString()));
            }
        }
    }

#if defined(Q_OS_LINUX)
    if (m_protons && m_settings) {
        const QString protonName = protonVersionName(*m_protons, m_settings, game);
        if (!protonName.isEmpty())
            parts.append(protonName);
        const QString playerLog = newestPlayerLog(m_protons->compatDataPathForGame(gameId));
        if (!playerLog.isEmpty())
            parts.append(playerLogHeadline(playerLog));
    }
#endif

    return parts.join(QStringLiteral(" · "));
}

QString LaunchController::launchLogText(const QString& gameId) const
{
    QString text = gameLogWithCapture(gameId);
    const LibraryGame* game = (!gameId.isEmpty() && m_library) ? m_library->gameById(gameId) : nullptr;
    QStringList extras;
    extras.append(QCoreApplication::translate("Core", "--- Diagnostics ---"));
    extras.append(QStringLiteral("Arachnel %1").arg(QCoreApplication::applicationVersion()));
    extras.append(QStringLiteral("Qt %1").arg(QString::fromLatin1(qVersion())));
    extras.append(QStringLiteral("OS: %1 (%2)")
                      .arg(QSysInfo::prettyProductName(), QSysInfo::currentCpuArchitecture()));
    extras.append(QStringLiteral("Time: %1")
                      .arg(QDateTime::currentDateTime().toString(Qt::ISODate)));
    if (game)
        appendGameDiagnostics(extras, *game);
    if (gameId == m_gameId) {
        const auto diagnostics = ucSessionDiagnostics(game,
            m_ucLogStartedAt.isValid() ? m_ucLogStartedAt : m_launchStartedAt,
            m_ucCompatDataPath);
        extras.append(diagnostics.messages);
    }
    appendPlayerLogDiagnostics(extras, game, gameId);

    if (!text.isEmpty())
        text += QLatin1String("\n\n");
    text += extras.join(QLatin1Char('\n'));

    if (text.trimmed().isEmpty())
        text = QCoreApplication::translate("Core", "No launch has been attempted for this game yet.");
    return text;
}

QString LaunchController::gameLogWithCapture(const QString& gameId) const
{
    QString text;
    if (gameId.isEmpty() || gameId == m_logGameId)
        text = m_launchLogLines.join(QLatin1Char('\n'));

    const QString capturePath = launchLogFilePath(gameId);
    if (!capturePath.isEmpty() && QFileInfo::exists(capturePath)) {
        QFile file(capturePath);
        if (file.open(QIODevice::ReadOnly | QIODevice::Text)) {
            const QString output = QString::fromUtf8(file.readAll()).trimmed();
            if (!output.isEmpty()) {
                if (!text.isEmpty())
                    text += QLatin1String("\n\n");
                text += QCoreApplication::translate("Core", "--- Game output (%1) ---")
                            .arg(QFileInfo(capturePath).fileName());
                text += QLatin1Char('\n');
                text += output;
            }
        }
    }

    return text;
}

void LaunchController::appendGameDiagnostics(QStringList& extras, const LibraryGame& game) const
{
    extras.append(QCoreApplication::translate("Core", "Game: %1 (%2)").arg(game.title, game.id));
    extras.append(QCoreApplication::translate("Core", "Source: %1").arg(game.sourceId));
    extras.append(QCoreApplication::translate("Core", "Install path: %1").arg(game.installPath));
    if (!game.executableOverride.isEmpty()) {
        extras.append(QCoreApplication::translate("Core", "Executable override: %1")
                          .arg(game.executableOverride));
    }
    const auto refix = inspectReFix(game);
    if (refix.present()) {
        extras.append(QStringLiteral("Compatibility: %1").arg(refix.mode()));
        if (!refix.playable())
            extras.append(refix.issue());
        return;
    }
    if (installedSteamApiMode(game.installPath) == SteamApiMode::UcOnline2) {
        extras.append(QStringLiteral("UC-ONLINE2: Original App ID %1").arg(realSteamAppId(game)));
        return;
    }
    const OnlineFixOverlayState of = detectOnlineFixOverlay(game.installPath);
    extras.append(QCoreApplication::translate("Core", "Online Fix: %1")
                      .arg(onlineFixStatusLabel(of)));
    if (of.present && !of.overlayDir.isEmpty()) {
        extras.append(QCoreApplication::translate("Core", "Online Fix dir: %1").arg(of.overlayDir));
    }
    if (m_steamless) {
        const QVariantMap steamless = SteamlessService::installInfo(game.installPath);
        extras.append(QCoreApplication::translate("Core", "Steamless: %1")
                          .arg(steamless.value(QStringLiteral("steamlessLabel")).toString()));
    }
    const QString appId = readSteamAppId(game.installPath);
    if (!appId.isEmpty())
        extras.append(QStringLiteral("steam_appid.txt: %1").arg(appId));
}

void LaunchController::appendPlayerLogDiagnostics(QStringList& extras, const LibraryGame* game,
                                                  const QString& gameId) const
{
#if defined(Q_OS_LINUX)
    if (!m_protons)
        return;
    const QString protonName = protonVersionName(*m_protons, m_settings, game);
    if (!protonName.isEmpty())
        extras.append(QCoreApplication::translate("Core", "Proton: %1").arg(protonName));
    const QString compat = m_protons->compatDataPathForGame(gameId);
    if (compat.isEmpty())
        return;
    extras.append(QStringLiteral("STEAM_COMPAT_DATA_PATH: %1").arg(compat));
    const QString playerLog = newestPlayerLog(compat);
    if (playerLog.isEmpty())
        extras.append(QCoreApplication::translate("Core", "Player.log: not found under Proton prefix yet"));
#else
    Q_UNUSED(gameId);
    const QString playerLog = game ? newestPlayerLog(game->installPath) : QString();
#endif
    if (playerLog.isEmpty())
        return;
    const QString snippet = smartLogTail(readFileTailUtf8(playerLog, kPlayerLogMaxBytes).trimmed());
    extras.append(QCoreApplication::translate("Core", "--- Player.log (%1) ---").arg(playerLog));
    if (!snippet.isEmpty())
        extras.append(snippet);
}

bool LaunchController::hasLaunchLog(const QString& gameId) const
{
    if (gameId.isEmpty())
        return false;
    if (gameId == m_logGameId && !m_launchLogLines.isEmpty())
        return true;
    const QString path = launchLogFilePath(gameId);
    return !path.isEmpty() && QFileInfo::exists(path) && QFileInfo(path).size() > 0;
}

void LaunchController::pollRunningGame()
{
    if (m_processId <= 0)
        return;

#ifdef Q_OS_WIN
    observeSteamGame();
#endif
    if (relatedGameExecutableAlive(m_processId, m_watchHints))
        m_sawGameExecutable = true;
    if (m_sawGameExecutable && m_sessionClock.isValid())
        checkpointPlaytime(m_sessionClock.elapsed(), false, false);

    if (pollOnlineFixSelfProtection() || pollOnlineFixLaunchFailure())
        return;

    if (m_watchingOnlineFix && m_onlineFixWatchUntil.isValid()
        && QDateTime::currentDateTime() > m_onlineFixWatchUntil) {
        m_watchingOnlineFix = false;
        m_timer->setInterval(kPollIntervalMs);
    }

    int exitCode = -1;
    if (!ProcessTracker::isProcessRunning(m_processId, &exitCode)
        && !relatedGameExecutableAlive(m_processId, m_watchHints))
        queueRunningGameExit(exitCode);
}

bool LaunchController::pollOnlineFixSelfProtection()
{
    // The dialog blocks the game rather than killing it, so no exit-based check
    // ever fires - the user just sees an error box. WINEDEBUG=+msgbox puts its
    // text in the launch log; look for it there.
    if (m_selfProtectionHandled || !m_launchStartedAt.isValid()
        || m_launchStartedAt.msecsTo(QDateTime::currentDateTime()) > kSelfProtectionScanMs)
        return false;

    bool foundInLog = false;
    const QString capturePath = launchLogFilePath();
    QFile capture(capturePath);
    if (!capturePath.isEmpty() && capture.open(QIODevice::ReadOnly)
        && capture.size() > m_selfProtectionScanOffset) {
        // Read only what was written since the last tick, backing up a little so
        // a match split across two reads is still seen.
        constexpr qint64 kOverlap = 32;
        capture.seek(qMax<qint64>(0, m_selfProtectionScanOffset - kOverlap));
        const QByteArray fresh = capture.readAll();
        m_selfProtectionScanOffset = capture.pos();
        foundInLog = fresh.contains("Self-protection failed");
    }
    // Windows captures no game output, so look for the box itself.
    if (!foundInLog && !onlineFixSelfProtectionVisible(m_processId, m_watchHints))
        return false;

    m_selfProtectionHandled = true;
    const QString gameId = m_gameId;
    QTimer::singleShot(0, this, [this, gameId]() { handleOnlineFixSelfProtection(gameId); });
    return true;
}

bool LaunchController::pollOnlineFixLaunchFailure()
{
    if (!m_watchingOnlineFix || m_onlineFixFallbackUsed || !m_onlineFixWatchUntil.isValid()
        || QDateTime::currentDateTime() > m_onlineFixWatchUntil)
        return false;

    if (wineErrorDialogVisible(m_processId, m_watchHints)) {
        int dialogExit = -1;
        const bool parentAlive = ProcessTracker::isProcessRunning(m_processId, &dialogExit);
        const bool gameAlive = relatedGameExecutableAlive(m_processId, m_watchHints);
        if (!parentAlive && !gameAlive) {
            const QString gameId = m_gameId;
            handleOnlineFixLaunchFailure(
                gameId,
                QCoreApplication::translate("Core", "Online Fix showed an error dialog"));
            return true;
        }
    }

    // Proton often reparents the game off the launch pid. If the exe vanishes
    // with a crash in the log, fall back. A clean close waits for the wrapper.
    if (!m_sawGameExecutable || relatedGameExecutableAlive(m_processId, m_watchHints))
        return false;

    int exitCode = -1;
    const bool wrapperAlive = ProcessTracker::isProcessRunning(m_processId, &exitCode);
    const bool crashed = gameCrashed(exitCode, combinedLaunchLog());
    if (!wrapperAlive) {
        queueRunningGameExit(exitCode);
        return true;
    }
    if (!crashed)
        return false;

    const QString gameId = m_gameId;
    handleOnlineFixLaunchFailure(
        gameId, QCoreApplication::translate("Core", "Online Fix quit right after launch"));
    return true;
}

void LaunchController::queueRunningGameExit(int exitCode)
{
    QTimer::singleShot(0, this, [this, exitCode]() { clearRunning(true, false, exitCode); });
}

QVector<GameLaunchOption> LaunchController::availableLaunchOptions(const QString& gameId) const
{
    const LibraryGame* game = m_library ? m_library->gameById(gameId) : nullptr;
    if (!hasInstallPath(game))
        return {};

    // Managed Steam API modes pin the executable whose compatibility files
    // were prepared. Different arguments for that same executable are safe.
    const auto mode = installedSteamApiMode(game->installPath);
    const auto pinned = mode == SteamApiMode::Original ? QString() : managedSteamExecutable(game->installPath);
    const auto compatibleOptions = [&](QVector<GameLaunchOption> options) {
        if (mode != SteamApiMode::Original) {
            const auto executable = QFileInfo(pinned).canonicalFilePath();
            options.erase(std::remove_if(options.begin(), options.end(), [&](const auto& option) {
                return executable.isEmpty() || QFileInfo(option.executable).canonicalFilePath() != executable;
            }), options.end());
        }
        return options;
    };

    if (ISourcePlugin* plugin = m_plugins ? m_plugins->plugin(game->sourceId) : nullptr) {
        const auto opts = plugin->launchOptions(*game);
        if (!opts.isEmpty())
            return compatibleOptions(opts);
    }

    if (!game->launchOptions.isEmpty())
        return compatibleOptions(game->launchOptions);

    QFile marker(game->installPath + QStringLiteral("/.arachnel-steamidra"));
    if (!marker.open(QIODevice::ReadOnly))
        return {};
    const auto root = QJsonDocument::fromJson(marker.readAll()).object();
    const auto entries = root.value(QStringLiteral("launchOptions")).toArray();
    QVector<GameLaunchOption> options;
    for (const auto& entry : entries) {
        const auto obj = entry.toObject();
        GameLaunchOption opt;
        opt.executable = obj.value(QStringLiteral("path")).toString();
        if (opt.executable.isEmpty())
            opt.executable = obj.value(QStringLiteral("executable")).toString();
        if (opt.executable.isEmpty() || !QFileInfo::exists(opt.executable))
            continue;
        opt.id = obj.value(QStringLiteral("id")).toString();
        opt.title = obj.value(QStringLiteral("title")).toString();
        opt.workingDirectory = obj.value(QStringLiteral("workingDirectory")).toString();
        for (const auto& arg : obj.value(QStringLiteral("arguments")).toArray())
            opt.arguments.append(arg.toString());
        opt.type = obj.value(QStringLiteral("type")).toString();
        opt.isDefault = obj.value(QStringLiteral("isDefault")).toBool();
        options.append(opt);
    }
    return compatibleOptions(options);
}

void LaunchController::setGameSelectedLaunchOption(const QString& gameId, const QString& optionId)
{
    if (m_hooks.setSelectedLaunchOption)
        m_hooks.setSelectedLaunchOption(gameId, optionId);
}

bool LaunchController::rejectLaunchWhileRunning(const QString& gameId) const
{
    if (mods::ModManager::instance().modifying(gameId)) {
        if (m_hooks.notice)
            m_hooks.notice(QCoreApplication::translate("Mods", "Wait for the mod operation to finish before launching."));
        return true;
    }
    if (!gameRunning())
        return false;
    if (m_gameId != gameId && m_hooks.notice) {
        m_hooks.notice(QCoreApplication::translate("Core", "Stop %1 before starting another game")
                           .arg(m_gameTitle.isEmpty() ? m_gameId : m_gameTitle));
    }
    return true;
}

void LaunchController::launchGame(const QString& gameId, const QString& optionId)
{
    const LibraryGame* game = m_library->gameById(gameId);
    if (!hasInstallPath(game)) {
        if (m_hooks.notice)
            m_hooks.notice(QCoreApplication::translate("Core", "Game is not installed yet"));
        return;
    }
    if (m_launchPending || rejectLaunchWhileRunning(gameId))
        return;
#ifdef Q_OS_WIN
    if (m_steamExitTimer.isActive()) {
        if (m_hooks.notice)
            m_hooks.notice(QCoreApplication::translate("Core",
                "The previous game is still closing. Try Play again in a few seconds."));
        return;
    }
#endif

    if (optionId.isEmpty() && game->selectedLaunchOptionId.isEmpty()
        && !inspectReFix(*game).present()) {
        const QVector<GameLaunchOption> options = availableLaunchOptions(gameId);
        if (options.size() > 1) {
            emit launchOptionSelectionRequested(gameId, options);
            return;
        }
    }

    arachnel::logBreadcrumb(QStringLiteral("launch"), gameId);

    const bool fromOfFallback = m_relaunchWithoutOnlineFix;
    m_relaunchWithoutOnlineFix = false;
    // Fresh Play click can retry OF fallback; auto relaunch after disable must not.
    if (!fromOfFallback) {
        m_onlineFixFallbackUsed = false;
        m_launchLogLines.clear();
    }
    m_logGameId = gameId;
    m_ucLogStartedAt = {};
    m_ucCompatDataPath.clear();
    logLine(QCoreApplication::translate("Core", "Launching %1 (%2)").arg(game->title, gameId));
    logLine(QCoreApplication::translate("Core", "Install path: %1").arg(game->installPath));
    logLine(QCoreApplication::translate("Core", "Source: %1").arg(game->sourceId));

    LibraryGame gameCopyBase = *game;
    if (!optionId.isEmpty())
        gameCopyBase.selectedLaunchOptionId = optionId;
    m_launchPending = true;
    // A one-off launch option can point to another executable. Never install
    // files for the default executable while launching a different one.
    const bool autoSetup = !fromOfFallback && (optionId.isEmpty() || optionId == game->selectedLaunchOptionId);
    QTimer::singleShot(0, this, [this, gameId, gameCopyBase, autoSetup]() {
        if (m_library->gameById(gameId) == nullptr) {
            m_launchPending = false;
            return;
        }
        if (autoSetup && m_hooks.prepareCompatibility) {
            QString summary;
            const bool ready = m_hooks.prepareCompatibility(gameId, summary);
            if (!summary.isEmpty())
                logLine(summary);
            if (!ready) {
                m_launchPending = false;
                return;
            }
        }
        LibraryGame gameCopy = gameCopyBase;
        prepareInstallForLaunch(gameCopy);
        auto resume = [this, gameCopy](bool ready) {
            m_launchPending = false;
            const auto* current = m_library->gameById(gameCopy.id);
            if (ready && installStillAvailable(current, gameCopy))
                launchAfterRuntime(gameCopy);
        };
        if (m_hooks.ensureRuntime) m_hooks.ensureRuntime(gameCopy, std::move(resume));
        else resume(true);
    });
}

void LaunchController::prepareInstallForLaunch(LibraryGame& gameCopy)
{
    if (inspectReFix(gameCopy).present())
        return;
    if (!gameCopy.installPath.isEmpty()) {
        healWindowsInstallLayout(gameCopy.installPath);
        const int unityHealed = healUnityScriptingAssemblies(gameCopy.installPath);
        if (unityHealed > 0) {
            const QString repaired = QCoreApplication::translate(
                "Core",
                "Repaired mixed Unity data files (Windows/Linux/Mac depots overlapped)");
            logLine(repaired);
            if (m_hooks.notice)
                m_hooks.notice(QCoreApplication::translate(
                    "Core",
                    "Repaired mixed Unity files. Turn Online Fix back on in game settings."));
        }
    }
    if (m_protons) {
        const int repairedPrefixes = m_protons->repairCorruptPrefixForGame(gameCopy.id);
        if (repairedPrefixes > 0)
            logLine(QCoreApplication::translate(
                        "Core",
                        "Repaired %1 corrupted Proton prefix director%2 before launch")
                        .arg(repairedPrefixes)
                        .arg(repairedPrefixes == 1 ? QStringLiteral("y") : QStringLiteral("ies")));

        // Nothing rewrites the prefix's version marker: Proton owns that file and is
        // the only thing that knows what it should say. Arachnel used to write its own
        // idea of the version there, which Proton rejected on every launch
        // ("Prefix has an invalid version?!") before repairing it itself - so the next
        // launch broke it again, running a full prefix upgrade every time.
    }
    if (gameCopy.executableOverride.contains(QLatin1Char('\\'))) {
        QString override = gameCopy.executableOverride;
        override.replace(QLatin1Char('\\'), QLatin1Char('/'));
        gameCopy.executableOverride = QFileInfo::exists(override) ? override : QString();
    }
    if (!gameCopy.executableOverride.isEmpty())
        logLine(QCoreApplication::translate("Core", "Executable override: %1")
                    .arg(gameCopy.executableOverride));
}

void LaunchController::launchAfterRuntime(const LibraryGame& gameCopy)
{
    const auto mode = installedSteamApiMode(gameCopy.installPath);
    const auto refix = inspectReFix(gameCopy);
    if (!refix.present() && mode == SteamApiMode::UcOnline2) {
        m_launchPending = true;
        const auto probe = [this, gameCopy] {
            if (!installStillAvailable(m_library->gameById(gameCopy.id), gameCopy)
                || installedSteamApiMode(gameCopy.installPath) != SteamApiMode::UcOnline2)
                return SteamStatus::Cancelled;
            return steamStatus();
        };
        awaitSteam(this, probe, tryStartSteamClient, [this](SteamStatus status) {
            const auto message = steamProgress(status);
            logLine(message);
            if (m_hooks.notice)
                m_hooks.notice(message);
        }, [this, gameCopy](SteamStatus status) {
            m_launchPending = false;
            if (status == SteamStatus::Cancelled || inspectReFix(gameCopy).present())
                return;
            if (status != SteamStatus::Ready) {
                const auto error = ucSteamClientError(status);
                const auto tag = status == SteamStatus::Starting
                    ? QStringLiteral("[Steam startup] ") : QStringLiteral("[Steam client] ");
                logLine(tag + error);
                if (m_hooks.notice)
                    m_hooks.notice(error);
                return;
            }
            launchWithRuntime(gameCopy);
        });
        return;
    }
    launchWithRuntime(gameCopy);
}

void LaunchController::launchWithRuntime(const LibraryGame& gameCopy)
{
    const auto mode = installedSteamApiMode(gameCopy.installPath);
    const auto refix = inspectReFix(gameCopy);
    if (!refix.present() && mode != SteamApiMode::UcOnline2)
        runSteamless(gameCopy);
    std::optional<LaunchInfo> info = buildLaunchInfo(gameCopy, refix);
    if (!info)
        return;

    FixLayoutScan fixLayout = refix.present() ? FixLayoutScan{} : scanFixLayout(gameCopy.installPath);
    const OnlineFixOverlayState overlayBefore = detectOnlineFixOverlay(fixLayout);
    const bool managed = mode != SteamApiMode::Original;
    const bool watchOnlineFix = !refix.present() && !managed && overlayBefore.enabled && !m_onlineFixFallbackUsed;
    WineErrorWatchHints watchHints;
    if (refix.present()) {
        logLine(QStringLiteral("Compatibility: %1").arg(refix.mode()));
    } else if (managed) {
        if (!prepareSteamApiLaunch(gameCopy, *info, overlayBefore, mode))
            return;
        watchHints.installPath = gameCopy.installPath;
        watchHints.executablePath = managedRuntimeExecutable(gameCopy.installPath, chooseLaunchExecutable(*info, gameCopy));
        watchHints.executableName = QFileInfo(watchHints.executablePath).fileName();
    } else {
        watchHints = prepareOnlineFix(gameCopy, *info, fixLayout, overlayBefore);
        startSteamIfFixNeedsIt(gameCopy, *info, fixLayout);
        if (!watchHints.executablePath.isEmpty()) {
            const QString summary = ensureSteamApiDllForExecutable(gameCopy.installPath, watchHints.executablePath);
            if (!summary.isEmpty())
                logLine(summary);
        }
    }
    const bool launchVr = applyVrLaunchMode(gameCopy, *info);

    const QString artituxWrapper = m_hooks.artituxWrapper ? m_hooks.artituxWrapper() : QString();
    ResolvedLaunch resolved =
        resolveLaunch(*info, gameCopy, *m_settings, m_protons, artituxWrapper);
    if (!resolved.artituxError.isEmpty()) {
        logLine(QStringLiteral("[Artitux] ") + resolved.artituxError);
        if (m_hooks.notice)
            m_hooks.notice(resolved.artituxError);
        return;
    }
    if (!refix.present() && mode == SteamApiMode::UcOnline2
        && realSteamAppId(gameCopy) == QStringLiteral("892970")) {
        // Valheim reads SteamAppId before Steamworks initializes. Only its startup
        // check needs the game ID. Leave the UC runtime and overlay settings alone.
        resolved.environment.insert(QStringLiteral("SteamAppId"), realSteamAppId(gameCopy));
        resolved.requireChildEnvironment = true;
        logLine(QStringLiteral("Valheim: Using original SteamAppId for startup."));
    }
    if (resolved.program.isEmpty()) {
        const QString notFound =
            QCoreApplication::translate("Core", "Executable not found for %1").arg(gameCopy.title);
#if defined(Q_OS_LINUX)
        logLine(QCoreApplication::translate(
            "Core", "Could not resolve a launch command (missing Proton or game executable)."));
#endif
        logLine(QStringLiteral("[Launch target] ") + notFound);
        if (m_hooks.notice)
            m_hooks.notice(notFound);
        return;
    }
    if (launchVr)
        prepareVrRuntime(resolved);
    logLaunchSummary(gameCopy, resolved, (refix.present() || mode == SteamApiMode::UcOnline2) ? nullptr : &fixLayout);
    startResolvedLaunch(gameCopy, resolved, watchOnlineFix, watchHints);
    startRecenterHelper(launchVr, gameCopy.forceVrFloor, resolved);
}

void LaunchController::startRecenterHelper(bool launchVr, bool forceFloor, const ResolvedLaunch& resolved)
{
#if defined(Q_OS_LINUX)
    if (!launchVr || !gameRunning())
        return;
    const auto config = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
    if (!usesExternalVrRuntime(resolved.environment, config)
        || !shouldRecenterWiVRn(resolved.environment, config))
        return;

    // Keep optional native IPC and server disconnects isolated from the UI.
    // Leave the helper alive to restore the local origin on pipe EOF, including
    // when the launcher exits. A parented QProcess would kill it immediately.
    auto* helper = new QProcess;
    connect(this, &QObject::destroyed, helper, &QProcess::closeWriteChannel);
    m_recenterHelper = helper;
    helper->setProcessChannelMode(QProcess::ForwardedChannels);
    connect(helper, &QProcess::finished, helper, &QObject::deleteLater);
    connect(helper, &QProcess::errorOccurred, helper, &QObject::deleteLater);
    const auto option = forceFloor ? QStringLiteral("--wivrn-floor-helper")
                                   : QStringLiteral("--wivrn-recenter-helper");
    helper->start(QCoreApplication::applicationFilePath(), {option});
#else
    Q_UNUSED(forceFloor);
    Q_UNUSED(launchVr);
    Q_UNUSED(resolved);
#endif
}

bool LaunchController::prepareSteamApiLaunch(const LibraryGame& game, LaunchInfo& info,
                                            const OnlineFixOverlayState& overlay, SteamApiMode mode)
{
    const auto reject = [this](const QString& context, const QString& error) {
        logLine(context + error);
        if (m_hooks.notice)
            m_hooks.notice(error);
        return false;
    };
    const bool ucOnline = mode == SteamApiMode::UcOnline2;
    QString repairError;
    if (!ucOnline && !prepareOfflineMode(game.installPath, &repairError)) {
        const auto error = repairError.isEmpty() ? QCoreApplication::translate("OfflineMode",
            "Could not update Offline Mode. Check the compatibility files.") : repairError;
        return reject(QStringLiteral("[Compatibility files] "), error);
    }
    const QString executable = chooseLaunchExecutable(info, game);
    if (overlay.enabled || detectUnsteamOverlay(game.installPath).enabled
        || activeSteamApiDll(game.installPath, executable).isEmpty()) {
        const QString error = QCoreApplication::translate("OfflineMode",
            "The compatibility files have changed. Select Original files before changing the executable or compatibility files.");
        return reject(QStringLiteral("[Compatibility files] "), error);
    }

    if (ucOnline) {
        const auto error = ucSteamClientError(steamStatus());
        if (!error.isEmpty())
            return reject(QStringLiteral("[Steam client] "), error);
    }
    const QString appId = realSteamAppId(game);
    GameDetection detected;
    bool migratedPhotonMode = false;
    std::optional<UcPhotonConfig> migratedPreference;
    if (ucOnline && !prepareUcMultiplayer(game.installPath, appId, &repairError, &game, &detected,
                                          false, &migratedPhotonMode, &migratedPreference)) {
        const auto error = repairError.isEmpty() ? QCoreApplication::translate("OfflineMode",
            "Could not update UC-ONLINE2. Check the game ID and compatibility files.") : repairError;
        return reject(QStringLiteral("[Compatibility files] "), error);
    }
    if (migratedPreference && m_hooks.savePhotonPreference)
        m_hooks.savePhotonPreference(game.id, *migratedPreference);
    if (migratedPhotonMode) {
        const auto notice = QCoreApplication::translate("Core",
            "Photon now defaults to Local mode. Every player needs UC-ONLINE2 local mode enabled. "
            "Local mode cannot join older Photon app sessions. Review Photon mode in Game Settings.");
        logLine(notice);
        if (m_hooks.notice)
            m_hooks.notice(notice);
    }
    if (ucOnline)
        info.environmentExtras.insert(QStringLiteral("ARACHNEL_USE_STEAM_RUNTIME"), QStringLiteral("1"));
    else
        info.environmentExtras.remove(QStringLiteral("ARACHNEL_USE_STEAM_RUNTIME"));
    info.environmentExtras.remove(QStringLiteral("LD_PRELOAD"));
    info.environmentExtras.remove(QStringLiteral("WINEDLLOVERRIDES"));
    if (ucOnline) {
        const bool overlayEnabled = ucSteamOverlay(game.installPath).value_or(false);
        applyUcSteamEnvironment(info, overlayEnabled);
        info.wineDllOverrides = QStringLiteral("steam_api64,steam_api=n,b");
        logLine(QStringLiteral("UC-ONLINE2: Spacewar (%1), original App ID %2")
                    .arg(QString::fromLatin1(kUcMultiplayerId), appId));
        logLine(overlayEnabled ? QStringLiteral("UC-ONLINE2: Steam overlay requested")
                               : QStringLiteral("UC-ONLINE2: Steam overlay off"));
        logUcComponents(game.installPath, detected);
    } else {
        applyOfflineSteamEnvironment(info, appId);
    }
    logLine(ucOnline ? QCoreApplication::translate("OfflineMode", "Launching with UC-ONLINE2.")
                     : QCoreApplication::translate("OfflineMode", "Launching in Offline Mode."));
    return true;
}

void LaunchController::logUcComponents(const QString& installPath, const GameDetection& detected)
{
    const auto managedExe = managedSteamExecutable(installPath);
    if (detected.eosSdk) {
        logLine(QStringLiteral("Epic Online Services SDK detected."));
        if (detected.windowsBits == 64)
            logLine(ucEosPluginPresent(managedExe)
                        ? QStringLiteral("EOS_custom plugin installed.")
                        : QStringLiteral("EOS_custom plugin missing or unreadable."));
    }
    if (detected.unityGamingServices && detected.windowsBits == 64
        && detected.runtime == QStringLiteral("IL2CPP")) {
        logLine(QStringLiteral("Unity Gaming Services detected."));
        logLine(ucUnityAuthPluginPresent(managedExe)
                    ? QStringLiteral("unity_auth_bypass plugin installed.")
                    : QStringLiteral("unity_auth_bypass plugin missing or unreadable."));
    }
    if (detected.windowsBits == 64 && detected.engine == QStringLiteral("Unity")
        && !detected.photon.isEmpty()) {
        logLine(QStringLiteral("Photon components detected: %1")
                    .arg(detected.photon.join(QStringLiteral(", "))));
        logLine(ucPhotonPluginPresent(managedExe)
                    ? QStringLiteral("photon_universal plugin installed.")
                    : QStringLiteral("photon_universal plugin not installed."));
        if (const auto options = ucOptions(installPath)) {
            const auto mode = ucPhotonPreferenceMode(options->photon);
            if (mode != UcPhotonMode::Automatic)
                logLine(QStringLiteral("Photon configured mode: %1").arg(ucPhotonModeKey(mode)));
        }
    }
}

void LaunchController::runSteamless(const LibraryGame& game)
{
    if (!m_steamless)
        return;
    QString steamlessError;
    const int stripped = m_steamless->ensureUnpacked(game.installPath, &steamlessError);
    if (stripped > 0) {
        logLine(QCoreApplication::translate("Core", "Steamless removed SteamStub from %1 file(s)")
                    .arg(stripped));
    } else if (stripped < 0) {
        const QString reason = steamlessError.isEmpty()
                                   ? QCoreApplication::translate("Core", "unknown error")
                                   : steamlessError;
        logLine(QCoreApplication::translate("Core", "Steamless: %1").arg(reason));
        if (m_hooks.notice)
            m_hooks.notice(QCoreApplication::translate("Core", "Steamless failed: %1").arg(reason));
        // Still try to launch - games without a live stub may boot anyway.
    }
}

static LaunchInfo reFixLaunchInfo(const LibraryGame& game, const ReFixInstall& refix)
{
    LaunchInfo info;
    info.executable = refix.executable;
    for (const auto& option : game.launchOptions) {
        const bool selected = game.selectedLaunchOptionId.isEmpty()
            ? option.isDefault || game.launchOptions.size() == 1
            : option.id == game.selectedLaunchOptionId;
        if (selected && QFileInfo(QDir(game.installPath), option.executable) == QFileInfo(refix.executable)) {
            info.arguments = option.arguments;
            info.workingDirectory = option.workingDirectory;
            break;
        }
    }
    return info;
}

std::optional<LaunchInfo> LaunchController::buildLaunchInfo(const LibraryGame& game)
{
    return buildLaunchInfo(game, inspectReFix(game));
}

std::optional<LaunchInfo> LaunchController::buildLaunchInfo(const LibraryGame& game, const ReFixInstall& refix)
{
    LaunchInfo info;
    if (refix.present()) {
        if (!refix.playable()) {
            logLine(refix.issue());
            if (m_hooks.notice)
                m_hooks.notice(refix.issue());
            return std::nullopt;
        }
        return reFixLaunchInfo(game, refix);
    }
    const auto mode = installedSteamApiMode(game.installPath);
    const QString pinned = mode == SteamApiMode::Original ? QString() : managedSteamExecutable(game.installPath);
    if (!pinned.isEmpty()) {
        // Keep the selected launch arguments without asking a source plugin
        // to repair Online Fix or provide its own launch environment.
        const auto options = availableLaunchOptions(game.id);
        applySelectedLaunchOption(info, options, game.selectedLaunchOptionId);
        if (info.executable.isEmpty()) {
            for (const auto& option : options) {
                if (option.executable == pinned && (option.isDefault || options.size() == 1)) {
                    info.arguments = option.arguments;
                    info.workingDirectory = option.workingDirectory;
                    break;
                }
            }
            info.executable = pinned;
        }
    } else if (ISourcePlugin* plugin = m_plugins->plugin(game.sourceId)) {
        // Older Offline Mode installs have no saved executable.
        if (mode == SteamApiMode::Original)
            syncLaunchDlc(*plugin, game, m_hooks);
        info = plugin->launchInfo(game);
    }
    if (!game.selectedLaunchOptionId.isEmpty() && !hasUsableExecutable(info))
        applySelectedLaunchOption(info, availableLaunchOptions(game.id), game.selectedLaunchOptionId);
    if (info.executable.isEmpty() && game.executableOverride.isEmpty())
        info.executable = findGameExecutableInTree(game.installPath);

    // Depot installs must run the local exe (Proton / Windows), never Steam as the game host.
    if (launchesThroughSteamStore(info.arguments)) {
        const QString reason = QCoreApplication::translate(
            "Core",
            "Game files are missing or incomplete - reinstall from the catalog. "
            "Steam Store launch is not used.");
        logLine(reason);
        if (m_hooks.notice)
            m_hooks.notice(reason);
        return std::nullopt;
    }

    // Apply installscript.vdf registry entries for Ubisoft, EA, and Steam titles before launch.
    if (!game.installPath.isEmpty()) {
        QString protonPrefix;
#if defined(Q_OS_LINUX)
        // Proton keeps the Wine prefix (system.reg) in compatdata/<id>/pfx, not in the
        // compatdata folder itself.
        if (m_protons)
            protonPrefix = m_protons->compatDataPathForGame(game.id) + QStringLiteral("/pfx");
#endif
        applyInstallScriptForGame(game.installPath, protonPrefix);
    }
    if (isUbisoftGame(game.installPath)) {
        if (!info.arguments.contains(QStringLiteral("-uplay_steam_mode")))
            info.arguments.append(QStringLiteral("-uplay_steam_mode"));
        logLine(QCoreApplication::translate("Core", "Ubisoft game detected - applied launcher-less Steam mode"));
    }
    return info;
}

WineErrorWatchHints LaunchController::prepareOnlineFix(const LibraryGame& game, LaunchInfo& info,
                                                       FixLayoutScan& fixLayout,
                                                       const OnlineFixOverlayState& overlayBefore)
{
    WineErrorWatchHints watchHints;
    watchHints.installPath = game.installPath;
    watchHints.executablePath = chooseLaunchExecutable(info, game);
    watchHints.executableName = QFileInfo(watchHints.executablePath).fileName();
    watchHints.fakeSteamAppId = fakeSteamAppIdIn(
        overlayBefore.overlayDir.isEmpty() ? game.installPath : overlayBefore.overlayDir);

    // Put the fix next to the executable before anything reads it, or the loader is never
    // found and the layer does nothing while reporting itself enabled.
    bool layoutChanged = false;
    if (const int placed = overlayBefore.present
            ? healOnlineFixLayoutForExecutable(fixLayout, watchHints.executablePath)
            : 0;
        placed > 0) {
        layoutChanged = true;
        logLine(QCoreApplication::translate(
                    "Core", "Online Fix: placed %1 file(s) next to the game executable")
                    .arg(placed));
    }

    // steamidra embeds online-fix.me's generic x64 kit without the winmm.dll that loads it
    // (its harvest never collects the loader), so OnlineFix64.dll sits there inert: the
    // game talks to real Steam as Spacewar and either refuses the id (Valheim) or hangs in
    // its networking (Invokyr). Online Fix cannot work like this, so switch to SteamFix
    // now, the same way an error-4 refusal does.
    if (onlineFixMissingLoader(fixLayout, watchHints.executablePath) && steamFixKitAvailable()) {
        QString summary;
        QString error;
        if (convertOnlineFixToSteamFix(game.id, fixLayout, watchHints.executablePath,
                                       realSteamAppId(game), &summary, &error)) {
            layoutChanged = true;
            logLine(QCoreApplication::translate(
                        "Core", "Online Fix has no winmm.dll loader here, so it can "
                                "never load; switched to SteamFix. %1")
                        .arg(summary));
        } else {
            logLine(QCoreApplication::translate(
                        "Core", "Online Fix has no loader; switching to SteamFix "
                                "failed: %1")
                        .arg(error));
        }
    }

    if (layoutChanged)
        fixLayout = scanFixLayout(game.installPath);
    applyOnlineFixLaunchInfo(fixLayout, &info, realSteamAppId(game), watchHints.executablePath);
#if defined(Q_OS_LINUX)
    if (const QString id = info.environmentExtras.value(QStringLiteral("SteamGameId"));
        !id.isEmpty())
        watchHints.fakeSteamAppId = id;
#endif
    return watchHints;
}

void LaunchController::startSteamIfFixNeedsIt(const LibraryGame& game, const LaunchInfo& info,
                                              const FixLayoutScan& fixLayout)
{
    const OnlineFixOverlayState overlay = detectOnlineFixOverlay(fixLayout);
#if defined(Q_OS_LINUX)
    if (overlay.enabled)
        logLine(QCoreApplication::translate("Core", "Online Fix overlay detected"));
#endif
    // FreeTP SteamFix needs the Steam client for SpaceWar/overlay IPC. OF.me
    // (OnlineFix.ini) does not - starting Steam next to it often trips Self-protection
    // (error 4) under Proton.
    const QString fixDir = overlay.overlayDir.isEmpty() ? game.installPath : overlay.overlayDir;
    if (overlay.enabled && isSteamFixLayer(fixDir, info.environmentExtras)
        && !isSteamClientRunning()) {
        tryStartSteamClient();
        if (m_hooks.notice) {
            m_hooks.notice(QCoreApplication::translate(
                "Core",
                "Steam is not running - Online Fix needs it for SpaceWar/overlay. Starting Steam…"));
        }
    }
}

bool LaunchController::applyVrLaunchMode(const LibraryGame& game, LaunchInfo& info)
{
    // Judge the executable and arguments the launch will really use, as the Steam
    // shortcut does: an override wins over the plugin's executable, and global
    // launch arguments count as much as the game's own.
    const auto userArgs = parseLaunchOptions(m_settings->globalLaunchArgs()).arguments
                        + parseLaunchOptions(game.launchArgs).arguments;
    const VrGameDetection vrDetection =
        detectVrGame(game.installPath, chooseLaunchExecutable(info, game), game.genres, game.title,
                     availableLaunchOptions(game.id), game.selectedLaunchOptionId,
                     info.arguments + userArgs);
    if (vrDetection.vrMode == VrMode::VrOptional && !vrDetection.isCurrentLaunchVr) {
        logLine(QCoreApplication::translate("Core", "Hybrid VR/Desktop game detected - launching in 2D Desktop mode"));
        return false;
    }
    if (!vrDetection.isCurrentLaunchVr)
        return false;
    logLine(QCoreApplication::translate("Core", "VR launch mode active (runtime: %1, engine: %2)")
                .arg(vrRuntimeName(vrDetection.runtime),
                     vrDetection.isUnreal ? QStringLiteral("Unreal Engine")
                                          : (vrDetection.isUnity ? QStringLiteral("Unity")
                                                                 : QStringLiteral("Standard"))));
    if (addVrArguments(info, userArgs, vrDetection.suggestedArgs)) {
        logLine(QCoreApplication::translate("Core", "Applied VR launch arguments: %1")
                    .arg(vrDetection.suggestedArgs.join(QLatin1Char(' '))));
    }
    return true;
}

void LaunchController::prepareVrRuntime(ResolvedLaunch& resolved)
{
#if defined(Q_OS_LINUX)
    // Check the final environment so per-game overrides also take effect.
    if (usesExternalVrRuntime(resolved.environment,
                              QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation))) {
        const auto key = QStringLiteral("PRESSURE_VESSEL_IMPORT_OPENXR_1_RUNTIMES");
        if (!resolved.environment.contains(key))
            resolved.environment.insert(key, QStringLiteral("1"));
        logLine(QCoreApplication::translate("Core", "Using the selected VR runtime. Skipping SteamVR startup."));
        return;
    }
#else
    Q_UNUSED(resolved);
#endif
    if (!isSteamVrRunning()) {
        logLine(QCoreApplication::translate("Core", "SteamVR is not running. Starting SteamVR…"));
        if (tryStartSteamVr()) {
            logLine(QCoreApplication::translate("Core", "SteamVR start requested"));
        } else {
            logLine(QCoreApplication::translate(
                "Core",
                "Could not start SteamVR automatically. Make sure SteamVR is installed and running."));
        }
    }
}

void LaunchController::logLaunchSummary(const LibraryGame& game, const ResolvedLaunch& resolved,
                                        const FixLayoutScan* fixLayout)
{
    logLine(QStringLiteral("Arachnel %1 · %2 (%3)")
                .arg(QCoreApplication::applicationVersion(), QSysInfo::prettyProductName(),
                     QSysInfo::currentCpuArchitecture()));
    if (m_protons && resolved.viaProton) {
        const QString protonId = m_settings->resolvedProtonId(game.protonId, *m_protons);
        const QString protonName = m_protons->activeVersionName(protonId);
        if (!protonName.isEmpty())
            logLine(QCoreApplication::translate("Core", "Proton: %1").arg(protonName));
        const QString compat = m_protons->compatDataPathForGame(game.id);
        if (!compat.isEmpty())
            logLine(QStringLiteral("STEAM_COMPAT_DATA_PATH: %1").arg(compat));
    }
    if (fixLayout) {
        const OnlineFixOverlayState of = detectOnlineFixOverlay(*fixLayout);
        logLine(QCoreApplication::translate("Core", "Online Fix: %1").arg(onlineFixStatusLabel(of)));
        if (of.present && !of.overlayDir.isEmpty())
            logLine(QCoreApplication::translate("Core", "Online Fix dir: %1").arg(of.overlayDir));
        if (m_steamless) {
            const QVariantMap steamless = SteamlessService::installInfo(game.installPath);
            logLine(QCoreApplication::translate("Core", "Steamless: %1")
                        .arg(steamless.value(QStringLiteral("steamlessLabel")).toString()));
        }
    }
    if (const QString appId = readSteamAppId(game.installPath); !appId.isEmpty())
        logLine(QStringLiteral("steam_appid.txt: %1").arg(appId));
    if (resolved.artituxApplied) {
        logLine(QCoreApplication::translate("Core", "Denuvo runtime: Artitux"));
    }
    logLine(QCoreApplication::translate("Core", "Program: %1").arg(resolved.program));
    logLine(QCoreApplication::translate("Core", "Working dir: %1").arg(resolved.workingDirectory));
    logLine(QCoreApplication::translate("Core", "Args: %1")
                .arg(resolved.arguments.join(QLatin1Char(' '))));
    for (const QString& line : launchEnvironmentSummary(resolved))
        logLine(line);
}

void LaunchController::startResolvedLaunch(const LibraryGame& gameCopy, ResolvedLaunch& resolved,
                                           bool watchOnlineFix,
                                           const WineErrorWatchHints& watchHints)
{
    QString error;
    if (m_protons && resolved.viaProton && detectUnsteamOverlay(gameCopy.installPath).enabled) {
        // The shim is a long-running Wine process in the SAME prefix, started
        // before the game. `waitforexitandrun` waits for every Wine process in the
        // prefix to exit before starting - it would wait on the shim forever. Keep
        // the plain `run` verb for these launches (they lose protonfixes).
        const int verbAt = resolved.arguments.indexOf(QStringLiteral("waitforexitandrun"));
        if (verbAt >= 0) {
            resolved.arguments[verbAt] = QStringLiteral("run");
            logLine(QStringLiteral("Unsteam shim in use: Proton verb 'run' (no protonfixes)"));
        }
        startSteamShim(m_protons->compatDataPathForGame(gameCopy.id), resolved);
    }

#ifdef Q_OS_WIN
    // Capture before starting the game. Online Fix may change the entry
    // before markRunning, and its short startup watch ends before most exits.
    m_steamCleanup = {};
    m_steamCleanup.original = watchOnlineFix ? registeredSteamPid() : 0;
#endif
    qint64 processId = 0;
    m_ucLogStartedAt = QDateTime::currentDateTime();
    m_ucCompatDataPath = resolved.viaProton
        ? resolved.environment.value(QStringLiteral("STEAM_COMPAT_DATA_PATH")) : QString();
    if (!ProcessLauncher::launch(resolved, &error, &processId, launchLogFilePath())) {
        stopSteamShim();
        logLine(QCoreApplication::translate("Core", "Failed to start process: %1")
                    .arg(error.isEmpty()
                             ? QCoreApplication::translate("Core", "unknown error")
                             : error));
        if (m_hooks.notice) {
            m_hooks.notice(error.isEmpty()
                               ? QCoreApplication::translate("Core", "Failed to launch game")
                               : error);
        }
        return;
    }
    if (processId > 0)
        markRunning(gameCopy, processId, watchOnlineFix, watchHints);
#ifdef Q_OS_WIN
    else {
        m_launchPending = true;
        ProcessLauncher::awaitDetachedGame(resolved.program, this, 10000,
                                          [this, gameCopy, watchOnlineFix, watchHints](qint64 pid) {
            m_launchPending = false;
            if (pid) markRunning(gameCopy, pid, watchOnlineFix, watchHints);
            else {
                const QString msg = tr("Launch requested, but the game process was not found.");
                logLine(msg);
                const auto diagnostics = ucSessionDiagnostics(&gameCopy, m_ucLogStartedAt,
                    m_ucCompatDataPath);
                for (const auto& message : diagnostics.messages)
                    logLine(message);
                if (m_hooks.notice) m_hooks.notice(msg);
            }
        });
    }
#endif
}

void LaunchController::startSteamShim(const QString& compatDataPath,
                                      const ResolvedLaunch& resolved)
{
    stopSteamShim();
    // A stub from a session that ended badly would keep the prefix alive and keep Steam
    // reporting the game as running, so clear any out before starting a new one.
    if (const int stray = stopStraySteamShims(); stray > 0) {
        logLine(QCoreApplication::translate("Core", "Unsteam: stopped %1 leftover steam.exe stub(s)")
                    .arg(stray));
    }
    if (compatDataPath.isEmpty() || resolved.protonProgram.isEmpty())
        return;

    const QString windowsPath = ensureSteamShimInPrefix(compatDataPath);
    if (windowsPath.isEmpty()) {
        logLine(QCoreApplication::translate(
            "Core", "Unsteam: steam.exe stub is missing, Steam detection will fail"));
        return;
    }

    // Same Proton and same prefix as the game, so both share one wineserver and the stub
    // is visible to the emulator. It is a separate session on purpose: wrapping the game
    // in a batch file would mean rewriting the whole launch command.
    m_steamShim = new QProcess(this);
    m_steamShim->setProgram(resolved.protonProgram);
    m_steamShim->setArguments({QStringLiteral("run"), windowsPath});
    m_steamShim->setProcessEnvironment(resolved.environment);
    m_steamShim->setStandardOutputFile(QProcess::nullDevice());
    m_steamShim->setStandardErrorFile(QProcess::nullDevice());
    m_steamShim->start();
    if (!m_steamShim->waitForStarted(10000)) {
        logLine(QCoreApplication::translate("Core", "Unsteam: could not start the steam.exe stub"));
        stopSteamShim();
        return;
    }
    logLine(QCoreApplication::translate(
        "Core", "Unsteam: steam.exe stub running so the game can find Steam"));
}

void LaunchController::stopSteamShim()
{
    if (!m_steamShim)
        return;
    // Hand the process off instead of waiting on it: this runs on every game exit,
    // on the GUI thread, and waitForFinished() could freeze the UI for 3s. Terminate
    // now, free it when it exits, kill it if it is still around in 3s.
    QProcess* shim = m_steamShim;
    m_steamShim = nullptr;
    if (shim->state() == QProcess::NotRunning) {
        shim->deleteLater();
        return;
    }
    connect(shim, &QProcess::finished, shim, &QObject::deleteLater);
    shim->terminate();
    QTimer::singleShot(3000, shim, [shim]() {
        if (shim->state() != QProcess::NotRunning)
            shim->kill();
    });
}

void LaunchController::stopRunningGame()
{
    if (!gameRunning())
        return;
    arachnel::logBreadcrumb(QStringLiteral("stop"), m_gameId);
    m_userStopped = true;
    m_watchingOnlineFix = false;
    terminateTrackedLaunch();
    int exitCode = -1;
    ProcessTracker::isProcessRunning(m_processId, &exitCode);
    clearRunning(false, true, exitCode);
}

} // namespace arachnel::core
