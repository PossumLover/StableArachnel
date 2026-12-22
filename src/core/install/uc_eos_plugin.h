#pragma once

class QDir;
class QJsonObject;
class QString;

namespace arachnel::core {

bool ucEosPluginPresent(const QString& executable);
bool ensureUcEosPlugin(const QString& statePath, const QDir& dir, QJsonObject& state);
bool removeRecordedUcPlugin(const QDir& dir, const QJsonObject& state);

} // namespace arachnel::core
