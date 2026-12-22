#include "uc_eos_plugin.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

namespace arachnel::core {
namespace {

constexpr auto kUcPluginsDir = ".sprout-uc-online2-plugins";
constexpr auto kUcEosPlugin = "EOS_custom.dll";

QString ucPluginRelativePath()
{
    return QString::fromLatin1(kUcPluginsDir) + QLatin1Char('/') + QString::fromLatin1(kUcEosPlugin);
}

// Validate the plugin folder and file without following links. Returns the
// absolute plugin path even when the file or its folder does not exist yet.
QString validatedUcPluginPath(const QDir& configDir)
{
    if (!configDir.exists())
        return {};
    const QFileInfo dir(configDir.filePath(QString::fromLatin1(kUcPluginsDir)));
    if (dir.isSymLink())
        return {};
    if (dir.exists() && (!dir.isDir() || dir.canonicalFilePath() != dir.absoluteFilePath()))
        return {};
    const QFileInfo file(dir.absoluteFilePath(), QString::fromLatin1(kUcEosPlugin));
    if (file.isSymLink()
        || (file.exists() && (!file.isFile() || file.canonicalPath() != dir.absoluteFilePath())))
        return {};
    return file.absoluteFilePath();
}

bool usablePlugin(const QString& path)
{
    const QFileInfo file(path);
    return !path.isEmpty() && file.isReadable() && file.size() > 0;
}

} // namespace

bool ucEosPluginPresent(const QString& executable)
{
    return !executable.isEmpty() && usablePlugin(validatedUcPluginPath(QFileInfo(executable).dir()));
}

bool ensureUcEosPlugin(const QString& statePath, const QDir& dir, QJsonObject& state)
{
    const auto path = validatedUcPluginPath(dir);
    if (path.isEmpty())
        return false;
    if (QFileInfo::exists(path))
        return usablePlugin(path);

    QFile resource(QStringLiteral(":/uc-online2/plugins/EOS_custom.dll"));
    if (!resource.open(QIODevice::ReadOnly))
        return false;
    const auto bytes = resource.readAll();
    if (bytes.isEmpty() || bytes.size() != resource.size() || resource.error() != QFileDevice::NoError)
        return false;

    // Record ownership before publishing the DLL so interrupted repairs are retryable.
    const auto folder = QString::fromLatin1(kUcPluginsDir);
    const auto hash = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex();
    state.insert(QStringLiteral("plugin"), ucPluginRelativePath());
    state.insert(QStringLiteral("pluginReplacement"), QString::fromLatin1(hash));
    if (!dir.exists(folder))
        state.insert(QStringLiteral("pluginFolderCreated"), true);
    QSaveFile record(statePath);
    const auto json = QJsonDocument(state).toJson();
    if (!record.open(QIODevice::WriteOnly) || record.write(json) != json.size() || !record.commit())
        return false;
    if (!dir.mkpath(folder) || validatedUcPluginPath(dir) != path || QFileInfo::exists(path))
        return false;
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
}

bool removeRecordedUcPlugin(const QDir& dir, const QJsonObject& state)
{
    const auto expected = state.value(QStringLiteral("pluginReplacement")).toString();
    if (state.value(QStringLiteral("plugin")).toString() != ucPluginRelativePath() || expected.isEmpty())
        return true;
    const auto path = validatedUcPluginPath(dir);
    if (path.isEmpty())
        return false;
    QFile file(path);
    if (file.exists()) {
        if (!file.open(QIODevice::ReadOnly))
            return false;
        QCryptographicHash hash(QCryptographicHash::Sha256);
        if (!hash.addData(&file))
            return false;
        file.close();
        if (QString::fromLatin1(hash.result().toHex()) != expected)
            return true; // Preserve user replacements.
        if (!file.remove())
            return false;
    }
    if (state.value(QStringLiteral("pluginFolderCreated")).toBool())
        dir.rmdir(QString::fromLatin1(kUcPluginsDir)); // Keep nonempty directories.
    return true;
}

} // namespace arachnel::core
