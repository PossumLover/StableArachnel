#pragma once

#include "mod_types.h"

namespace arachnel::mods {

ModResult extractModArchive(const QString& archivePath, const QString& emptyDestination);
ModResult writeModZip(const QString& folder, const QString& outputPath);

} // namespace arachnel::mods
