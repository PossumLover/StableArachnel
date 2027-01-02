#pragma once

#include <QList>
#include <QString>

namespace arachnel::core {

struct UcWorkshopItem {
    QString id, name, version, payload, thumbnail;
};

/** Reconcile enabled, verified UC Workshop payloads. Only owned exports are replaced. */
bool writeUcWorkshop(const QString& gameRoot, const QString& configPath,
                     const QList<UcWorkshopItem>& items);

} // namespace arachnel::core
