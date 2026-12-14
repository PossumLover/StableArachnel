#pragma once

#include "mod_types.h"

namespace arachnel::mods {

QStringList profileNames(const ModContext& ctx);
ModResult saveProfile(const ModContext& ctx, const QString& name);
ModResult activateProfile(const ModContext& ctx, const QString& name);
ModResult deleteProfile(const ModContext& ctx, const QString& name);

ModResult exportPack(const ModContext& ctx, const QString& outputPath, bool includeConfig);
// The caller keeps emptyDestination alive through preview and installation.
ModResult preparePack(const ModContext& ctx, const QString& archivePath,
                      const QString& emptyDestination, QList<ModInput>& packages);

} // namespace arachnel::mods
