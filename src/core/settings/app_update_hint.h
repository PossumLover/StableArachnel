#pragma once

#include <QString>

namespace arachnel::core {

/**
 * What a Linux user must do to update when Sprout can't replace itself, or empty when it can.
 * `appImagePath` is the AppImage runtime's APPIMAGE (empty for a source build);
 * `replaceable` says whether that file can be swapped in place.
 */
QString linuxManualUpdateHint(const QString& appImagePath, bool replaceable);

} // namespace arachnel::core
