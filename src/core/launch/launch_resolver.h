#pragma once

#include "library_model.h"
#include "plugin_interface.h"
#include "settings_store.h"

#include <QMap>
#include <QProcessEnvironment>
#include <QStringList>

namespace arachnel::core {

class ProtonManager;

struct ResolvedLaunch {
    QString program;
    /** Proton itself, before Steam runtime or user wrappers are applied. */
    QString protonProgram;
    QStringList arguments;
    QString workingDirectory;
    QProcessEnvironment environment;
    /** The game runs under Proton. The prefix and Wine-only settings exist only then. */
    bool viaProton = false;
    bool unsetSteamAppId = false;
    // The default Windows shell launch inherits the parent environment.
    bool requireChildEnvironment = false;
    /** The Proton command was wrapped with the Artitux command prefix. */
    bool artituxApplied = false;
    /** Set when Artitux is enabled for the game but cannot be applied. */
    QString artituxError;
};

QStringList splitLaunchArguments(const QString& text);

/**
 * Steam-style launch options, as people are used to writing them in Steam:
 *
 *     WINEDLLOVERRIDES="winhttp=n,b" mangohud %command% -skipLauncher
 *
 * `%command%` stands for the real program and its arguments: leading VAR=value
 * tokens become environment variables, tokens between them and `%command%` become a
 * wrapper the game is run under, and tokens after it are appended to the game's own
 * arguments. Without a `%command%` the whole string is arguments and nothing else,
 * which is how Arachnel has always treated it.
 */
struct LaunchOptions {
    QMap<QString, QString> environment;
    QStringList wrapper;
    QStringList arguments;
};

LaunchOptions parseLaunchOptions(const QString& text);

/**
 * The executable resolveLaunch() will run: the per-game override unless it names an
 * excluded helper, else the plugin's executable, else the install-tree scan. Everything
 * that must agree with the launch - where the fix layer goes, which process the watcher
 * tracks, where steam_api is provisioned - asks this rather than re-deciding. They used
 * to disagree: for Paradox titles the plugin reports the launcher bootstrapper, so the
 * layout heal targeted Launcher/ while the game ran from the install root.
 */
QString chooseLaunchExecutable(const LaunchInfo& pluginInfo, const LibraryGame& game,
                               bool* fromOverride = nullptr);

/** The game's real Steam app id: steamAppId, else the digits of a `steam-<n>` game id. */
QString realSteamAppId(const LibraryGame& game);

ResolvedLaunch resolveLaunch(const LaunchInfo& pluginInfo, const LibraryGame& game,
                             const SettingsStore& settings, ProtonManager* protonManager = nullptr,
                             const QString& artituxWrapper = {});

/** Wrap an already resolved Proton command with the Artitux command prefix. */
void applyArtituxWrapper(ResolvedLaunch& resolved, const QString& artituxWrapper);

/** Whether the global toggle or the per-game override enables Artitux. */
bool artituxRequestedForGame(const SettingsStore& settings, const LibraryGame& game);

} // namespace arachnel::core
