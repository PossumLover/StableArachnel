#pragma once

#include "uc_eos_config.h"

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
bool setUcEosConfig(const QString& installPath, const UcEosConfig& config);
QString managedSteamAppIdFile(const QString& installPath);
QString managedSteamExecutable(const QString& installPath);
QString bundledSteamApiDll(SteamApiMode mode, const QString& executable);
QString activeSteamApiDll(const QString& installPath, const QString& executable);
QString changeSteamApiMode(const QString& installPath, const QString& executable,
                           const QString& appId, const QString& replacement, SteamApiMode mode,
                           const UcEosConfig& eos = {});

} // namespace arachnel::core
