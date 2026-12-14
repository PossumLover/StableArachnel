#pragma once

#include "mod_types.h"

namespace arachnel::mods {

QVariantList modTargets(const ModContext& ctx);

// Inspect an extracted directory (stage loose files in their own directory).
// On failure input is unchanged. No game or package files are written.
ModResult prepareMod(const ModContext& ctx, ModInput& input, const QString& targetKey);

} // namespace arachnel::mods
