#pragma once

// Decisions a launch makes before anything starts, kept free of LaunchController so
// they can be tested on their own.

#include "library_model.h"
#include "plugin_interface.h"

#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>

namespace arachnel::core {

struct ResolvedLaunch;

/** True when the launch names an executable that exists. */
bool hasUsableExecutable(const LaunchInfo& info);

/** Finds the selected option whose executable exists, if any. */
const GameLaunchOption* findSelectedLaunchOption(const QVector<GameLaunchOption>& options,
                                                 const QString& selectedId);

/**
 * Takes the executable, working directory and arguments from the launch option the user
 * picked, when the plugin gave no usable executable. An option whose file is missing is
 * skipped. Listing options can be slow: check hasUsableExecutable() before.
 */
void applySelectedLaunchOption(LaunchInfo& info, const QVector<GameLaunchOption>& options,
                               const QString& selectedId);

/** Keep the game ID available locally without connecting Proton to desktop Steam. */
void applyOfflineSteamEnvironment(LaunchInfo& info, const QString& appId);

/** True when the launch goes through steam://rungameid, which needs a Store license. */
bool launchesThroughSteamStore(const QStringList& arguments);

/**
 * The FakeAppId set by the OnlineFix.ini, or else the SteamFix.ini, in fixDir: "480"
 * (Spacewar) when there is none. An OnlineFix.ini without the key still wins.
 */
QString fakeSteamAppIdIn(const QString& fixDir);

/** True when fixDir holds FreeTP's SteamFix layer, which needs the Steam client running. */
bool isSteamFixLayer(const QString& fixDir, const QHash<QString, QString>& environmentExtras);

/**
 * Check parsed game arguments only. Wrapper names and paths can also contain "-vr".
 * Returns whether any were added.
 */
bool addVrArguments(LaunchInfo& info, const QStringList& userLaunchArgs,
                    const QStringList& suggestedArgs);

/** Log lines for the parts of a resolved launch's environment that decide how it runs. */
QStringList launchEnvironmentSummary(const ResolvedLaunch& resolved);

} // namespace arachnel::core
