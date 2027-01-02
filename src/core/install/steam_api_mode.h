#pragma once

#include "uc_eos_config.h"
#include "uc_photon_config.h"
#include "uc_workshop.h"

#include <QString>
#include <optional>

namespace arachnel::core {

struct GameDetection;
struct LibraryGame;

inline constexpr auto kSteamApiModeState = ".sprout-offline.json";

inline constexpr char kUcMultiplayerId[] = "480"; // Spacewar
bool prepareUcMultiplayer(const QString& installPath, const QString& gameId, QString* error = nullptr,
                          const LibraryGame* game = nullptr, GameDetection* detection = nullptr,
                          bool replacePhotonSettings = false, bool* migratedPhotonMode = nullptr,
                          std::optional<UcPhotonConfig>* migratedPreference = nullptr);
QString managedRuntimeExecutable(const QString& installPath, const QString& executable);
bool prepareOfflineMode(const QString& installPath, QString* error = nullptr);

enum class SteamApiMode { Original, Offline, UcOnline2 };

SteamApiMode installedSteamApiMode(const QString& installPath);
struct UcOptions {
    bool overlay = true;
    bool listInstalledDlc = false;
    bool realFriendGame = false;
    UcEosConfig eos;
    UcPhotonConfig photon;
};
std::optional<UcOptions> ucOptions(const QString& installPath);
std::optional<bool> ucSteamOverlay(const QString& installPath);
bool setUcInstalledDlc(const LibraryGame& game, bool enabled);
bool setUcSteamOverlay(const QString& installPath, bool enabled);
bool setUcRealFriendGame(const QString& installPath, bool enabled);
bool setUcEosConfig(const QString& installPath, const UcEosConfig& config);
QString managedSteamAppIdFile(const QString& installPath);
QString managedSteamExecutable(const QString& installPath);
QString bundledSteamApiDll(SteamApiMode mode, const QString& executable);
QString activeSteamApiDll(const QString& installPath, const QString& executable);
QString changeSteamApiMode(const QString& installPath, const QString& executable,
                           const QString& appId, const QString& replacement, SteamApiMode mode,
                           const UcEosConfig& eos = {}, const UcPhotonConfig& photon = {});

/** Refresh Sprout's Workshop view without changing a non-UC-ONLINE2 install. */
bool synchronizeUcWorkshop(const QString& installPath, const QList<UcWorkshopItem>& items);

} // namespace arachnel::core
