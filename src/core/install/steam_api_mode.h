#pragma once

#include <QString>
#include <optional>

namespace arachnel::core {

inline constexpr auto kSteamApiModeState = ".sprout-offline.json";

inline constexpr char kUcMultiplayerId[] = "480"; // Spacewar
bool prepareUcMultiplayer(const QString& installPath, const QString& gameId);

enum class SteamApiMode { Original, Offline, UcOnline2 };

SteamApiMode installedSteamApiMode(const QString& installPath);
std::optional<bool> ucSteamOverlay(const QString& installPath);
bool setUcSteamOverlay(const QString& installPath, bool enabled);
QString managedSteamAppIdFile(const QString& installPath);
QString managedSteamExecutable(const QString& installPath);
QString bundledSteamApiDll(SteamApiMode mode, const QString& executable);
QString activeSteamApiDll(const QString& installPath, const QString& executable);
QString changeSteamApiMode(const QString& installPath, const QString& executable,
                           const QString& appId, const QString& replacement, SteamApiMode mode);

} // namespace arachnel::core
