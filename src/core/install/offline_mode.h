#pragma once

#include <QString>

namespace arachnel::core {

QString bundledOfflineDll(const QString& executable);
bool offlineModeEnabled(const QString& installPath);
QString activeOfflineDll(const QString& installPath, const QString& executable);
QString changeOfflineMode(const QString& installPath, const QString& executable,
                          const QString& appId, const QString& replacement);

} // namespace arachnel::core
