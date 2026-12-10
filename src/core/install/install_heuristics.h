#pragma once

#include "install_analysis.h"

#include <QString>
#include <QStringList>

namespace arachnel::core {

bool isExcludedGameExecutable(const QString& fileName);
QString findGameExecutableInTree(const QString& rootDir, const QString& gameTitle = {},
                                 int entryLimit = -1);
/** Full path of the executable a user typed: a full path, a path inside the install folder, or just
 *  a file name (with or without .exe) anywhere below it. Empty when there is no such file. */
QString resolveTypedExecutable(const QString& installPath, const QString& typed);
QString findSetupExecutableInTree(const QString& rootDir);
bool isInnoSetupExecutable(const QString& setupPath);
QString findDownloadContentRoot(const QString& downloadPath);

InstallAnalysis analyzeDownloadPath(const QString& downloadPath);
InstallAnalysis analyzeTorrentFileNames(const QStringList& fileNames);

} // namespace arachnel::core
