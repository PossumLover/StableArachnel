#include "steam_api_mode.h"

#include "file_utils.h"
#include "online_fix_overlay.h"
#include "unsteam_overlay.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QSaveFile>

namespace arachnel::core {
namespace {

constexpr auto kState = ".sprout-offline.json";
constexpr auto kBackup = ".sprout-offline-original";
constexpr auto kAppId = "steam_appid.txt";
constexpr auto kUcConfig = "union-crax.ini";

QString message(const char* text)
{
    return QCoreApplication::translate("OfflineMode", text);
}

QJsonObject readState(const QDir& root)
{
    QFile file(root.filePath(QString::fromLatin1(kState)));
    if (QFileInfo(file).isSymLink() || !file.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}

QString safeDllPath(const QDir& root, const QString& relative)
{
    if (relative.isEmpty() || QDir::isAbsolutePath(relative)
        || QDir::cleanPath(relative) != relative || relative.startsWith(QStringLiteral("../")))
        return {};
    const QFileInfo file(root.filePath(relative));
    const QString name = file.fileName().toLower();
    if (name != QStringLiteral("steam_api64.dll") && name != QStringLiteral("steam_api.dll"))
        return {};
    const QString canonicalParent = file.dir().canonicalPath();
    if (canonicalParent != file.absolutePath() || file.isSymLink()
        || QFileInfo(file.filePath() + QLatin1String(kBackup)).isSymLink())
        return {};
    return file.absoluteFilePath();
}

QByteArray fileData(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > 32 * 1024 * 1024)
        return {};
    const QByteArray data = file.readAll();
    return file.error() == QFileDevice::NoError ? data : QByteArray();
}

bool save(const QString& path, const QByteArray& data)
{
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.commit();
}

QString digest(const QByteArray& data)
{
    return QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
}

QString dllName(int bits)
{
    return bits == 64 ? QStringLiteral("steam_api64.dll") : QStringLiteral("steam_api.dll");
}

QByteArray ucConfig(const QString& appId)
{
    // Keep the real app and Steam's entitlement and ticket checks in place.
    const QByteArray id = appId.toLatin1();
    return "[Settings]\nAppId=" + id + "\nogAppId=" + id
        + "\nForceOwnership=false\nEmulateTicket=false\nPassthroughTicket=true\n"
          "GetStubbedLol=false\nLocalSaves=true\nPluginsFolder=.sprout-uc-online2-plugins\n";
}

bool isUcMode(const QJsonObject& state)
{
    return state.value(QStringLiteral("mode")).toString() == QStringLiteral("uc-online2");
}

bool restoreUcConfig(const QDir& dir, const QJsonObject& state)
{
    if (!isUcMode(state))
        return true;
    const QString path = dir.filePath(QLatin1String(kUcConfig));
    if (QFileInfo(path).isSymLink())
        return false;
    if (state.contains(QStringLiteral("originalUcConfig")))
        return save(path, QByteArray::fromBase64(
            state.value(QStringLiteral("originalUcConfig")).toString().toLatin1()));
    return !QFileInfo::exists(path) || QFile::remove(path);
}

QString restore(const QDir& root, const QString& statePath, const QJsonObject& state)
{
    const QString dll = safeDllPath(root, state.value(QStringLiteral("dll")).toString());
    if (dll.isEmpty())
        return message("The original Steam API DLL backup is unavailable.");
    const auto original = fileData(dll + QLatin1String(kBackup));
    if (original.isEmpty())
        return message("The original Steam API DLL backup is unavailable.");
    const auto current = fileData(dll);
    const bool usingReplacement = digest(current) == state.value(QStringLiteral("replacement")).toString();
    // A repair or update can replace the offline DLL. Keep the newer game file.
    if ((usingReplacement || !QFileInfo::exists(dll)) && !save(dll, original))
        return message("Could not restore the original Steam API DLL.");

    const QString appIdPath = QFileInfo(dll).dir().filePath(QLatin1String(kAppId));
    if (QFileInfo(appIdPath).isSymLink())
        return message("Could not restore the previous Steam app ID file.");
    if (state.value(QStringLiteral("onlineFix")).toBool()) {
        if (fileData(appIdPath) == state.value(QStringLiteral("appId")).toString().toLatin1()
            && !QFile::remove(appIdPath))
            return message("Could not restore the previous Steam app ID file.");
        QString error;
        if (!setOnlineFixOverlayEnabled(root.path(), true, &error))
            return error;
    }
    if (state.contains(QStringLiteral("originalAppId"))) {
        const auto previous = QByteArray::fromBase64(state.value(QStringLiteral("originalAppId")).toString().toLatin1());
        if (!save(appIdPath, previous))
            return message("Could not restore the previous Steam app ID file.");
    } else if (!state.value(QStringLiteral("onlineFix")).toBool()
               && QFileInfo::exists(appIdPath) && !QFile::remove(appIdPath)) {
        return message("Could not remove the Offline Mode Steam app ID file.");
    }

    if (!restoreUcConfig(QFileInfo(dll).dir(), state))
        return message("Could not restore the previous UC-ONLINE2 configuration.");
    if (!QFile::remove(statePath))
        return message("Could not clear the Offline Mode settings.");
    QFile::remove(dll + QLatin1String(kBackup));
    return {};
}

bool recordUcConfig(QJsonObject& state, const QString& path)
{
    const QFileInfo file(path);
    if (file.isSymLink() || (file.exists() && (!file.isFile() || !file.isReadable()
                                               || file.size() > 1024 * 1024)))
        return false;
    state.insert(QStringLiteral("mode"), QStringLiteral("uc-online2"));
    if (file.exists())
        state.insert(QStringLiteral("originalUcConfig"), QString::fromLatin1(fileData(path).toBase64()));
    return true;
}

QString validateKit(const QDir& root, const QString& executable, const QString& appId,
                    const QString& replacement, SteamApiMode mode)
{
    if (!QFileInfo(replacement).isFile())
        return message("A Steam API DLL is unavailable for this executable.");
    bool validAppId = false;
    const uint numericAppId = appId.toUInt(&validAppId);
    const int bits = peImageBits(executable);
    if (!validAppId || numericAppId == 0 || bits == 0 || peImageBits(replacement) != bits)
        return message("Choose a Steam API DLL that matches the game's Windows executable.");
    if (detectUnsteamOverlay(root.path()).enabled)
        return message("Turn off Unsteam before changing the compatibility mode.");
    const auto directory = QFileInfo(executable).canonicalPath();
    const auto relative = root.relativeFilePath(directory + u'/' + dllName(bits));
    if (directory.isEmpty() || safeDllPath(root, relative).isEmpty())
        return message("Could not safely back up the game's existing Steam API files.");
    if (mode == SteamApiMode::UcOnline2) {
        QJsonObject probe;
        if (!recordUcConfig(probe, QDir(directory).filePath(QLatin1String(kUcConfig))))
            return message("Could not back up the existing UC-ONLINE2 configuration.");
    }
    return {};
}

QString enableSteamApiMode(const QDir& root, const QString& statePath, const QString& executable,
                           const QString& appId, const QString& replacement, SteamApiMode mode)
{
    const QFileInfo exe(executable);
    const int bits = peImageBits(executable);
    const QString relative = root.relativeFilePath(exe.canonicalPath() + u'/' + dllName(bits));
    const QString dll = safeDllPath(root, relative);
    if (dll.isEmpty())
        return message("Could not safely back up the game's existing Steam API files.");
    const QString backup = dll + QLatin1String(kBackup);
    const QString appIdPath = exe.dir().filePath(QLatin1String(kAppId));
    const QByteArray original = fileData(dll);
    const QByteArray incoming = fileData(replacement);
    if (original.isEmpty() || incoming.isEmpty() || QFileInfo(appIdPath).isSymLink())
        return message("Could not safely back up the game's existing Steam API files.");
    // An interruption after writing the backup but before saving state leaves an
    // orphan backup. Reuse it only if the original file is still intact.
    const bool backedUp = QFileInfo::exists(backup);
    if (backedUp && fileData(backup) != original)
        return message("Could not safely back up the game's existing Steam API files.");

    const bool online = detectOnlineFixOverlay(root.path()).enabled;
    QJsonObject state{{QStringLiteral("dll"), relative}, {QStringLiteral("replacement"), digest(incoming)},
                      {QStringLiteral("appId"), appId}, {QStringLiteral("onlineFix"), online}};
    if (QFileInfo::exists(appIdPath))
        state.insert(QStringLiteral("originalAppId"), QString::fromLatin1(fileData(appIdPath).toBase64()));
    const QString configPath = exe.dir().filePath(QLatin1String(kUcConfig));
    if (mode == SteamApiMode::UcOnline2 && !recordUcConfig(state, configPath))
        return message("Could not back up the existing UC-ONLINE2 configuration.");
    if (!backedUp && !save(backup, original))
        return message("Could not back up the original Steam API DLL.");
    if (!save(statePath, QJsonDocument(state).toJson())) {
        if (!backedUp)
            QFile::remove(backup);
        return message("Could not save the Offline Mode settings.");
    }

    QString error;
    if ((!online || setOnlineFixOverlayEnabled(root.path(), false, &error))
        && save(dll, incoming) && save(appIdPath, appId.toLatin1())
        && (mode != SteamApiMode::UcOnline2 || save(configPath, ucConfig(appId))))
        return {};
    const QString restoreError = restore(root, statePath, state);
    if (!restoreError.isEmpty())
        return restoreError;
    return error.isEmpty() ? message("Could not install the Offline Mode DLL.") : error;
}

} // namespace

QString bundledSteamApiDll(SteamApiMode mode, const QString& executable)
{
    const int bits = peImageBits(executable);
    if (mode == SteamApiMode::Original || (bits != 32 && bits != 64))
        return {};
    const QString prefix = mode == SteamApiMode::UcOnline2 ? QStringLiteral(":/uc-online2")
                                                           : QStringLiteral(":/offline-mode");
    return prefix + (bits == 64 ? QStringLiteral("/x64/") : QStringLiteral("/x86/")) + dllName(bits);
}

SteamApiMode installedSteamApiMode(const QString& installPath)
{
    if (installPath.isEmpty())
        return SteamApiMode::Original;
    const QDir root(installPath);
    const QFileInfo state(root.filePath(QLatin1String(kState)));
    if (!state.exists() && !state.isSymLink())
        return SteamApiMode::Original;
    return isUcMode(readState(root)) ? SteamApiMode::UcOnline2 : SteamApiMode::Offline;
}

QString activeSteamApiDll(const QString& installPath, const QString& executable)
{
    if (installedSteamApiMode(installPath) == SteamApiMode::Original)
        return {};
    const QDir root(QFileInfo(installPath).canonicalFilePath());
    const auto state = readState(root);
    const QString dll = safeDllPath(root, state.value(QStringLiteral("dll")).toString());
    const QFileInfo exe(executable);
    if (dll.isEmpty() || QFileInfo(dll).absolutePath() != exe.canonicalPath()
        || QFileInfo(dll).fileName() != dllName(peImageBits(executable)))
        return {};
    const QString appIdPath = exe.dir().filePath(QLatin1String(kAppId));
    if (QFileInfo(appIdPath).isSymLink()
        || fileData(appIdPath) != state.value(QStringLiteral("appId")).toString().toLatin1()
        || digest(fileData(dll)) != state.value(QStringLiteral("replacement")).toString())
        return {};
    if (isUcMode(state)) {
        const QString config = exe.dir().filePath(QLatin1String(kUcConfig));
        if (QFileInfo(config).isSymLink()
            || fileData(config) != ucConfig(state.value(QStringLiteral("appId")).toString()))
            return {};
    }
    return dll;
}

QString changeSteamApiMode(const QString& installPath, const QString& executable,
                           const QString& appId, const QString& replacement, SteamApiMode mode)
{
    const QString canonical = QFileInfo(installPath).canonicalFilePath();
    if (canonical.isEmpty() || !QFileInfo(canonical).isDir())
        return message("The game installation is unavailable.");
    const QDir root(canonical);
    const QString statePath = root.filePath(QLatin1String(kState));
    QLockFile lock(statePath + QStringLiteral(".lock"));
    if (!lock.tryLock())
        return message("Offline Mode is already being changed for this game.");
    const auto installed = installedSteamApiMode(canonical);
    if (mode != SteamApiMode::Original) {
        const QString error = validateKit(root, executable, appId, replacement, mode);
        if (!error.isEmpty())
            return error;
    }
    if (installed != SteamApiMode::Original) {
        const QString error = restore(root, statePath, readState(root));
        if (!error.isEmpty())
            return error;
    }
    if (mode == SteamApiMode::Original)
        return {};
    return enableSteamApiMode(root, statePath, executable, appId, replacement, mode);
}

} // namespace arachnel::core
