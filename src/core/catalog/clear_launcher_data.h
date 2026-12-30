#pragma once

#include <QDir>
#include <QFile>
#include <QFileInfo>

namespace arachnel::core {

inline bool insideLauncherData(const QString& root, const QString& path)
{
    if (path.isEmpty())
        return false;
    const auto within = [](const QString& base, const QString& file) {
        return !base.isEmpty() && (file.compare(base, Qt::CaseInsensitive) == 0
            || file.startsWith(base + QLatin1Char('/'), Qt::CaseInsensitive));
    };
    const QFileInfo data(root), entry(path);
    return within(data.absoluteFilePath(), entry.absoluteFilePath())
        || within(data.canonicalFilePath(), entry.canonicalFilePath());
}

inline bool clearLauncherData(const QString& path)
{
    const QDir dir(path);
    if (path.isEmpty() || !dir.isAbsolute() || dir.isRoot())
        return false;
    if (!dir.exists())
        return true;
    if (!dir.isReadable())
        return false;

    // Proton prefixes may contain saves. Backups may hold the only copy of original game files.
    const auto entries = dir.entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::System
                                           | QDir::NoDotAndDotDot);
    for (const QFileInfo& entry : entries) {
        if (entry.fileName().compare(QStringLiteral("compatdata"), Qt::CaseInsensitive) == 0
            || entry.fileName().compare(QStringLiteral("backups"), Qt::CaseInsensitive) == 0)
            continue;
        const QString file = entry.absoluteFilePath();
        if (entry.isDir() && !entry.isSymLink() && !entry.isJunction()) {
            if (!QDir(file).removeRecursively())
                return false;
        } else if (!QFile::remove(file)) {
            return false;
        }
    }
    return true;
}

} // namespace arachnel::core
