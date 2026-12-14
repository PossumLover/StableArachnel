#pragma once

#include "mod_types.h"

class QNetworkAccessManager;

namespace arachnel::mods {

// Blocking worker calls. Pass the same provider options for search and download.
QVariantList searchMods(const ModContext& context, const QString& provider, const QString& query,
                        const QVariantMap& options, QString* error);
ModResult downloadMod(const ModContext& context, const QVariantMap& item,
                      const QVariantMap& options, const QString& outputPath);

namespace detail {
// Injectable worker-local transport for offline provider tests.
QVariantList searchModsWithNetwork(QNetworkAccessManager& network, const ModContext& context,
                                   const QString& provider, const QString& query,
                                   const QVariantMap& options, QString* error);
ModResult downloadModWithNetwork(QNetworkAccessManager& network, const ModContext& context,
                                 const QVariantMap& item, const QVariantMap& options,
                                 const QString& outputPath);
} // namespace detail
} // namespace arachnel::mods
