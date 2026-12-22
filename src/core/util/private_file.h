#pragma once

#include <QByteArray>
#include <QString>

namespace arachnel::core {

// Owner-only files, additionally protected by the current user's DPAPI key on Windows.
QByteArray readPrivateFile(const QString& path);
bool writePrivateFile(const QString& path, QByteArray bytes);

} // namespace arachnel::core
