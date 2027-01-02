// Mod-store unit tests isolate the cache and ledger from Steam API deployment.
// Full UC-ONLINE2 integration is covered by library_health/core_flow tests and
// uc_workshop_tests links the real exporter directly.
#include "../src/core/install/steam_api_mode.h"

namespace arachnel::core {

SteamApiMode installedSteamApiMode(const QString&)
{
    return SteamApiMode::Original;
}

bool synchronizeUcWorkshop(const QString&, const QList<UcWorkshopItem>&)
{
    return true;
}

} // namespace arachnel::core
