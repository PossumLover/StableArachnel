#pragma once

#include <QString>

namespace arachnel::core {

enum class SteamApiMode { Original, Offline, UcOnline2 };

SteamApiMode installedSteamApiMode(const QString& installPath);
QString bundledSteamApiDll(SteamApiMode mode, const QString& executable);
QString activeSteamApiDll(const QString& installPath, const QString& executable);
QString changeSteamApiMode(const QString& installPath, const QString& executable,
                           const QString& appId, const QString& replacement, SteamApiMode mode);

} // namespace arachnel::core
