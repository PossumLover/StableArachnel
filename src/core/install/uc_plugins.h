#pragma once

class QDir;
class QJsonObject;
class QString;

namespace arachnel::core {

struct GameDetection;
struct ResolvedPhotonConfig;

bool ucEosPluginPresent(const QString& executable);
bool ucUnityAuthPluginPresent(const QString& executable);
bool ucPhotonPluginPresent(const QString& executable);
QString syncUcPlugins(const QString& statePath, const QDir& appDir, QJsonObject& state,
                      const GameDetection& detected, const ResolvedPhotonConfig& photon);
bool removeRecordedUcPlugin(const QDir& dir, const QJsonObject& state);

} // namespace arachnel::core
