#pragma once

class QDir;
class QJsonObject;
class QString;

namespace arachnel::core {

bool ucOverlayProxyPresent(const QString& executable);
bool syncUcOverlayProxy(const QString& statePath, const QDir& dir, QJsonObject& state, bool needed);
bool removeRecordedUcOverlayProxy(const QDir& dir, const QJsonObject& state);

} // namespace arachnel::core
