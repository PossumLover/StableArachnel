#pragma once

#include <QJsonObject>
#include <QVariantMap>

namespace arachnel::core {

struct CompatibilityPlan {
    QString target;
    QString reason;
    QString report;
};

CompatibilityPlan chooseCompatibility(const QVariantMap& details, const QString& appId,
                                      const QString& platform, const QJsonObject& results);
void addCompatibilityPlan(QVariantMap& details, const QString& entryId, const QString& appId);
void rememberAutomaticMode(const QString& entryId, bool automatic);

} // namespace arachnel::core
