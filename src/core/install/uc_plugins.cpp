#include "uc_plugins.h"

#include "game_detection.h"
#include "uc_overlay_proxy.h"
#include "uc_photon_config.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

namespace arachnel::core {
namespace {

constexpr auto kUcPluginsDir = ".sprout-uc-online2-plugins";

struct UcPluginSpec {
    const char* file;
    const char* statePathKey;
    const char* stateHashKey;
    const char* resourcePath;
};

constexpr UcPluginSpec kEosPlugin{
    "EOS_custom.dll", "plugin", "pluginReplacement",
    ":/uc-online2/plugins/EOS_custom.dll"};
constexpr UcPluginSpec kUnityPlugin{
    "unity_auth_bypass.dll", "unityPlugin", "unityPluginReplacement",
    ":/uc-online2/plugins/unity_auth_bypass.dll"};
constexpr UcPluginSpec kPhotonPlugin{
    "photon_universal.dll", "photonPlugin", "photonPluginReplacement",
    ":/uc-online2/plugins/photon_universal.dll"};

QString ucPluginRelativePath(const char* file)
{
    return QString::fromLatin1(kUcPluginsDir) + QLatin1Char('/') + QString::fromLatin1(file);
}

// Validate the plugin folder and file without following links. Returns the
// absolute plugin path even when the file or its folder does not exist yet.
QString validatedUcPluginPath(const QDir& configDir, const char* plugin)
{
    if (!configDir.exists())
        return {};
    const QFileInfo dir(configDir.filePath(QString::fromLatin1(kUcPluginsDir)));
    if (dir.isSymLink())
        return {};
    if (dir.exists() && (!dir.isDir() || dir.canonicalFilePath() != dir.absoluteFilePath()))
        return {};
    const QFileInfo file(dir.absoluteFilePath(), QString::fromLatin1(plugin));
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

QString pluginHash(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(&file))
        return {};
    return QString::fromLatin1(hash.result().toHex());
}

bool savePluginState(const QString& statePath, const QJsonObject& state)
{
    QSaveFile record(statePath);
    const auto json = QJsonDocument(state).toJson();
    return record.open(QIODevice::WriteOnly) && record.write(json) == json.size() && record.commit();
}

bool loadPluginResource(const UcPluginSpec& spec, QByteArray& bytes, QString& hash)
{
    QFile resource(QString::fromLatin1(spec.resourcePath));
    if (!resource.open(QIODevice::ReadOnly))
        return false;
    bytes = resource.readAll();
    if (bytes.isEmpty() || bytes.size() != resource.size() || resource.error() != QFileDevice::NoError)
        return false;
    hash = QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
    return true;
}

bool removeRecordedPluginFile(const UcPluginSpec& spec, const QDir& dir,
                              const QJsonObject& state)
{
    const auto relative = ucPluginRelativePath(spec.file);
    const auto expected = state.value(spec.stateHashKey).toString();
    if (state.value(spec.statePathKey).toString() != relative || expected.isEmpty())
        return true;
    const auto path = validatedUcPluginPath(dir, spec.file);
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

bool syncUcPlugin(const UcPluginSpec& spec, const QString& statePath, const QDir& dir,
                  QJsonObject& state, bool install)
{
    const auto path = validatedUcPluginPath(dir, spec.file);
    if (path.isEmpty())
        return false;
    const auto relative = ucPluginRelativePath(spec.file);
    const bool hadState = state.contains(QString::fromLatin1(spec.statePathKey))
        || state.contains(QString::fromLatin1(spec.stateHashKey));
    if (!install) {
        if (!removeRecordedPluginFile(spec, dir, state))
            return false;
        state.remove(QString::fromLatin1(spec.statePathKey));
        state.remove(QString::fromLatin1(spec.stateHashKey));
        if (state.value(QStringLiteral("pluginFolderCreated")).toBool())
            dir.rmdir(QString::fromLatin1(kUcPluginsDir));
        return !hadState || savePluginState(statePath, state);
    }

    QByteArray bytes;
    QString hash;
    if (!loadPluginResource(spec, bytes, hash))
        return false;
    if (QFileInfo::exists(path)) {
        if (!usablePlugin(path))
            return false;
        const auto current = pluginHash(path);
        if (current == hash) {
            if (state.value(spec.statePathKey).toString() != relative
                || state.value(spec.stateHashKey).toString() != hash) {
                state.insert(QString::fromLatin1(spec.statePathKey), relative);
                state.insert(QString::fromLatin1(spec.stateHashKey), hash);
                return savePluginState(statePath, state);
            }
            return true;
        }
        const auto recordedHash = state.value(spec.stateHashKey).toString();
        if (recordedHash.isEmpty() || current != recordedHash)
            return true; // Preserve user replacements.
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit())
            return false;
        state.insert(QString::fromLatin1(spec.statePathKey), relative);
        state.insert(QString::fromLatin1(spec.stateHashKey), hash);
        return savePluginState(statePath, state);
    }

    // Record ownership before publishing the DLL so interrupted repairs are retryable.
    state.insert(QString::fromLatin1(spec.statePathKey), relative);
    state.insert(QString::fromLatin1(spec.stateHashKey), hash);
    if (!dir.exists(QString::fromLatin1(kUcPluginsDir)))
        state.insert(QStringLiteral("pluginFolderCreated"), true);
    if (!savePluginState(statePath, state))
        return false;
    if (!dir.mkpath(QString::fromLatin1(kUcPluginsDir))
        || validatedUcPluginPath(dir, spec.file) != path || QFileInfo::exists(path))
        return false;
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
}

QDir runtimePluginDirectory(const QString& executable)
{
    const QFileInfo exe(executable);
    QDir dir = exe.dir();
    const auto name = exe.completeBaseName();
    const auto shipping = dir.filePath(name + QStringLiteral("/Binaries/Win64/")
                                       + name + QStringLiteral("-Win64-Shipping.exe"));
    if (QFileInfo(shipping).isFile())
        dir = QFileInfo(shipping).dir();
    return dir;
}

bool ucNeedsEarlyOverlayProxy(const GameDetection& detected, const QString& appId)
{
    // Phasmophobia inventories files beside its executable and aborts on an
    // unrecognised version.dll (upstream's patcher skips it too).
    if (appId == QStringLiteral("739630"))
        return false;
    if (detected.windowsBits != 64 || detected.engine != QStringLiteral("Unity"))
        return false;
    for (const auto& library : detected.steamLibraries) {
        if (library.contains(QStringLiteral("_Data/Plugins/"), Qt::CaseInsensitive))
            return true;
    }
    return false;
}

bool pluginPresent(const QDir& dir, const UcPluginSpec& spec)
{
    return usablePlugin(validatedUcPluginPath(dir, spec.file));
}

} // namespace

bool ucEosPluginPresent(const QString& executable)
{
    return !executable.isEmpty()
        && pluginPresent(runtimePluginDirectory(executable), kEosPlugin);
}

bool ucUnityAuthPluginPresent(const QString& executable)
{
    return !executable.isEmpty()
        && pluginPresent(runtimePluginDirectory(executable), kUnityPlugin);
}

bool ucPhotonPluginPresent(const QString& executable)
{
    return !executable.isEmpty()
        && pluginPresent(runtimePluginDirectory(executable), kPhotonPlugin);
}

QString syncUcPlugins(const QString& statePath, const QDir& appDir, QJsonObject& state,
                      const GameDetection& detected, const ResolvedPhotonConfig& photon)
{
    const bool unity = detected.windowsBits == 64 && detected.engine == QStringLiteral("Unity");
    const bool needsUnityAuth = unity && detected.runtime == QStringLiteral("IL2CPP")
        && detected.unityGamingServices;
    if (!syncUcPlugin(kEosPlugin, statePath, appDir, state, true))
        return QCoreApplication::translate("OfflineMode",
            "Could not update EOS_custom.dll. Check the plugin folder and game permissions.");
    if (!syncUcPlugin(kUnityPlugin, statePath, appDir, state, needsUnityAuth))
        return QCoreApplication::translate("OfflineMode",
            "Could not update unity_auth_bypass.dll. Check the plugin folder and game permissions.");
    if (!syncUcPlugin(kPhotonPlugin, statePath, appDir, state, unity && photon.ready))
        return QCoreApplication::translate("OfflineMode",
            "Could not update photon_universal.dll. Check the plugin folder and game permissions.");
    const auto appId = state.value(QStringLiteral("appId")).toString();
    if (!syncUcOverlayProxy(statePath, appDir, state, ucNeedsEarlyOverlayProxy(detected, appId)))
        return QCoreApplication::translate("OfflineMode",
            "Could not update the UC-ONLINE2 overlay proxy. Check the game folder permissions.");
    return {};
}

bool removeRecordedUcPlugin(const QDir& dir, const QJsonObject& state)
{
    if (!removeRecordedPluginFile(kEosPlugin, dir, state)
        || !removeRecordedPluginFile(kUnityPlugin, dir, state)
        || !removeRecordedPluginFile(kPhotonPlugin, dir, state))
        return false;
    if (state.value(QStringLiteral("pluginFolderCreated")).toBool())
        dir.rmdir(QString::fromLatin1(kUcPluginsDir)); // Keep nonempty directories.
    return true;
}

} // namespace arachnel::core
