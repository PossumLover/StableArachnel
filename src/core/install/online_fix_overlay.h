#pragma once

#include "plugin_interface.h"

#include <QString>
#include <QStringList>
#include <QVariantMap>

namespace arachnel::core {

/** On-disk Online Fix (SteamFix / winmm, or older valve steam_api backups). */
struct OnlineFixOverlayState {
    bool present = false;  // active or disabled overlay / marker found
    bool enabled = false;  // overlay DLLs active (not renamed *.arachnel-off)
    QString overlayDir;
};

/** One walk of an install: everything the Online Fix checks used to walk it for. */
struct FixLayoutScan {
    struct Layout {
        QString path;
        QStringList fixDirs;        // overlay dirs, as findOverlayDirs() returned them
        bool valveBackup = false;   // steam_api*.dll.arachnel-valve somewhere below
        bool steamSettings = false; // a steam_settings dir with DLC.txt / steam_interfaces.txt
    };

    Layout install;
};

/** Walk the install once. Reuse the result until something changes the layout. */
FixLayoutScan scanFixLayout(const QString& installPath, int entryLimit = -1);
OnlineFixOverlayState detectOnlineFixOverlay(const FixLayoutScan& scan);
OnlineFixOverlayState detectOnlineFixOverlay(const QString& installPath);

/**
 * Valve's shift+tab overlay on top of an Online Fix game.
 *
 * Arachnel used to stand Valve's gameoverlayrenderer down for every install that
 * ships OnlineFix64.dll / SteamOverlay*.dll, which is every Online Fix game - so
 * the overlay could never appear. OnlineFix Linux Launcher (SOFL) runs the same
 * layers with the overlay on, by preloading both gameoverlayrenderer.so builds
 * AND running inside the Steam Linux Runtime with the Steam client up. The
 * earlier "Failed to load steam overlay dll (126)" attempts had neither.
 *
 * Opt-in per game, stored as a marker beside the install the way the Online Fix
 * enable/disable state already is.
 */
/**
 * Online Fix's own OnlineFix64.dll refuses some games with
 * "Self-protection failed. Error code: 4". It is tied to the per-game [Hashes]
 * entry in OnlineFix.ini: removing it from a working game reproduces the error
 * exactly, and the value is not derivable from anything in the install. Plenty of
 * games run fine without one (Teardown, Satisfactory, BOKURA...), so the trigger
 * is the error itself, never a missing hash.
 *
 * SteamFix (SteamFix64.dll + its own winmm.dll reading winmm.txt) is a separate
 * emulator with no self-protection, and runs games Online Fix refuses - Cities:
 * Skylines II goes from the error dialog to its main menu.
 *
 * The kit is NOT shipped with Arachnel. It is picked up from steamFixKitDir()
 * or from a steamidra plugin's online_fix_kit/windows folder.
 */
QString steamFixKitDir();
/** True when a configured or bundled plugin folder holds a usable 64-bit kit. */
bool steamFixKitAvailable();
/** "steamfix", "onlinefix" or empty: the active Steam layer in an overlay dir. */
QString fixLayerKind(const QString& overlayDir);
bool onlineFixMissingLoader(const FixLayoutScan& scan, const QString& executable);

/** Replace active Online Fix layers in place, journaling backups outside the install. */
bool convertOnlineFixToSteamFix(const QString& gameId, const FixLayoutScan& scan,
                                const QString& executablePath, const QString& realAppId,
                                QString* summaryOut = nullptr, QString* error = nullptr);

void applyUcSteamEnvironment(LaunchInfo& info, bool enabled);

bool steamOverlayForced(const QString& installPath);
bool setSteamOverlayForced(const QString& installPath, bool forced);
/** Enable/disable Online Fix (SteamFix rename, or marker + Valve restore for old embeds). */
bool setOnlineFixOverlayEnabled(const QString& installPath, bool enabled, QString* error = nullptr);
/** Labels + flags for Game Settings / entryDetails. */
QVariantMap onlineFixOverlayInfo(const QString& installPath);

/**
 * Proton / Wine launch extras for SteamFix / Online-Fix overlays (SOFL-compatible).
 * Sets WINEDLLOVERRIDES, optional legacy steam-runtime/run.sh, and LD_PRELOAD
 * gameoverlayrenderer (+ SteamAppId/SteamGameId). Safe no-op when overlay is missing/disabled.
 */
/**
 * Repacks that nest the game one directory down leave the fix beside the install root
 * while the executable lives in a subdirectory. Windows resolves winmm.dll from the
 * executable's own directory, so the loader is never found there, dlllist.txt is never
 * read and the whole layer silently does nothing while reporting itself enabled. Copy
 * the loader, the DLLs it lists and the ini next to the executable. Returns how many
 * files were placed.
 */
int healOnlineFixLayoutForExecutable(const QString& installPath, const QString& executablePath);
int healOnlineFixLayoutForExecutable(const FixLayoutScan& scan, const QString& executablePath);

void applyOnlineFixLaunchInfo(const QString& installPath, LaunchInfo* info,
                              const QString& realAppId = {});
void applyOnlineFixLaunchInfo(const FixLayoutScan& scan, LaunchInfo* info,
                              const QString& realAppId = {}, const QString& launchExecutable = {});

// On Windows an explicit PID also has to belong to steam.exe.
bool isSteamClientRunning(quint32 requiredPid = 0, qint64 mustHaveExited = 0);
/** Best-effort: spawn Steam detached. Returns true if the process was started. */
bool tryStartSteamClient();

} // namespace arachnel::core
