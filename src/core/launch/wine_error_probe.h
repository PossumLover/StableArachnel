#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>
#include <QtGlobal>

namespace arachnel::core {

struct WineErrorWatchHints {
    QString installPath;
    QString executablePath;
    QString executableName;
    QString fakeSteamAppId;
};

/** Match a process outside the tracked launch tree; Linux command lines are NUL-separated. */
bool processMatchesLaunch(bool windows, const QStringList& installRoots,
                          const QString& executablePath, const QString& workingDirectory,
                          const QByteArray& commandLine);

/** Pids tied to this launch: process tree plus Wine/Proton kids reparented off the tree. */
QList<qint64> relatedLaunchPids(qint64 launchProcessId, const WineErrorWatchHints& hints);

/** True if a modal/error dialog from this launch is visible (Win32 MessageBox / Wine on X11). */
bool wineErrorDialogVisible(qint64 launchProcessId, const WineErrorWatchHints& hints = {});

/**
 * True if Online Fix's "Self-protection failed" box is open for this launch. Windows only:
 * under Proton its text reaches the launch log through WINEDEBUG=+msgbox instead.
 */
bool onlineFixSelfProtectionVisible(qint64 launchProcessId, const WineErrorWatchHints& hints);

/** True if the game exe (or Wine path to it) is still among related launch pids. */
bool relatedGameExecutableAlive(qint64 launchProcessId, const WineErrorWatchHints& hints);

} // namespace arachnel::core
