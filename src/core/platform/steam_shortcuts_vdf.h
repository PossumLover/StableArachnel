#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QVector>

namespace arachnel::core {

// One non-Steam game in Steam's binary userdata/<id>/config/shortcuts.vdf.
struct ShortcutEntry {
    quint32 appId = 0;
    QString appName;
    QString exe;
    QString startDir;
    QString icon;
    QString shortcutPath;
    QString launchOptions;
    QString flatpakAppId;
    QString devkitGameId;
    qint32 isHidden = 0;
    qint32 allowDesktopConfig = 1;
    qint32 allowOverlay = 1;
    qint32 openVr = 0;
    qint32 devkit = 0;
    qint32 devkitOverrideAppId = 0;
    qint32 lastPlayTime = 0;
    QStringList tags;
};

// Every shortcut in a shortcuts.vdf, or none if any part of it cannot be read.
QVector<ShortcutEntry> parseShortcutsVdf(const QByteArray& data);
QByteArray serializeShortcutsVdf(const QVector<ShortcutEntry>& entries);

} // namespace arachnel::core
