#pragma once

#include <QStringList>
#include <QVariantMap>

namespace arachnel::mods {

struct ModContext {
    QString gameId, appId, gameRoot, dataRoot;
};

struct ModInput {
    QString id, name, version, source, sourceId, folder, target;
    QStringList dependencies;
};

struct ModResult {
    bool ok = false;
    QString error;
};

} // namespace arachnel::mods
