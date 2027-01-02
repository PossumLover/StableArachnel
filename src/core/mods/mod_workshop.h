#pragma once

#include "mod_types.h"

namespace arachnel::mods {

// Blocking worker calls. Empty queries merge installed and verified cached
// items. A steamLibrary option limits discovery to that root or steamapps
// directory; offline skips network lookup. Results include cached (exact
// version) and cacheStatus (missing, current, stale or offline/unknown age).
QVariantList searchWorkshop(const ModContext& context, const QString& query,
                            const QVariantMap& options, QString* error);
ModResult downloadWorkshop(const ModContext& context, const QVariantMap& item,
                           const QVariantMap& options, const QString& emptyDestination);

QString cachedWorkshopPreview(const ModContext& context, const QString& id);

namespace workshop_detail {
// Pure parsing shared by the worker and offline fixtures.
QString itemId(const QString& query);
QVariantList parseDetails(const QByteArray& json, const QString& appId,
                          const QString& requestedId, bool hasSteamCmd, QString* error);
}

} // namespace arachnel::mods
