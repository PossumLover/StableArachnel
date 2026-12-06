#pragma once

#include <QString>

namespace arachnel::core {

/** Hidden stamp in an install folder: only Arachnel-managed games get this. */
inline constexpr auto kInstallMarkerFileName = ".arachnel";

struct InstallMarker {
    QString id;
    QString sourceId;
    QString version;
    QString uploadDate;
};

QString installMarkerPath(const QString& installPath);
bool hasInstallMarker(const QString& installPath);
InstallMarker readInstallMarker(const QString& installPath);
bool writeInstallMarker(const QString& installPath, const QString& gameId = {},
                        const QString& sourceId = {}, const QString& version = {},
                        const QString& uploadDate = {});

} // namespace arachnel::core
