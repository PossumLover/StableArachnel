#include "launch_controller.h"

#include "crash_log.h"
#include "file_utils.h"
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
#include <QStandardPaths>
#include <QStringView>
#include <QSysInfo>
#include <QTimer>
#include <QVariantMap>

#include <algorithm>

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
    if (exitCode < 0)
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

QString findNewestNamedFile(const QString& root, const QStringList& names)
{
    if (root.isEmpty() || !QFileInfo::exists(root))
        return {};
    QString bestPath;
    QDateTime bestTime;
    QDirIterator it(root, names, QDir::Files, QDirIterator::Subdirectories);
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

QString onlineFixStatusLabel(const OnlineFixOverlayState& state)
{
    if (!state.present)
        return QCoreApplication::translate("Core", "not installed");
    return state.enabled ? QCoreApplication::translate("Core", "enabled")
                         : QCoreApplication::translate("Core", "disabled");
}
} // namespace

LaunchController::LaunchController(LibraryModel* library, SettingsStore* settings,
                                   PluginHost* plugins, ProtonManager* protons,
                                   SteamlessService* steamless, Hooks hooks, QObject* parent)
    : QObject(parent), m_library(library), m_settings(settings), m_plugins(plugins),
      m_protons(protons), m_steamless(steamless), m_hooks(std::move(hooks)),
      m_timer(new QTimer(this))
{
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
    emit runningGameChanged();
    processId > 0 ? m_timer->start() : m_timer->stop();
}

