#include "app_update_hint.h"

#include <QCoreApplication>

namespace arachnel::core {

QString linuxManualUpdateHint(const QString& appImagePath, bool replaceable)
{
    if (appImagePath.isEmpty()) {
        return QCoreApplication::translate(
            "Core", "This copy of Sprout was built from source, so it can't update itself. "
                    "To update, pull the latest code and rebuild.");
    }
    if (!replaceable) {
        return QCoreApplication::translate(
            "Core", "Sprout can't replace its AppImage because its folder is read-only. "
                    "Download the new AppImage from the release page.");
    }
    return {};
}

} // namespace arachnel::core
