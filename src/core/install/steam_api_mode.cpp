#include "steam_api_mode.h"

#include "file_utils.h"
#include "online_fix_overlay.h"
#include "unsteam_overlay.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QSaveFile>

namespace arachnel::core {
namespace {

constexpr auto kBackup = ".sprout-offline-original";
constexpr auto kAppId = "steam_appid.txt";
constexpr auto kUcConfig = "union-crax.ini";

QString message(const char* text)
{
    return QCoreApplication::translate("OfflineMode", text);
}

QJsonObject readState(const QDir& root)
{
    QFile file(root.filePath(QString::fromLatin1(kSteamApiModeState)));
    if (QFileInfo(file).isSymLink() || !file.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}

QString safeDllPath(const QDir& root, const QString& relative)
{
    if (relative.isEmpty() || QDir::isAbsolutePath(relative) || relative.contains(u'\\')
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
    if (file.error() != QFileDevice::NoError || data.size() != file.size())
        return {};
    // A valid empty file must remain distinguishable from a read error.
    return data.isEmpty() ? QByteArray("") : data;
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

QByteArray ucConfig(const QString& appId, bool overlay = true, bool legacy = false)
{
    // The multiplayer ID is separate from the game that owns the install and saves.
    const QByteArray id = appId.toLatin1();
    const QByteArray multiplayer = legacy ? id : QByteArray(kUcMultiplayerId);
    return "[Settings]\nAppId=" + multiplayer + "\nogAppId=" + id
        + "\nForceOwnership=false\nEmulateTicket=false\nPassthroughTicket=true\n"
          "GetStubbedLol=false\nLocalSaves=true\nPluginsFolder=.sprout-uc-online2-plugins\n"
        + (overlay ? "LoadOverlay=yes\n" : "LoadOverlay=no\n");
}

std::optional<bool> readOverlay(const QString& path, const QString& appId)
{
    if (QFileInfo(path).isSymLink() || QFileInfo(path).size() > 4096)
        return std::nullopt;
    const auto bytes = fileData(path);
    // Accept only exact Sprout templates, including pre-Spacewar previews.
    for (const bool legacy : {false, true}) {
        const auto enabled = ucConfig(appId, true, legacy);
        if (bytes == enabled || bytes == enabled.first(enabled.lastIndexOf("LoadOverlay=")))
            return true;
        if (bytes == ucConfig(appId, false, legacy))
            return false;
    }
    return std::nullopt;
}

bool isUcMode(const QJsonObject& state)
{
    return state.value(QStringLiteral("mode")).toString() == QStringLiteral("uc-online2");
}

// Both IDs are valid during an interrupted migration. Offline always uses the game ID.
bool managedId(const QJsonObject& state, const QByteArray& value)
{
    return value == state.value(QStringLiteral("appId")).toString().toLatin1()
        || (isUcMode(state) && value == kUcMultiplayerId);
}

// Older Offline Mode and UC installs always put all three files together.
QString configDirectory(const QDir& root, const QJsonObject& state, const QString& dll)
{
    if (!state.contains(QStringLiteral("executable")))
        return QFileInfo(dll).absolutePath();
    const auto relative = state.value(QStringLiteral("executable")).toString();
    if (relative.isEmpty() || QDir::isAbsolutePath(relative) || QDir::cleanPath(relative) != relative
        || relative.startsWith(QStringLiteral("../")) || relative.contains(u'\\'))
        return {};
    const QFileInfo exe(root.filePath(relative));
    if (exe.isSymLink() || exe.canonicalPath() != exe.absolutePath())
        return {};
    return exe.absolutePath();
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

// Preserve edits made by a game, repair tool or user while a mode was active.
// Use a stable suffix so retrying a failed restore does not create duplicates.
bool preserveEdits(const QString& path, const QByteArray& generated,
                   const QJsonValue& previous, bool appId = false)
{
    const QFileInfo file(path);
    if (file.isSymLink())
        return false;
    if (!file.exists())
        return true;
    const auto current = fileData(path);
    if (current.isNull())
        return false;
    if ((appId ? current.trimmed() : current) == generated
        || (previous.isString() && current.toBase64() == previous.toString().toLatin1()))
        return true;
    const QString copy = path + QStringLiteral(".sprout-edited-") + digest(current).left(12);
    if (QFileInfo(copy).isSymLink())
        return false;
    if (QFileInfo::exists(copy)) {
        const auto existing = fileData(copy);
        return !existing.isNull() && existing == current;
    }
    return QFile::copy(path, copy);
}

bool preserveAppIdEdits(const QString& path, const QJsonObject& state)
{
    if (QFileInfo(path).isSymLink())
        return false;
    if (managedId(state, fileData(path).trimmed()))
        return true;
    return preserveEdits(path, state.value(QStringLiteral("appId")).toString().toLatin1(),
                         state.value(QStringLiteral("originalAppId")), true);
}

QString restore(const QDir& root, const QString& statePath, const QJsonObject& state)
{
    const QString dll = safeDllPath(root, state.value(QStringLiteral("dll")).toString());
    if (dll.isEmpty())
        return message("The original Steam API DLL backup is unavailable.");
    const auto directory = isUcMode(state) ? configDirectory(root, state, dll) : QFileInfo(dll).absolutePath();
    const auto original = fileData(dll + QLatin1String(kBackup));
    if (directory.isEmpty() || original.isEmpty()
        || (state.contains(QStringLiteral("originalHash"))
            && digest(original) != state.value(QStringLiteral("originalHash")).toString()))
        return message("The original Steam API DLL backup is unavailable.");
    const QDir configDir(directory);
    const QString appIdPath = configDir.filePath(QLatin1String(kAppId));
    const QString id = state.value(QStringLiteral("appId")).toString();
    if (!preserveAppIdEdits(appIdPath, state))
        return message("Could not restore the previous Steam app ID file.");
    if (isUcMode(state)) {
        const auto path = configDir.filePath(QLatin1String(kUcConfig));
        if (!readOverlay(path, id).has_value()
            && !preserveEdits(path, ucConfig(id), state.value(QStringLiteral("originalUcConfig"))))
            return message("Could not restore the previous UC-ONLINE2 configuration.");
    }
    const auto current = fileData(dll);
    const bool usingReplacement = digest(current) == state.value(QStringLiteral("replacement")).toString();
    // A repair or update can replace the offline DLL. Keep the newer game file.
    if ((usingReplacement || !QFileInfo::exists(dll)) && !save(dll, original))
        return message("Could not restore the original Steam API DLL.");

    if (state.value(QStringLiteral("onlineFix")).toBool()) {
        if (QFileInfo::exists(appIdPath) && !QFile::remove(appIdPath))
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
        return message("Could not remove the temporary Steam app ID file.");
    }

    if (!restoreUcConfig(configDir, state))
        return message("Could not restore the previous UC-ONLINE2 configuration.");
    if (!QFile::remove(statePath))
        return message("Could not clear the compatibility settings.");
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
    if (file.exists()) {
        const auto previous = fileData(path);
        if (previous.isNull())
            return false;
        state.insert(QStringLiteral("originalUcConfig"), QString::fromLatin1(previous.toBase64()));
    }
    return true;
}

// A packaged Unreal game can have a bootstrap EXE and a duplicate Steam DLL
// at the root. Its shipping process loads the versioned engine SDK directly.
QString unrealSteamLibrary(const QDir& root, const QFileInfo& exe)
{
    if (exe.canonicalPath() != root.path())
        return {};
    const auto name = exe.completeBaseName();
    const auto shipping = root.filePath(name + QStringLiteral("/Binaries/Win64/")
                                        + name + QStringLiteral("-Win64-Shipping.exe"));
    if (!QFileInfo(shipping).isFile() || peImageBits(shipping) != 64)
        return {};
    const QDir sdk(root.filePath(QStringLiteral("Engine/Binaries/ThirdParty/Steamworks")));
    const auto versions = sdk.entryList({QStringLiteral("Steamv*")}, QDir::Dirs | QDir::NoSymLinks);
    if (versions.size() != 1)
        return {};
    const auto path = sdk.filePath(versions.first() + QStringLiteral("/Win64/steam_api64.dll"));
    const auto dll = safeDllPath(root, root.relativeFilePath(path));
    return !dll.isEmpty() && peImageBits(dll) == 64 ? dll : QString();
}

// Offline Mode prefers the shallowest match. UC requires a unique fallback.
QString locateDll(const QDir& root, const QString& adjacent, int bits, SteamApiMode mode)
{
    if (QFileInfo::exists(adjacent))
        return peImageBits(adjacent) == bits ? adjacent : QString();
    QString match;
    qsizetype bestDepth = 0;
    QDirIterator it(root.path(), {dllName(bits)}, QDir::Files | QDir::NoSymLinks,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const auto candidate = safeDllPath(root, root.relativeFilePath(it.next()));
        if (candidate.isEmpty() || peImageBits(candidate) != bits)
            continue;
        if (!match.isEmpty() && mode == SteamApiMode::UcOnline2)
            return {};
        const auto depth = root.relativeFilePath(candidate).count(u'/');
        if (match.isEmpty() || depth < bestDepth || (depth == bestDepth && candidate < match)) {
            match = candidate;
            bestDepth = depth;
        }
    }
    return match;
}

QString validateKit(const QDir& root, const QString& executable, const QString& appId,
                    const QString& replacement, SteamApiMode mode, QString& dll)
{
    if (!QFileInfo(replacement).isFile() || fileData(replacement).isEmpty())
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
    const QString adjacent = safeDllPath(root, relative);
    if (directory.isEmpty() || adjacent.isEmpty() || QFileInfo(executable).isSymLink())
        return message("Could not safely back up the game's existing Steam API files.");
    if (mode == SteamApiMode::UcOnline2 && bits == 64)
        dll = unrealSteamLibrary(root, QFileInfo(executable));
    if (dll.isEmpty())
        dll = locateDll(root, adjacent, bits, mode);
    if (dll.isEmpty() && mode == SteamApiMode::Offline)
        return message("This game has no %1 for Offline Mode to replace.").arg(dllName(bits));
    if (dll.isEmpty())
        return message("Could not identify a unique matching Steam API DLL. Check the selected game executable.");
    if (mode == SteamApiMode::UcOnline2) {
        QJsonObject probe;
        if (!recordUcConfig(probe, QDir(directory).filePath(QLatin1String(kUcConfig))))
            return message("Could not back up the existing UC-ONLINE2 configuration.");
    }
    return {};
}

QString enableSteamApiMode(const QDir& root, const QString& statePath, const QString& executable,
                           const QString& appId, const QString& replacement, SteamApiMode mode,
                           const QString& dll)
{
    const QFileInfo exe(executable);
    const QString relative = root.relativeFilePath(dll);
    if (safeDllPath(root, relative).isEmpty())
        return message("Could not safely back up the game's existing Steam API files.");
    const QString backup = dll + QLatin1String(kBackup);
    const QDir appDir = mode == SteamApiMode::Offline ? QFileInfo(dll).dir() : exe.dir();
    const QString appIdPath = appDir.filePath(QLatin1String(kAppId));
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
    state.insert(QStringLiteral("executable"), root.relativeFilePath(exe.canonicalFilePath()));
    state.insert(QStringLiteral("originalHash"), digest(original));
    if (QFileInfo::exists(appIdPath)) {
        const auto previous = fileData(appIdPath);
        if (previous.isNull())
            return message("Could not safely back up the game's existing Steam API files.");
        state.insert(QStringLiteral("originalAppId"), QString::fromLatin1(previous.toBase64()));
    }
    const QString configPath = exe.dir().filePath(QLatin1String(kUcConfig));
    if (mode == SteamApiMode::UcOnline2 && !recordUcConfig(state, configPath))
        return message("Could not back up the existing UC-ONLINE2 configuration.");
    if (!backedUp && !save(backup, original))
        return message("Could not back up the original Steam API DLL.");
    if (!save(statePath, QJsonDocument(state).toJson())) {
        if (!backedUp)
            QFile::remove(backup);
        return message("Could not save the compatibility settings.");
    }

    QString error;
    if ((!online || setOnlineFixOverlayEnabled(root.path(), false, &error))
        && save(dll, incoming)
        && save(appIdPath, isUcMode(state) ? QByteArray(kUcMultiplayerId) : appId.toLatin1())
        && (mode != SteamApiMode::UcOnline2 || save(configPath, ucConfig(appId))))
        return {};
    const QString restoreError = restore(root, statePath, state);
    if (!restoreError.isEmpty())
        return restoreError;
    return error.isEmpty() ? message("Could not install the compatibility files.") : error;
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
    const QFileInfo state(root.filePath(QLatin1String(kSteamApiModeState)));
    if (!state.exists() && !state.isSymLink())
        return SteamApiMode::Original;
    return isUcMode(readState(root)) ? SteamApiMode::UcOnline2 : SteamApiMode::Offline;
}

static std::optional<bool> ucOverlaySetting(const QString& installPath, std::optional<bool> requested)
{
    const auto canonical = QFileInfo(installPath).canonicalFilePath();
    if (installPath.isEmpty() || canonical.isEmpty())
        return std::nullopt;
    const QDir root(canonical);
    QLockFile lock(root.filePath(QLatin1String(kSteamApiModeState)) + QStringLiteral(".lock"));
    if (requested.has_value() && !lock.tryLock())
        return std::nullopt;
    const auto state = readState(root);
    if (!isUcMode(state))
        return std::nullopt;
    const auto dll = safeDllPath(root, state.value(QStringLiteral("dll")).toString());
    const auto dir = configDirectory(root, state, dll);
    if (dll.isEmpty() || dir.isEmpty())
        return std::nullopt;
    const auto path = QDir(dir).filePath(QLatin1String(kUcConfig));
    const auto id = state.value(QStringLiteral("appId")).toString();
    const auto current = readOverlay(path, id);
    if (!requested.has_value() || !current.has_value() || current == requested)
        return current;
    if (!save(path, ucConfig(id, *requested)))
        return std::nullopt;
    return requested;
}

std::optional<bool> ucSteamOverlay(const QString& installPath)
{
    return ucOverlaySetting(installPath, std::nullopt);
}

bool setUcSteamOverlay(const QString& installPath, bool enabled)
{
    return ucOverlaySetting(installPath, enabled).has_value();
}

bool prepareUcMultiplayer(const QString& installPath, const QString& gameId)
{
    const auto canonical = QFileInfo(installPath).canonicalFilePath();
    if (canonical.isEmpty() || gameId.isEmpty())
        return false;
    const QDir root(canonical);
    QLockFile lock(root.filePath(QLatin1String(kSteamApiModeState)) + QStringLiteral(".lock"));
    if (!lock.tryLock())
        return false;
    const auto state = readState(root);
    if (!isUcMode(state) || state.value(QStringLiteral("appId")).toString() != gameId)
        return false;
    const auto appFile = managedSteamAppIdFile(canonical);
    if (appFile.isEmpty())
        return false;
    const auto id = fileData(appFile).trimmed();
    const auto ini = QFileInfo(appFile).dir().filePath(QLatin1String(kUcConfig));
    const auto overlay = readOverlay(ini, gameId);
    if (!managedId(state, id) || !overlay.has_value())
        return false;

    // Repair a bootstrapper selected by earlier releases only when both original
    // libraries are identical. Reuse the normal restore/install path under this lock.
    if (state.value(QStringLiteral("dll")).toString() == dllName(64)) {
        const auto exe = managedSteamExecutable(canonical);
        const auto engine = exe.isEmpty() ? QString() : unrealSteamLibrary(root, QFileInfo(exe));
        if (!engine.isEmpty() && digest(fileData(engine)) == state.value(QStringLiteral("originalHash")).toString()) {
            const auto kit = bundledSteamApiDll(SteamApiMode::UcOnline2, exe);
            const auto statePath = root.filePath(QLatin1String(kSteamApiModeState));
            QString target;
            if (activeSteamApiDll(canonical, exe).isEmpty()
                || QFileInfo::exists(engine + QLatin1String(kBackup))
                || !validateKit(root, exe, gameId, kit, SteamApiMode::UcOnline2, target).isEmpty()
                || target != engine || !restore(root, statePath, state).isEmpty()
                || !enableSteamApiMode(root, statePath, exe, gameId, kit, SteamApiMode::UcOnline2, engine).isEmpty())
                return false;
        }
    }

    // Each atomic write is safe to retry. Leave the original restore records untouched.
    const auto desired = ucConfig(gameId, *overlay);
    if (fileData(ini) != desired && !save(ini, desired))
        return false;
    return id == kUcMultiplayerId || save(appFile, QByteArray(kUcMultiplayerId));
}

QString managedSteamAppIdFile(const QString& installPath)
{
    if (installPath.isEmpty() || !QDir(installPath).exists(QLatin1String(kSteamApiModeState)))
        return {};
    const QDir root(QFileInfo(installPath).canonicalFilePath());
    const auto state = readState(root);
    const QString dll = safeDllPath(root, state.value(QStringLiteral("dll")).toString());
    if (dll.isEmpty())
        return {};
    const auto dir = isUcMode(state) ? configDirectory(root, state, dll) : QFileInfo(dll).absolutePath();
    if (dir.isEmpty())
        return {};
    const QFileInfo appId{QDir(dir), QStringLiteral("steam_appid.txt")};
    return appId.isSymLink() ? QString() : appId.absoluteFilePath();
}

QString managedSteamExecutable(const QString& installPath)
{
    if (installPath.isEmpty())
        return {};
    const QDir root(QFileInfo(installPath).canonicalFilePath());
    const auto state = readState(root);
    const auto relative = state.value(QStringLiteral("executable")).toString();
    if (relative.isEmpty() || configDirectory(root, state, {}).isEmpty())
        return {};
    return root.filePath(relative);
}

QString activeSteamApiDll(const QString& installPath, const QString& executable)
{
    if (installedSteamApiMode(installPath) == SteamApiMode::Original)
        return {};
    const QDir root(QFileInfo(installPath).canonicalFilePath());
    const auto state = readState(root);
    const QString dll = safeDllPath(root, state.value(QStringLiteral("dll")).toString());
    if (dll.isEmpty())
        return {};
    const QFileInfo exe(root, executable);
    if (isUcMode(state)) {
        const int bits = peImageBits(exe.absoluteFilePath());
        if (!bits || exe.isSymLink() || configDirectory(root, state, dll) != exe.canonicalPath()
            || (state.contains(QStringLiteral("executable"))
                && state.value(QStringLiteral("executable")).toString() != root.relativeFilePath(exe.canonicalFilePath()))
            || QFileInfo(dll).fileName().toLower() != dllName(bits))
            return {};
    }
    const auto appDir = isUcMode(state) ? exe.dir() : QFileInfo(dll).dir();
    const QString appIdPath = appDir.filePath(QLatin1String(kAppId));
    if (QFileInfo(appIdPath).isSymLink()
        || !managedId(state, fileData(appIdPath).trimmed())
        || digest(fileData(dll)) != state.value(QStringLiteral("replacement")).toString())
        return {};
    if (isUcMode(state)) {
        const QString config = exe.dir().filePath(QLatin1String(kUcConfig));
        if (!readOverlay(config, state.value(QStringLiteral("appId")).toString()).has_value())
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
    const QString statePath = root.filePath(QLatin1String(kSteamApiModeState));
    QLockFile lock(statePath + QStringLiteral(".lock"));
    if (!lock.tryLock())
        return message("The compatibility mode is already being changed for this game.");
    QString dll;
    const auto installed = installedSteamApiMode(canonical);
    if (mode != SteamApiMode::Original) {
        const QString error = validateKit(root, executable, appId, replacement, mode, dll);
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
    return enableSteamApiMode(root, statePath, executable, appId, replacement, mode, dll);
}

} // namespace arachnel::core