void LaunchController::terminateTrackedLaunch()
{
    if (m_processId > 0) {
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

    QString combinedLog = m_launchLogLines.join(QLatin1Char('\n'));
    const QString capturePath = launchLogFilePath();
    if (!capturePath.isEmpty() && QFileInfo::exists(capturePath)) {
        QFile file(capturePath);
        if (file.open(QIODevice::ReadOnly | QIODevice::Text))
            combinedLog += QString::fromUtf8(file.readAll());
    }

    const bool userStopped = m_userStopped;
    const bool crashed = exitCodeLooksLikeCrash(exitCode) || textLooksLikeGameCrash(combinedLog);
    // Exit 0 only counts as a user close after the game exe actually came up.
    // SteamAPI_Init failure is also 0, with no window - that's a failed start.
    const bool cleanQuit = !crashed
        && (userStopped || (exitCodeLooksLikeCleanQuit(exitCode) && m_sawGameExecutable));

    logLine(QCoreApplication::translate("Core", "Game process exited (code %1)")
                .arg(formatProcessExitCode(exitCode)));
    if (cleanQuit)
        logLine(QCoreApplication::translate("Core", "Stopped by the user"));

    const QString endedId = m_gameId;
    const qint64 elapsedMs = m_sessionClock.isValid() ? m_sessionClock.elapsed() : 0;
    m_lastSessionGameId = endedId;
    m_lastSessionElapsedMs = elapsedMs;
    if (elapsedMs > 0) {
        logLine(QCoreApplication::translate("Core", "Session lasted %1 s")
                    .arg(QString::number(elapsedMs / 1000.0, 'f', 1)));
    }
    if (!cleanQuit && elapsedMs >= 0 && elapsedMs < 20000) {
        logLine(QCoreApplication::translate(
            "Core",
            "Exited quickly. If game output is empty, check Player.log in the diagnostics below."));
    }
    const bool earlyOfExit = allowOnlineFixFallback && m_watchingOnlineFix
        && !m_onlineFixFallbackUsed && elapsedMs >= 0 && elapsedMs < kOnlineFixEarlyExitMs
        && !cleanQuit;
    checkpointPlaytime(elapsedMs, true, discardPlaytime || earlyOfExit || !m_sawGameExecutable
                       || (!cleanQuit && elapsedMs < 20000));
    stopSteamShim();
    const qint64 endedPid = m_processId;
    m_gameId.clear();
    m_gameTitle.clear();
    m_gameCoverUrl.clear();
    m_processId = 0;
    m_launchStartedAt = {};
    m_sessionClock.invalidate();
    m_watchingOnlineFix = false;
    m_onlineFixWatchUntil = {};
    m_watchHints = {};
    m_sawGameExecutable = false;
    m_userStopped = false;
    m_timer->setInterval(kPollIntervalMs);
    m_timer->stop();
    ProcessTracker::release(endedPid);
    emit runningGameChanged();
    emit launchSessionEnded(endedId, elapsedMs,
                            suppressQuickExitLog || earlyOfExit || cleanQuit);
    if (earlyOfExit) {
        QTimer::singleShot(0, this, [this, endedId]() {
            handleOnlineFixLaunchFailure(
                endedId,
                QCoreApplication::translate("Core", "Online Fix quit right after launch"));
        });
    } else if (!cleanQuit && elapsedMs >= 0 && elapsedMs < kOnlineFixEarlyExitMs && m_library) {
        const LibraryGame* game = m_library->gameById(endedId);
        if (game && !game->installPath.isEmpty()) {
            const OnlineFixOverlayState overlay = detectOnlineFixOverlay(game->installPath);
            if (overlay.present && !overlay.enabled && m_hooks.notice) {
                m_hooks.notice(QCoreApplication::translate(
                    "Core",
                    "Online Fix is off, and the game quit right after start. "
                    "Turn it back on in game settings."));
            }
        }
    }
}

void LaunchController::handleOnlineFixSelfProtection(const QString& gameId)
{
    if (gameId.isEmpty() || !m_library)
        return;
    const LibraryGame* game = m_library->gameById(gameId);
    if (!game || game->installPath.isEmpty())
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
    if (!m_gameId.isEmpty() && m_gameId == gameId) {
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
    if (game && !game->installPath.isEmpty()) {
        const OnlineFixOverlayState of = detectOnlineFixOverlay(game->installPath);
        parts.append(QCoreApplication::translate("Core", "Online Fix: %1")
                         .arg(onlineFixStatusLabel(of)));
        if (m_steamless) {
            const QVariantMap steamless = SteamlessService::installInfo(game->installPath);
            parts.append(QCoreApplication::translate("Core", "Steamless: %1")
                             .arg(steamless.value(QStringLiteral("steamlessLabel")).toString()));
        }
    }

#if defined(Q_OS_LINUX)
    if (m_protons && m_settings) {
        const QString protonId =
            game ? m_settings->resolvedProtonId(game->protonId, *m_protons) : QString();
        const QString protonName = m_protons->activeVersionName(protonId);
        if (!protonName.isEmpty())
            parts.append(protonName);
        const QString compat = m_protons->compatDataPathForGame(gameId);
        const QString playerLog = findNewestNamedFile(
            compat, {QStringLiteral("Player.log"), QStringLiteral("output_log.txt")});
        if (!playerLog.isEmpty()) {
            const QString sample = readFileTailUtf8(playerLog, kPlayerLogMaxBytes);
            if (sample.contains(QLatin1String("Crash!!!"), Qt::CaseInsensitive)
                || sample.contains(QLatin1String("Fatal error"), Qt::CaseInsensitive)) {
                parts.append(QCoreApplication::translate("Core", "Player.log has a crash"));
            } else {
                parts.append(QCoreApplication::translate("Core", "Player.log found"));
            }
        }
    }
#endif

    return parts.join(QStringLiteral(" · "));
}

QString LaunchController::launchLogText(const QString& gameId) const
{
    QString text;
    if (!gameId.isEmpty() && gameId == m_logGameId)
        text = m_launchLogLines.join(QLatin1Char('\n'));
    else if (gameId.isEmpty())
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

    const LibraryGame* game = (!gameId.isEmpty() && m_library) ? m_library->gameById(gameId) : nullptr;
    QStringList extras;
    extras.append(QCoreApplication::translate("Core", "--- Diagnostics ---"));
    extras.append(QStringLiteral("Arachnel %1").arg(QCoreApplication::applicationVersion()));
    extras.append(QStringLiteral("Qt %1").arg(QString::fromLatin1(qVersion())));
    extras.append(QStringLiteral("OS: %1 (%2)")
                      .arg(QSysInfo::prettyProductName(), QSysInfo::currentCpuArchitecture()));
    extras.append(QStringLiteral("Time: %1")
                      .arg(QDateTime::currentDateTime().toString(Qt::ISODate)));
    if (game) {
        extras.append(QCoreApplication::translate("Core", "Game: %1 (%2)")
                          .arg(game->title, game->id));
        extras.append(QCoreApplication::translate("Core", "Source: %1").arg(game->sourceId));
        extras.append(QCoreApplication::translate("Core", "Install path: %1")
                          .arg(game->installPath));
        if (!game->executableOverride.isEmpty()) {
            extras.append(QCoreApplication::translate("Core", "Executable override: %1")
                              .arg(game->executableOverride));
        }
        const OnlineFixOverlayState of = detectOnlineFixOverlay(game->installPath);
        extras.append(QCoreApplication::translate("Core", "Online Fix: %1")
                          .arg(onlineFixStatusLabel(of)));
        if (of.present && !of.overlayDir.isEmpty()) {
            extras.append(QCoreApplication::translate("Core", "Online Fix dir: %1")
                              .arg(of.overlayDir));
        }
        if (m_steamless) {
            const QVariantMap steamless = SteamlessService::installInfo(game->installPath);
            extras.append(QCoreApplication::translate("Core", "Steamless: %1")
                              .arg(steamless.value(QStringLiteral("steamlessLabel")).toString()));
        }
        const QString appId = readSteamAppId(game->installPath);
        if (!appId.isEmpty())
            extras.append(QStringLiteral("steam_appid.txt: %1").arg(appId));
    }

#if defined(Q_OS_LINUX)
    if (m_protons) {
        const QString protonId =
            (game && m_settings) ? m_settings->resolvedProtonId(game->protonId, *m_protons)
                                 : QString();
        const QString protonName = m_protons->activeVersionName(protonId);
        if (!protonName.isEmpty())
            extras.append(QCoreApplication::translate("Core", "Proton: %1").arg(protonName));
        const QString compat = m_protons->compatDataPathForGame(gameId);
        if (!compat.isEmpty()) {
            extras.append(QStringLiteral("STEAM_COMPAT_DATA_PATH: %1").arg(compat));
            const QString playerLog = findNewestNamedFile(
                compat, {QStringLiteral("Player.log"), QStringLiteral("output_log.txt")});
            if (!playerLog.isEmpty()) {
                const QString raw = readFileTailUtf8(playerLog, kPlayerLogMaxBytes);
                const QString snippet = smartLogTail(raw.trimmed());
                extras.append(QCoreApplication::translate("Core", "--- Player.log (%1) ---")
                                  .arg(playerLog));
                if (!snippet.isEmpty())
                    extras.append(snippet);
            } else {
                extras.append(QCoreApplication::translate(
                    "Core", "Player.log: not found under Proton prefix yet"));
            }
        }
    }
#else
    if (game && !game->installPath.isEmpty()) {
        const QString playerLog = findNewestNamedFile(
            game->installPath, {QStringLiteral("Player.log"), QStringLiteral("output_log.txt")});
        if (!playerLog.isEmpty()) {
            const QString raw = readFileTailUtf8(playerLog, kPlayerLogMaxBytes);
            const QString snippet = smartLogTail(raw.trimmed());
            extras.append(QCoreApplication::translate("Core", "--- Player.log (%1) ---")
                              .arg(playerLog));
            if (!snippet.isEmpty())
                extras.append(snippet);
        }
    }
#endif

    if (!text.isEmpty())
        text += QLatin1String("\n\n");
    text += extras.join(QLatin1Char('\n'));

    if (text.trimmed().isEmpty())
        text = QCoreApplication::translate("Core", "No launch has been attempted for this game yet.");
    return text;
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

    if (relatedGameExecutableAlive(m_processId, m_watchHints))
        m_sawGameExecutable = true;
    if (m_sawGameExecutable && m_sessionClock.isValid())
        checkpointPlaytime(m_sessionClock.elapsed(), false, false);

    // The dialog blocks the game rather than killing it, so no exit-based check
    // ever fires - the user just sees an error box. WINEDEBUG=+msgbox puts its
    // text in the launch log; look for it there.
    if (!m_selfProtectionHandled && m_launchStartedAt.isValid()
        && m_launchStartedAt.msecsTo(QDateTime::currentDateTime()) <= kSelfProtectionScanMs) {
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
            if (fresh.contains("Self-protection failed")) {
                m_selfProtectionHandled = true;
                const QString gameId = m_gameId;
                QTimer::singleShot(0, this, [this, gameId]() {
                    handleOnlineFixSelfProtection(gameId);
                });
                return;
            }
        }
        // Windows captures no game output, so look for the box itself.
        if (onlineFixSelfProtectionVisible(m_processId, m_watchHints)) {
            m_selfProtectionHandled = true;
            const QString gameId = m_gameId;
            QTimer::singleShot(0, this, [this, gameId]() { handleOnlineFixSelfProtection(gameId); });
            return;
        }
    }

    if (m_watchingOnlineFix && !m_onlineFixFallbackUsed && m_onlineFixWatchUntil.isValid()
        && QDateTime::currentDateTime() <= m_onlineFixWatchUntil) {
        if (wineErrorDialogVisible(m_processId, m_watchHints)) {
            int dialogExit = -1;
            const bool parentAlive = ProcessTracker::isProcessRunning(m_processId, &dialogExit);
            const bool gameAlive = relatedGameExecutableAlive(m_processId, m_watchHints);
            if (!parentAlive && !gameAlive) {
                const QString gameId = m_gameId;
                handleOnlineFixLaunchFailure(
                    gameId,
                    QCoreApplication::translate("Core", "Online Fix showed an error dialog"));
                return;
            }
        }

        // Proton often reparents the game off the launch pid. If the exe vanishes
        // with a crash in the log, fall back. A clean close waits for the wrapper.
        if (m_sawGameExecutable && !relatedGameExecutableAlive(m_processId, m_watchHints)) {
            int exitCode = -1;
            const bool wrapperAlive = ProcessTracker::isProcessRunning(m_processId, &exitCode);
            QString combinedLog = m_launchLogLines.join(QLatin1Char('\n'));
            const QString capturePath = launchLogFilePath();
            if (!capturePath.isEmpty() && QFileInfo::exists(capturePath)) {
                QFile file(capturePath);
                if (file.open(QIODevice::ReadOnly | QIODevice::Text))
                    combinedLog += QString::fromUtf8(file.readAll());
            }
            const bool crashed = exitCodeLooksLikeCrash(exitCode)
                || textLooksLikeGameCrash(combinedLog);
            if (!wrapperAlive) {
                QTimer::singleShot(0, this, [this, exitCode]() { clearRunning(true, false, exitCode); });
                return;
            }
            if (crashed) {
                const QString gameId = m_gameId;
                handleOnlineFixLaunchFailure(
                    gameId,
                    QCoreApplication::translate("Core", "Online Fix quit right after launch"));
                return;
            }
        }
    }

    if (m_watchingOnlineFix && m_onlineFixWatchUntil.isValid()
        && QDateTime::currentDateTime() > m_onlineFixWatchUntil) {
        m_watchingOnlineFix = false;
        m_timer->setInterval(kPollIntervalMs);
    }

    int exitCode = -1;
    if (!ProcessTracker::isProcessRunning(m_processId, &exitCode)) {
        if (relatedGameExecutableAlive(m_processId, m_watchHints))
            return;
        QTimer::singleShot(0, this, [this, exitCode]() { clearRunning(true, false, exitCode); });
    }
}

QVector<GameLaunchOption> LaunchController::availableLaunchOptions(const QString& gameId) const
{
    const LibraryGame* game = m_library ? m_library->gameById(gameId) : nullptr;
    if (!game || game->installPath.isEmpty())
        return {};

    if (m_plugins) {
        if (ISourcePlugin* plugin = m_plugins->plugin(game->sourceId)) {
            const auto opts = plugin->launchOptions(*game);
            if (!opts.isEmpty())
                return opts;
        }
    }

    if (!game->launchOptions.isEmpty())
        return game->launchOptions;

    const QString markerPath = game->installPath + QStringLiteral("/.arachnel-steamidra");
    if (QFileInfo::exists(markerPath)) {
        QFile f(markerPath);
        if (f.open(QIODevice::ReadOnly)) {
            const QJsonObject rootObj = QJsonDocument::fromJson(f.readAll()).object();
            const QJsonArray arr = rootObj.value(QStringLiteral("launchOptions")).toArray();
            QVector<GameLaunchOption> markerOpts;
            for (const auto& v : arr) {
                if (!v.isObject())
                    continue;
                const QJsonObject o = v.toObject();
                GameLaunchOption opt;
                opt.id = o.value(QStringLiteral("id")).toString();
                opt.title = o.value(QStringLiteral("title")).toString();
                opt.executable = o.value(QStringLiteral("path")).toString();
                if (opt.executable.isEmpty())
                    opt.executable = o.value(QStringLiteral("executable")).toString();
                opt.workingDirectory = o.value(QStringLiteral("workingDirectory")).toString();
                for (const auto& a : o.value(QStringLiteral("arguments")).toArray())
                    opt.arguments.append(a.toString());
                opt.type = o.value(QStringLiteral("type")).toString();
                opt.isDefault = o.value(QStringLiteral("isDefault")).toBool(false);
                if (!opt.executable.isEmpty() && QFileInfo::exists(opt.executable))
                    markerOpts.append(opt);
            }
            if (!markerOpts.isEmpty())
                return markerOpts;
        }
    }

    return {};
}

void LaunchController::setGameSelectedLaunchOption(const QString& gameId, const QString& optionId)
{
    if (m_hooks.setSelectedLaunchOption)
        m_hooks.setSelectedLaunchOption(gameId, optionId);
}

void LaunchController::launchGame(const QString& gameId, const QString& optionId)
{
    const LibraryGame* game = m_library->gameById(gameId);
    if (!game || game->installPath.isEmpty()) {
        if (m_hooks.notice)
            m_hooks.notice(QCoreApplication::translate("Core", "Game is not installed yet"));
        return;
    }
    if (m_launchPending || (gameRunning() && m_gameId == gameId))
        return;

    // When no optionId is passed and no preferred launch option is saved, ask user if multiple options exist
    if (optionId.isEmpty() && game->selectedLaunchOptionId.isEmpty()) {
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
    if (!fromOfFallback)
        m_onlineFixFallbackUsed = false;

    m_logGameId = gameId;
    if (!fromOfFallback)
        m_launchLogLines.clear();
    logLine(QCoreApplication::translate("Core", "Launching %1 (%2)").arg(game->title, gameId));
    logLine(QCoreApplication::translate("Core", "Install path: %1").arg(game->installPath));
    logLine(QCoreApplication::translate("Core", "Source: %1").arg(game->sourceId));

    LibraryGame gameCopyBase = *game;
    if (!optionId.isEmpty())
        gameCopyBase.selectedLaunchOptionId = optionId;
    m_launchPending = true;
    QTimer::singleShot(0, this, [this, gameId, gameCopyBase]() {
        if (m_library->gameById(gameId) == nullptr) {
            m_launchPending = false;
            return;
        }
        LibraryGame gameCopy = gameCopyBase;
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
        auto resume = [this, gameCopy](bool ready) {
            m_launchPending = false;
            const auto* current = m_library->gameById(gameCopy.id);
            if (ready && current && current->installPath == gameCopy.installPath
                && QFileInfo::exists(current->installPath))
                launchAfterRuntime(gameCopy);
        };
        if (m_hooks.ensureRuntime) m_hooks.ensureRuntime(gameCopy, std::move(resume));
        else resume(true);
    });
}

void LaunchController::launchAfterRuntime(const LibraryGame& gameCopy)
{
    // Default Play pipeline: Steamless (SteamStub) then Online Fix env.
    if (m_steamless) {
        QString steamlessError;
        const int stripped = m_steamless->ensureUnpacked(gameCopy.installPath, &steamlessError);
        if (stripped > 0) {
            logLine(QCoreApplication::translate(
                        "Core", "Steamless removed SteamStub from %1 file(s)")
                        .arg(stripped));
        } else if (stripped < 0) {
            logLine(QCoreApplication::translate("Core", "Steamless: %1")
                        .arg(steamlessError.isEmpty()
                                 ? QCoreApplication::translate("Core", "unknown error")
                                 : steamlessError));
            if (m_hooks.notice) {
                m_hooks.notice(QCoreApplication::translate(
                                   "Core", "Steamless failed: %1")
                                   .arg(steamlessError.isEmpty()
                                            ? QCoreApplication::translate("Core", "unknown error")
                                            : steamlessError));
            }
            // Still try to launch - games without a live stub may boot anyway.
        }
    }

    LaunchInfo info;
    if (ISourcePlugin* plugin = m_plugins->plugin(gameCopy.sourceId)) {
        // Keep SteamFix.ini / stplug lua in sync with library toggles (toggle alone can race).
        QStringList enabledDlc;
        enabledDlc.reserve(gameCopy.components.size());
        for (const InstalledComponent& component : gameCopy.components) {
            if (component.installed && component.enabled)
                enabledDlc.append(component.id);
        }
        if (!plugin->applySelectedDlc(gameCopy, enabledDlc) && m_hooks.notice) {
            m_hooks.notice(QCoreApplication::translate("Core", "Couldn't update DLC unlocks."));
        }
        info = plugin->launchInfo(gameCopy);
    }
    if (!gameCopy.selectedLaunchOptionId.isEmpty() && (info.executable.isEmpty() || !QFileInfo::exists(info.executable))) {
        const auto opts = availableLaunchOptions(gameCopy.id);
        for (const auto& opt : opts) {
            if (opt.id == gameCopy.selectedLaunchOptionId && !opt.executable.isEmpty()
                && QFileInfo::exists(opt.executable)) {
                info.executable = opt.executable;
                info.workingDirectory = opt.workingDirectory.isEmpty()
                                            ? QFileInfo(opt.executable).absolutePath()
                                            : opt.workingDirectory;
                info.arguments = opt.arguments;
                break;
            }
        }
    }
    if (info.executable.isEmpty() && gameCopy.executableOverride.isEmpty())
        info.executable = findGameExecutableInTree(gameCopy.installPath);

    // Refuse steam://rungameid - that needs a Store license. Depot installs
    // must run the local exe (Proton / Windows), never Steam as the game host.
    const bool steamUriLaunch = std::any_of(
        info.arguments.cbegin(), info.arguments.cend(), [](const QString& arg) {
            return arg.startsWith(QStringLiteral("steam://rungameid/"), Qt::CaseInsensitive);
        });
    if (steamUriLaunch) {
        const QString reason = QCoreApplication::translate(
            "Core",
            "Game files are missing or incomplete - reinstall from the catalog. "
            "Steam Store launch is not used.");
        logLine(reason);
        if (m_hooks.notice)
            m_hooks.notice(reason);
        return;
    }

    // Apply installscript.vdf registry entries for Ubisoft, EA, and Steam titles before launch.
    if (!gameCopy.installPath.isEmpty()) {
        QString protonPrefix;
#if defined(Q_OS_LINUX)
        // Proton keeps the Wine prefix (system.reg) in compatdata/<id>/pfx, not in the
        // compatdata folder itself.
        if (m_protons)
            protonPrefix = m_protons->compatDataPathForGame(gameCopy.id) + QStringLiteral("/pfx");
#endif
        applyInstallScriptForGame(gameCopy.installPath, protonPrefix);
    }

    if (isUbisoftGame(gameCopy.installPath)) {
        if (!info.arguments.contains(QStringLiteral("-uplay_steam_mode")))
            info.arguments.append(QStringLiteral("-uplay_steam_mode"));
        logLine(QCoreApplication::translate("Core", "Ubisoft game detected - applied launcher-less Steam mode"));
    }

    FixLayoutScan fixLayout = scanFixLayout(gameCopy.installPath);
    const OnlineFixOverlayState overlayBefore = detectOnlineFixOverlay(fixLayout);
    const bool watchOnlineFix = overlayBefore.enabled && !m_onlineFixFallbackUsed;
    WineErrorWatchHints watchHints;
    watchHints.installPath = gameCopy.installPath;
    {
        const QString exePath = chooseLaunchExecutable(info, gameCopy);
        watchHints.executablePath = exePath;
        watchHints.executableName = QFileInfo(exePath).fileName();
    }
    watchHints.fakeSteamAppId = QStringLiteral("480");
    {
        const QString ov =
            overlayBefore.overlayDir.isEmpty() ? gameCopy.installPath : overlayBefore.overlayDir;
        const QString onlineFixIni = QDir(ov).filePath(QStringLiteral("OnlineFix.ini"));
        const QString steamFixIni = QDir(ov).filePath(QStringLiteral("SteamFix.ini"));
        auto readFake = [](const QString& path) -> QString {
            QFile f(path);
            if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
                return {};
            const QString text = QString::fromUtf8(f.readAll());
            for (const QString& line : text.split(QLatin1Char('\n'))) {
                const QString t = line.trimmed();
                if (t.startsWith(QLatin1String("FakeAppId="), Qt::CaseInsensitive))
                    return t.section(QLatin1Char('='), 1).trimmed();
            }
            return {};
        };
        if (QFileInfo::exists(onlineFixIni)) {
            const QString id = readFake(onlineFixIni);
            if (!id.isEmpty())
                watchHints.fakeSteamAppId = id;
        } else if (QFileInfo::exists(steamFixIni)) {
            const QString id = readFake(steamFixIni);
            if (!id.isEmpty())
                watchHints.fakeSteamAppId = id;
        }
    }
    {
        // Put the fix next to the executable before anything reads it, or the loader
        // is never found and the layer does nothing while reporting itself enabled.
        bool layoutChanged = false;
        if (const int placed = overlayBefore.present
                ? healOnlineFixLayoutForExecutable(fixLayout,
                                                   watchHints.executablePath)
                : 0;
            placed > 0) {
            layoutChanged = true;
            logLine(QCoreApplication::translate(
                        "Core", "Online Fix: placed %1 file(s) next to the game executable")
                        .arg(placed));
        }

        // steamidra embeds online-fix.me's generic x64 kit without the winmm.dll that
        // loads it (its harvest never collects the loader), so OnlineFix64.dll sits there
        // inert: the game talks to real Steam as Spacewar and either refuses the id
        // (Valheim) or hangs in its networking (Invokyr). Online Fix cannot work like
        // this, so switch to SteamFix now, the same way an error-4 refusal does.
        {
            if (onlineFixMissingLoader(fixLayout, watchHints.executablePath) && steamFixKitAvailable()) {
                QString summary;
                QString error;
                if (convertOnlineFixToSteamFix(gameCopy.id, fixLayout,
                                               watchHints.executablePath,
                                               realSteamAppId(gameCopy), &summary, &error)) {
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
        }

        if (layoutChanged)
            fixLayout = scanFixLayout(gameCopy.installPath);
        applyOnlineFixLaunchInfo(fixLayout, &info, realSteamAppId(gameCopy),
                                 watchHints.executablePath);
#if defined(Q_OS_LINUX)
        if (const QString id = info.environmentExtras.value(QStringLiteral("SteamGameId"));
            !id.isEmpty())
            watchHints.fakeSteamAppId = id;
#endif
    }

    {
        const OnlineFixOverlayState overlay = detectOnlineFixOverlay(fixLayout);
#if defined(Q_OS_LINUX)
        if (overlay.enabled)
            logLine(QCoreApplication::translate("Core", "Online Fix overlay detected"));
#endif

        // FreeTP SteamFix needs the Steam client for SpaceWar/overlay IPC.
        // OF.me (OnlineFix.ini) does not - starting Steam next to it often trips
        // Self-protection (error 4) under Proton.
        const QString ov = overlay.overlayDir.isEmpty() ? gameCopy.installPath : overlay.overlayDir;
        bool steamFix = QDir(ov).exists(QStringLiteral("SteamFix.ini"))
                        || QDir(ov).exists(QStringLiteral("SteamFix64.dll"))
                        || QDir(ov).exists(QStringLiteral("SteamFix32.dll"));
#if defined(Q_OS_LINUX)
        // A SteamFix layer beside the executable can belong to a different fix
        // than the one found in the initial install scan.
        const auto appId = info.environmentExtras.constFind(QStringLiteral("SteamAppId"));
        steamFix = steamFix || (appId != info.environmentExtras.constEnd()
                               && appId.value().isNull());
#endif
        if (overlay.enabled && steamFix && !isSteamClientRunning()) {
            tryStartSteamClient();
            if (m_hooks.notice) {
                m_hooks.notice(QCoreApplication::translate(
                    "Core",
                    "Steam is not running - Online Fix needs it for SpaceWar/overlay. Starting Steam…"));
            }
        }
    }
    {
        if (!watchHints.executablePath.isEmpty()) {
            const QString provisionSummary = ensureSteamApiDllForExecutable(
                gameCopy.installPath, watchHints.executablePath);
            if (!provisionSummary.isEmpty())
                logLine(provisionSummary);
        }
    }
    {
        const QVector<GameLaunchOption> launchOpts = availableLaunchOptions(gameCopy.id);
        const VrGameDetection vrDetection =
            detectVrGame(gameCopy.installPath, info.executable, gameCopy.genres, gameCopy.title,
                         launchOpts, gameCopy.selectedLaunchOptionId,
                         info.arguments + parseLaunchOptions(gameCopy.launchArgs).arguments);
        if (vrDetection.isCurrentLaunchVr) {
            logLine(QCoreApplication::translate("Core", "VR launch mode active (runtime: %1, engine: %2)")
                        .arg(vrRuntimeName(vrDetection.runtime),
                             vrDetection.isUnreal ? QStringLiteral("Unreal Engine")
                                                  : (vrDetection.isUnity ? QStringLiteral("Unity")
                                                                         : QStringLiteral("Standard"))));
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

            const bool hasVrArg =
                gameCopy.launchArgs.contains(QStringLiteral("-vr"), Qt::CaseInsensitive)
                || gameCopy.launchArgs.contains(QStringLiteral("-vrmode"), Qt::CaseInsensitive)
                || info.arguments.contains(QStringLiteral("-vr"), Qt::CaseInsensitive)
                || info.arguments.contains(QStringLiteral("-vrmode"), Qt::CaseInsensitive);

            if (!hasVrArg && !vrDetection.suggestedArgs.isEmpty()) {
                info.arguments += vrDetection.suggestedArgs;
                logLine(QCoreApplication::translate("Core", "Applied VR launch arguments: %1")
                            .arg(vrDetection.suggestedArgs.join(QLatin1Char(' '))));
            }
        } else if (vrDetection.vrMode == VrMode::VrOptional) {
            logLine(QCoreApplication::translate("Core", "Hybrid VR/Desktop game detected - launching in 2D Desktop mode"));
        }
    }
    ResolvedLaunch resolved = resolveLaunch(info, gameCopy, *m_settings, m_protons);
    if (resolved.program.isEmpty()) {
        const QString notFound =
            QCoreApplication::translate("Core", "Executable not found for %1")
                .arg(gameCopy.title);
#if defined(Q_OS_LINUX)
        logLine(QCoreApplication::translate(
            "Core",
            "Could not resolve a launch command (missing Proton or game executable)."));
#else
        logLine(notFound);
#endif
        if (m_hooks.notice)
            m_hooks.notice(notFound);
        return;
    }
    logLine(QStringLiteral("Arachnel %1 · %2 (%3)")
                .arg(QCoreApplication::applicationVersion(), QSysInfo::prettyProductName(),
                     QSysInfo::currentCpuArchitecture()));
    if (m_protons && resolved.viaProton) {
        const QString protonId = m_settings->resolvedProtonId(gameCopy.protonId, *m_protons);
        const QString protonName = m_protons->activeVersionName(protonId);
        if (!protonName.isEmpty())
            logLine(QCoreApplication::translate("Core", "Proton: %1").arg(protonName));
        const QString compat = m_protons->compatDataPathForGame(gameCopy.id);
        if (!compat.isEmpty())
            logLine(QStringLiteral("STEAM_COMPAT_DATA_PATH: %1").arg(compat));
    }
    {
        const OnlineFixOverlayState of = detectOnlineFixOverlay(fixLayout);
        logLine(QCoreApplication::translate("Core", "Online Fix: %1")
                    .arg(onlineFixStatusLabel(of)));
        if (of.present && !of.overlayDir.isEmpty())
            logLine(QCoreApplication::translate("Core", "Online Fix dir: %1")
                        .arg(of.overlayDir));
    }
    if (m_steamless) {
        const QVariantMap steamless = SteamlessService::installInfo(gameCopy.installPath);
        logLine(QCoreApplication::translate("Core", "Steamless: %1")
                    .arg(steamless.value(QStringLiteral("steamlessLabel")).toString()));
    }
    {
        const QString appId = readSteamAppId(gameCopy.installPath);
        if (!appId.isEmpty())
            logLine(QStringLiteral("steam_appid.txt: %1").arg(appId));
    }
    logLine(QCoreApplication::translate("Core", "Program: %1").arg(resolved.program));
    logLine(QCoreApplication::translate("Core", "Working dir: %1").arg(resolved.workingDirectory));
    logLine(QCoreApplication::translate("Core", "Args: %1")
                .arg(resolved.arguments.join(QLatin1Char(' '))));
    {
        const QString wineDll =
            resolved.environment.value(QStringLiteral("WINEDLLOVERRIDES"));
        if (!wineDll.isEmpty())
            logLine(QStringLiteral("WINEDLLOVERRIDES: %1").arg(wineDll));
        const QString preload = resolved.environment.value(QStringLiteral("LD_PRELOAD"));
        if (!preload.isEmpty())
            logLine(QStringLiteral("LD_PRELOAD: %1").arg(preload));
        const QString steamAppId = resolved.environment.value(QStringLiteral("SteamAppId"));
        const QString steamGameId = resolved.environment.value(QStringLiteral("SteamGameId"));
        if (resolved.unsetSteamAppId) {
            logLine(QStringLiteral("SteamAppId left unset for SteamFix"));
        } else if (!steamAppId.isEmpty() || !steamGameId.isEmpty()) {
            logLine(QStringLiteral("SteamAppId=%1 SteamGameId=%2")
                        .arg(steamAppId.isEmpty() ? QStringLiteral("-") : steamAppId,
                             steamGameId.isEmpty() ? QStringLiteral("-") : steamGameId));
        }
    }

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

    qint64 processId = 0;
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
    if (compatDataPath.isEmpty() || resolved.program.isEmpty())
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
    m_steamShim->setProgram(resolved.program);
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
