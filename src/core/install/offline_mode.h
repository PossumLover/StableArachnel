#pragma once

#include <QString>

namespace arachnel::core {

QString bundledOfflineDll(const QString& executable);
bool offlineModeEnabled(const QString& installPath);
/** The Offline Mode DLL while it is still in place as installed; empty otherwise. */
QString activeOfflineDll(const QString& installPath);
/** The steam_appid.txt Offline Mode wrote, while it is on; empty otherwise. */
QString offlineModeAppIdFile(const QString& installPath);
QString changeOfflineMode(const QString& installPath, const QString& executable,
                          const QString& appId, const QString& replacement);

} // namespace arachnel::core
