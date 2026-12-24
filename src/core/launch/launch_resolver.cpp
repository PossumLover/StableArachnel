#include "launch_resolver.h"

#include "file_utils.h"
#include "install_heuristics.h"
#include "proton_manager.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStandardPaths>

namespace arachnel::core {

QStringList splitLaunchArguments(const QString& text)
{
    QStringList result;
    QString current;
    bool inQuotes = false;
    bool tokenStarted = false;

    const QString trimmed = text.trimmed();
    for (int i = 0; i < trimmed.size(); ++i) {
        const QChar ch = trimmed.at(i);
        if (ch == QLatin1Char('"')) {
            tokenStarted = tokenStarted || inQuotes;
            inQuotes = !inQuotes;
            continue;
        }
        // Apostrophes are otherwise literal: only a standalone '' is an empty argument.
        if (!inQuotes && !tokenStarted && ch == QLatin1Char('\'')
            && i + 1 < trimmed.size() && trimmed.at(i + 1) == ch
            && (i + 2 == trimmed.size() || trimmed.at(i + 2) == QLatin1Char(' ')
                || trimmed.at(i + 2) == QLatin1Char('\t'))) {
            tokenStarted = true;
            ++i;
            continue;
        }
        if ((ch == QLatin1Char(' ') || ch == QLatin1Char('\t')) && !inQuotes) {
            if (tokenStarted) {
                result.append(current);
                current.clear();
                tokenStarted = false;
            }
            continue;
        }
        current.append(ch);
        tokenStarted = true;
    }

    if (tokenStarted)
        result.append(current);
    return result;
}

LaunchOptions parseLaunchOptions(const QString& text)
{
    LaunchOptions options;
    const QStringList tokens = splitLaunchArguments(text);
    const int commandIndex = tokens.indexOf(QStringLiteral("%command%"));

    // No %command%: every token is a game argument, exactly as before. Lifting VAR=value
    // out of a string that never asked for substitution would silently change the meaning
    // of launch options people already rely on.
    if (commandIndex < 0) {
        options.arguments = tokens;
        return options;
    }

    static const QRegularExpression assignment(QStringLiteral("^([A-Za-z_][A-Za-z0-9_]*)=(.*)$"),
                                               QRegularExpression::DotMatchesEverythingOption);

    int i = 0;
    for (; i < commandIndex; ++i) {
        const QRegularExpressionMatch match = assignment.match(tokens.at(i));
        if (!match.hasMatch())
            break;
        options.environment.insert(match.captured(1), match.captured(2));
    }

    // Anything still left before %command% is a wrapper command (mangohud, gamemoderun…).
    for (; i < commandIndex; ++i)
        options.wrapper.append(tokens.at(i));

    options.arguments = tokens.mid(commandIndex + 1);
    return options;
}

namespace {

bool shouldUseProton(const QString& executable)
{
#if !defined(Q_OS_LINUX)
    (void)executable;
    return false;
#else
    return executable.endsWith(QStringLiteral(".exe"), Qt::CaseInsensitive);
#endif
}

QProcessEnvironment buildProtonEnvironment(const QString& gameId, const QString& protonInstallDir,
                                           ProtonManager& manager)
{
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    // Host Steam / NixOS sessions often inject steam-runtime into LD_LIBRARY_PATH.
    // That breaks /usr/bin/env (ATTR_1.3) and unrelated host tools. Keep a clean
    // baseline; Proton and optional run.sh set up what they need themselves.
    env.remove(QStringLiteral("LD_LIBRARY_PATH"));
    env.remove(QStringLiteral("LD_PRELOAD"));
    env.remove(QStringLiteral("STEAM_RUNTIME"));
    env.remove(QStringLiteral("STEAM_RUNTIME_LIBRARY_PATH"));
    env.insert(QStringLiteral("STEAM_COMPAT_CLIENT_INSTALL_PATH"), manager.steamCompatClientPath());
    env.insert(QStringLiteral("STEAM_COMPAT_DATA_PATH"), manager.compatDataPathForGame(gameId));
    // Everything off except message boxes: +msgbox puts the text of any Windows
    // dialog in launch-<id>.log (MSGBOX_OnInit L"..."). That is how Arachnel spots
    // Online Fix's "Self-protection failed" - otherwise only visible on screen.
    // It prints nothing unless a dialog actually opens.
    env.insert(QStringLiteral("WINEDEBUG"), QStringLiteral("-all,+msgbox"));
    if (!protonInstallDir.trimmed().isEmpty())
        env.insert(QStringLiteral("PROTON_PATH"), protonInstallDir);
    return env;
}

bool hostBreaksWithLegacySteamRuntime()
{
    // Legacy ubuntu12_32/steam-runtime/run.sh puts old libs on LD_LIBRARY_PATH.
    // NixOS / ostree / Bazzite then fail shebang `/usr/bin/env` with libattr ATTR_1.3.
    if (QFileInfo::exists(QStringLiteral("/etc/NIXOS")))
        return true;
    if (QFileInfo::exists(QStringLiteral("/run/ostree-booted")))
        return true;
    if (!qEnvironmentVariableIsEmpty("NIX_STORE") || !qEnvironmentVariableIsEmpty("NIX_PATH"))
        return true;
    QFile osRelease(QStringLiteral("/etc/os-release"));
    if (osRelease.open(QIODevice::ReadOnly)) {
        const QByteArray text = osRelease.readAll().toLower();
        if (text.contains("bazzite") || text.contains("silverblue")
            || text.contains("kinoite"))
            return true;
    }
    const QByteArray ld = qgetenv("LD_LIBRARY_PATH");
    if (ld.contains("steam-runtime") && ld.contains("libattr"))
        return true;
    return false;
}

QString filterOverlayPreloadForHost(const QString& preload, int gameBits)
{
    // Overlay .so must match the game PE bitness; wrong ELF class is skipped by ld.so.
    // Unknown bitness: keep both.
    QStringList kept;
    for (const QString& part : preload.split(QLatin1Char(':'), Qt::SkipEmptyParts)) {
        const QString p = part.trimmed();
        if (p.isEmpty())
            continue;
        if (gameBits == 32 && !p.contains(QStringLiteral("ubuntu12_32/")))
            continue;
        if (gameBits == 64 && !p.contains(QStringLiteral("ubuntu12_64/")))
            continue;
        kept.append(p);
    }
    return kept.join(QLatin1Char(':'));
}

// User launch options win over the plugin's, except for the two variables where
// replacing outright would quietly disable something the plugin needs: those merge.
void applyUserLaunchOptions(ResolvedLaunch* resolved, const LaunchOptions& global,
                            const LaunchOptions& game)
{
    for (const LaunchOptions* options : {&global, &game}) {
        for (auto it = options->environment.constBegin(); it != options->environment.constEnd();
             ++it) {
            if (it.key() == QStringLiteral("WINEDLLOVERRIDES")
                || it.key() == QStringLiteral("LD_PRELOAD")) {
                const QChar separator = it.key() == QStringLiteral("LD_PRELOAD")
                                            ? QLatin1Char(':')
                                            : QLatin1Char(';');
                const QString existing = resolved->environment.value(it.key());
                resolved->environment.insert(it.key(), existing.isEmpty()
                                                           ? it.value()
                                                           : existing + separator + it.value());
            } else {
                resolved->environment.insert(it.key(), it.value());
            }
        }
    }

    const QStringList wrapper = game.wrapper.isEmpty() ? global.wrapper : game.wrapper;
    if (wrapper.isEmpty())
        return;

    QStringList wrapped = wrapper.mid(1);
    wrapped.append(resolved->program);
    wrapped += resolved->arguments;
    // Steam resolves a bare wrapper name ("mangohud %command%", "env -u X %command%") on
    // PATH. ProcessLauncher only checks that the program exists as a file, so look the
    // name up here; a name that isn't on PATH is left as typed and still fails there
    // with "File not found: <name>".
    QString program = wrapper.first();
    if (!program.contains(QLatin1Char('/'))) {
        // Search the PATH this launch will run with (launch options may set it), then
        // Sprout's own.
        QStringList searchPaths;
        const QString launchPath = resolved->environment.value(QStringLiteral("PATH"));
        if (!launchPath.isEmpty())
            searchPaths = launchPath.split(QLatin1Char(':'), Qt::SkipEmptyParts);
        QString onPath = QStandardPaths::findExecutable(program, searchPaths);
        if (onPath.isEmpty() && !searchPaths.isEmpty())
            onPath = QStandardPaths::findExecutable(program);
        if (!onPath.isEmpty())
            program = onPath;
    }
    resolved->program = program;
    resolved->arguments = wrapped;
}

} // namespace

bool artituxRequestedForGame(const SettingsStore& settings, const LibraryGame& game)
{
    const QString mode = game.artituxMode.trimmed().toLower();
    if (mode == QStringLiteral("on"))
        return true;
    if (mode == QStringLiteral("off"))
        return false;
    return settings.artituxEnabled() && game.drmFlagged;
}

void applyArtituxWrapper(ResolvedLaunch& resolved, const QString& artituxWrapper)
{
    const QString wrapper = artituxWrapper.trimmed();
    if (wrapper.isEmpty() || !QFileInfo(wrapper).isExecutable()) {
        resolved.artituxError = QCoreApplication::translate(
            "Core",
            "Artitux is enabled for this game, but the runtime is not installed. "
            "Install it in Settings → Launch, or set Denuvo runtime to Off for this game.");
        return;
    }
    resolved.arguments.prepend(resolved.program);
    resolved.program = wrapper;
    resolved.artituxApplied = true;
}

QString chooseLaunchExecutable(const LaunchInfo& pluginInfo, const LibraryGame& game,
                               bool* fromOverride)
{
    if (fromOverride)
        *fromOverride = false;

    const QString overrideExe = game.executableOverride.trimmed();
    if (!overrideExe.isEmpty() && !isExcludedGameExecutable(QFileInfo(overrideExe).fileName())) {
        if (fromOverride)
            *fromOverride = true;
        return overrideExe;
    }

    const QString pluginExe = pluginInfo.executable;
    if (!pluginExe.isEmpty() && !isExcludedGameExecutable(QFileInfo(pluginExe).fileName()))
        return pluginExe;

    // A plugin can name an executable that is not the game - Paradox titles report their
    // launcher bootstrapper, for instance. Rather than refusing to launch, fall back to
    // the same scan that picks an executable at install time; it scores the real game exe
    // far above a helper sitting in a subdirectory.
    if (!game.installPath.isEmpty())
        return findGameExecutableInTree(game.installPath, game.title);
    return {};
}

QString realSteamAppId(const LibraryGame& game)
{
    const QString explicitId = game.steamAppId.trimmed();
    if (!explicitId.isEmpty())
        return explicitId;
    static const QRegularExpression steamId(QStringLiteral("^steam-(\\d+)$"));
    const QRegularExpressionMatch match = steamId.match(game.id);
    return match.hasMatch() ? match.captured(1) : QString();
}

namespace {

bool selectProtonCommand(ResolvedLaunch& resolved, ProtonManager& manager, const QString& proton,
                         const QStringList& protonArgs, const QString& runtimeMode)
{
    // SOFL Online-Fix can use legacy steam-runtime/run.sh, except on hosts where
    // it breaks /usr/bin/env. Legacy does not count as a Steam Linux Runtime container.
    if (runtimeMode == QStringLiteral("legacy") && !hostBreaksWithLegacySteamRuntime()) {
        const QString legacyRuntime = manager.findLegacySteamRuntime();
        if (!legacyRuntime.isEmpty()) {
            resolved.program = legacyRuntime;
            resolved.arguments = QStringList{proton} + protonArgs;
            return false;
        }
    } else if (runtimeMode == QStringLiteral("1") && !hostBreaksWithLegacySteamRuntime()) {
        const QString steamRuntime = manager.findSteamLinuxRuntime();
        if (!steamRuntime.isEmpty() && manager.steamLinuxRuntimeUsable()) {
            // "--" ends pressure-vessel's own options. Its option parser permutes, so
            // without it a game argument like Valheim's -force-vulkan is taken as a
            // runtime option and the launch dies at once ("Unknown option").
            resolved.program = steamRuntime;
            resolved.arguments = QStringList{QStringLiteral("--"), proton} + protonArgs;
            return true;
        }
        if (!steamRuntime.isEmpty() && manager.canAaExecSteamProfile()) {
            resolved.program = QStringLiteral("/usr/bin/aa-exec");
            resolved.arguments =
                QStringList{QStringLiteral("-p"), QStringLiteral("steam"), QStringLiteral("--"),
                            steamRuntime, QStringLiteral("--"), proton}
                + protonArgs;
            return true;
        }
    }

    resolved.program = proton;
    resolved.arguments = protonArgs;
    return false;
}

void appendWineDllOverrides(QProcessEnvironment& environment, const QString& overrides)
{
    if (overrides.trimmed().isEmpty())
        return;

    const QString existing = environment.value(QStringLiteral("WINEDLLOVERRIDES"));
    const QString merged = existing.isEmpty() ? overrides : existing + QLatin1Char(';') + overrides;
    environment.insert(QStringLiteral("WINEDLLOVERRIDES"), merged);
}

void applyPluginPreload(ResolvedLaunch& resolved, const QString& preload, bool insideSteamRuntime,
                        int gameBits)
{
    const QString key = QStringLiteral("LD_PRELOAD");
    const QString existing = resolved.viaProton ? resolved.environment.value(key) : QString();
    QString added = preload.trimmed();
    // Pressure-vessel rewrites LD_PRELOAD per architecture. It needs both
    // overlay libraries; only filter by game bitness when Proton runs on the host.
    if (resolved.viaProton && !insideSteamRuntime)
        added = filterOverlayPreloadForHost(added, gameBits);
    while (added.startsWith(QLatin1Char(':')))
        added.remove(0, 1);
    if (added.isEmpty()) {
        // Empty extra strips the overlay preload for this launch.
        resolved.environment.remove(key);
        return;
    }

    resolved.environment.insert(key, existing.isEmpty() ? added : existing + QLatin1Char(':') + added);
}

void applyPluginEnvironment(ResolvedLaunch& resolved, const LaunchInfo& pluginInfo,
                            bool insideSteamRuntime, int gameBits)
{
    for (auto it = pluginInfo.environmentExtras.constBegin();
         it != pluginInfo.environmentExtras.constEnd(); ++it) {
        if (it.key().isEmpty() || it.key() == QStringLiteral("ARACHNEL_USE_STEAM_RUNTIME")
            || (resolved.unsetSteamAppId && it.key() == QStringLiteral("SteamAppId")))
            continue;
        // Never inherit Steam-runtime library paths from extras when using Proton.
        if (resolved.viaProton && it.key() == QStringLiteral("LD_LIBRARY_PATH"))
            continue;
        if (it.key() == QStringLiteral("LD_PRELOAD"))
            applyPluginPreload(resolved, it.value(), insideSteamRuntime, gameBits);
        else
            resolved.environment.insert(it.key(), it.value());
    }
}

bool prepareProtonLaunch(ResolvedLaunch& resolved, const LaunchInfo& pluginInfo,
                         const LibraryGame& game, const SettingsStore& settings,
                         ProtonManager& manager, const QString& executable, const QString& workDir,
                         const QStringList& arguments, int gameBits)
{
    const QString protonId = settings.resolvedProtonId(game.protonId, manager);
    const QString proton = manager.executableForId(protonId);
    if (proton.isEmpty())
        return false;

    resolved.protonProgram = proton;
    QStringList protonArgs = pluginInfo.argumentsPrefix;
    // Protonfixes needs Steam's `waitforexitandrun` verb for game fixes and -pf_*
    // launch options. It also waits for the prefix's wineserver to go idle first
    // (see LaunchController for the Unsteam shim exception).
    protonArgs += QStringList{QStringLiteral("waitforexitandrun"), executable};
    protonArgs += arguments;

    const QString runtimeMode =
        pluginInfo.environmentExtras.value(QStringLiteral("ARACHNEL_USE_STEAM_RUNTIME"));
    const bool insideSteamRuntime = selectProtonCommand(resolved, manager, proton, protonArgs,
                                                       runtimeMode);
    resolved.workingDirectory = workDir;
    resolved.viaProton = true;
    resolved.environment =
        buildProtonEnvironment(game.id, manager.installDirForId(protonId), manager);

    // Extras first, then the overrides, as a native launch does: a plugin's own
    // WINEDLLOVERRIDES extra must not wipe out the ones the launch needs.
    applyPluginEnvironment(resolved, pluginInfo, insideSteamRuntime, gameBits);
    appendWineDllOverrides(resolved.environment, pluginInfo.wineDllOverrides);
    return true;
}

void prepareNativeLaunch(ResolvedLaunch& resolved, const LaunchInfo& pluginInfo,
                         const QString& executable, const QString& workDir,
                         const QStringList& arguments)
{
    resolved.program = executable;
    resolved.arguments = pluginInfo.argumentsPrefix + arguments;
    resolved.workingDirectory = workDir;
    resolved.environment = QProcessEnvironment::systemEnvironment();
    resolved.environment.remove(QStringLiteral("LD_PRELOAD"));
    applyPluginEnvironment(resolved, pluginInfo, false, 0);
#if defined(Q_OS_LINUX)
    // Only Wine reads this. A native Linux launch can still be a script that starts
    // Wine itself; a game on Windows never runs under it.
    appendWineDllOverrides(resolved.environment, pluginInfo.wineDllOverrides);
#endif
}

} // namespace

ResolvedLaunch resolveLaunch(const LaunchInfo& pluginInfo, const LibraryGame& game,
                             const SettingsStore& settings, ProtonManager* protonManager,
                             const QString& artituxWrapper)
{
    ResolvedLaunch resolved;
    bool fromOverride = false;
    const QString executable = chooseLaunchExecutable(pluginInfo, game, &fromOverride);
    if (executable.isEmpty())
        return resolved;

    const int gameBits = peImageBits(executable);
    QString workDir = pluginInfo.workingDirectory;
    if (workDir.isEmpty() || fromOverride)
        workDir = QFileInfo(executable).absolutePath();

    const LaunchOptions globalOptions = parseLaunchOptions(settings.globalLaunchArgs());
    const LaunchOptions gameOptions = parseLaunchOptions(game.launchArgs);
    const QString steamAppId = QStringLiteral("SteamAppId");
    // A null SteamAppId extra requests removal without changing the plugin ABI.
    resolved.unsetSteamAppId = pluginInfo.environmentExtras.contains(steamAppId)
        && pluginInfo.environmentExtras.value(steamAppId).isNull();

    QStringList arguments = pluginInfo.arguments;
    arguments += globalOptions.arguments;
    arguments += gameOptions.arguments;

    if (shouldUseProton(executable)) {
        ProtonManager localManager;
        ProtonManager& manager = protonManager ? *protonManager : localManager;
        if (!prepareProtonLaunch(resolved, pluginInfo, game, settings, manager, executable,
                                 workDir, arguments, gameBits))
            return resolved;
        applyUserLaunchOptions(&resolved, globalOptions, gameOptions);
        if (resolved.unsetSteamAppId)
            resolved.environment.remove(steamAppId);
        // Artitux stays outermost so it sees the full Proton/Steam-runtime command and
        // composes with wrappers from launch options (mangohud, gamemoderun, ...).
        if (artituxRequestedForGame(settings, game) && !resolved.program.isEmpty())
            applyArtituxWrapper(resolved, artituxWrapper);
        return resolved;
    }

    prepareNativeLaunch(resolved, pluginInfo, executable, workDir, arguments);
    applyUserLaunchOptions(&resolved, globalOptions, gameOptions);
    if (resolved.unsetSteamAppId)
        resolved.environment.remove(steamAppId);
    return resolved;
}

} // namespace arachnel::core
