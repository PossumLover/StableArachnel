#pragma once

#include "mod_types.h"

namespace arachnel::mods {

QVariantList installedMods(const ModContext& context, QString* error = nullptr);
ModResult previewInstall(const ModContext& context, const QList<ModInput>& packages, bool enableAll,
                         QVariantList& preview);
ModResult installMods(const ModContext& context, const QList<ModInput>& packages, bool enableAll = false);
ModResult setModEnabled(const ModContext& context, const QString& id, bool enabled);
ModResult removeMod(const ModContext& context, const QString& id);
ModResult applyProfile(const ModContext& context, const QStringList& enabledIds);
QString modPayload(const ModContext& context, const QString& id);

} // namespace arachnel::mods
