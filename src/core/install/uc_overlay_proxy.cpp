#include "uc_overlay_proxy.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

namespace arachnel::core {
namespace {

constexpr auto kProxyName = "version.dll";
constexpr auto kProxyResource = ":/uc-online2/plugins/overlay_proxy.dll";
constexpr auto kStatePathKey = "overlayProxy";
constexpr auto kStateHashKey = "overlayProxyReplacement";

QString proxyRelativePath()
{
    return QString::fromLatin1(kProxyName);
}

QString validatedProxyPath(const QDir& dir)
{
    if (!dir.exists())
        return {};
    const QFileInfo file(dir.filePath(proxyRelativePath()));
    if (file.isSymLink()
        || (file.exists() && (!file.isFile() || file.canonicalPath() != dir.canonicalPath())))
        return {};
    return file.absoluteFilePath();
}

bool usableFile(const QString& path)
{
    const QFileInfo file(path);
    return !path.isEmpty() && file.isReadable() && file.size() > 0;
}

QString fileHash(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(&file))
        return {};
    return QString::fromLatin1(hash.result().toHex());
}

bool saveProxyState(const QString& statePath, const QJsonObject& state)
{
    QSaveFile record(statePath);
    const auto json = QJsonDocument(state).toJson();
    return record.open(QIODevice::WriteOnly) && record.write(json) == json.size() && record.commit();
}

bool loadProxyResource(QByteArray& bytes, QString& hash)
{
    QFile resource(QString::fromLatin1(kProxyResource));
    if (!resource.open(QIODevice::ReadOnly))
        return false;
    bytes = resource.readAll();
    if (bytes.isEmpty() || bytes.size() != resource.size() || resource.error() != QFileDevice::NoError)
        return false;
    hash = QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
    return true;
}

void rememberProxy(QJsonObject& state, const QString& hash)
{
    state.insert(QString::fromLatin1(kStatePathKey), proxyRelativePath());
    state.insert(QString::fromLatin1(kStateHashKey), hash);
}

bool removeSyncedProxy(const QString& statePath, const QString& path, QJsonObject& state,
                       const QString& recordedHash)
{
    QFile file(path);
    if (file.exists()) {
        if (!file.open(QIODevice::ReadOnly))
            return false;
        QCryptographicHash hash(QCryptographicHash::Sha256);
        if (!hash.addData(&file))
            return false;
        file.close();
        if (QString::fromLatin1(hash.result().toHex()) == recordedHash && !file.remove())
            return false;
    }
    state.remove(QString::fromLatin1(kStatePathKey));
    state.remove(QString::fromLatin1(kStateHashKey));
    return saveProxyState(statePath, state);
}

bool installSyncedProxy(const QString& statePath, const QString& path, QJsonObject& state,
                        bool recorded, const QString& recordedHash)
{
    QByteArray bytes;
    QString hash;
    if (!loadProxyResource(bytes, hash))
        return false;
    if (QFileInfo::exists(path)) {
        if (!usableFile(path))
            return false;
        const auto current = fileHash(path);
        if (current == hash) {
            if (recorded && recordedHash == hash)
                return true;
            rememberProxy(state, hash);
            return saveProxyState(statePath, state);
        }
        if (!recorded || current != recordedHash)
            return true; // Preserve an existing proxy or user replacement.
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit())
            return false;
        rememberProxy(state, hash);
        return saveProxyState(statePath, state);
    }
    rememberProxy(state, hash);
    if (!saveProxyState(statePath, state))
        return false;
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
}

} // namespace

bool ucOverlayProxyPresent(const QString& executable)
{
    if (executable.isEmpty())
        return false;
    return usableFile(validatedProxyPath(QFileInfo(executable).dir()));
}

bool syncUcOverlayProxy(const QString& statePath, const QDir& dir, QJsonObject& state, bool needed)
{
    const auto path = validatedProxyPath(dir);
    if (path.isEmpty())
        return false;
    const auto recordedHash = state.value(QString::fromLatin1(kStateHashKey)).toString();
    const bool recorded = state.value(QString::fromLatin1(kStatePathKey)).toString()
        == proxyRelativePath() && !recordedHash.isEmpty();
    if (!needed) {
        if (!recorded)
            return true;
        return removeSyncedProxy(statePath, path, state, recordedHash);
    }
    return installSyncedProxy(statePath, path, state, recorded, recordedHash);
}

bool removeRecordedUcOverlayProxy(const QDir& dir, const QJsonObject& state)
{
    const auto relative = state.value(QString::fromLatin1(kStatePathKey)).toString();
    const auto expected = state.value(QString::fromLatin1(kStateHashKey)).toString();
    if (relative != proxyRelativePath() || expected.isEmpty())
        return true;
    const auto path = validatedProxyPath(dir);
    if (path.isEmpty())
        return false;
    QFile file(path);
    if (!file.exists())
        return true;
    if (!file.open(QIODevice::ReadOnly))
        return false;
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(&file))
        return false;
    file.close();
    if (QString::fromLatin1(hash.result().toHex()) != expected)
        return true; // Preserve user replacements.
    return file.remove();
}

} // namespace arachnel::core
