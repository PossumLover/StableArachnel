#pragma once

#include <QString>

namespace arachnel::core {

inline bool artituxRequested(const QString& mode, bool flagged, bool enabled)
{
    const QString normalized = mode.trimmed().toLower();
    if (normalized == QStringLiteral("on"))
        return true;
    if (normalized == QStringLiteral("off"))
        return false;
    return enabled && flagged;
}

} // namespace arachnel::core
