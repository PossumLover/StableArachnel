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
#include <QSet>

namespace arachnel::core {
namespace {

constexpr auto kBackup = ".sprout-offline-original";
constexpr auto kAppId = "steam_appid.txt";
constexpr auto kUcConfig = "union-crax.ini";
constexpr auto kUcPluginsDir = ".sprout-uc-online2-plugins";
constexpr auto kUcEosPlugin = "EOS_custom.dll";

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

struct UcPluginDeployment {
    bool fileCreated = false;
    bool folderCreated = false;
    QString hash;
};

UcPluginDeployment deployUcEosPlugin(const QDir& configDir)
{
    UcPluginDeployment result;
    const QString pluginPath = validatedUcPluginPath(configDir);
    if (pluginPath.isEmpty() || QFileInfo::exists(pluginPath))
        return result;
    QFile resource(QStringLiteral(":/uc-online2/plugins/EOS_custom.dll"));
    if (!resource.open(QIODevice::ReadOnly))
        return result;
    const QByteArray bytes = resource.readAll();
    if (bytes.isEmpty() || resource.error() != QFileDevice::NoError)
        return result;
    const QString folderName = QString::fromLatin1(kUcPluginsDir);
    const QFileInfo folder(configDir.filePath(folderName));
    if (!folder.exists()) {
        if (!QDir(configDir).mkpath(folderName))
            return result;
        result.folderCreated = true;
        const QFileInfo created(folder.absoluteFilePath());
        if (created.isSymLink() || !created.isDir()
            || created.canonicalFilePath() != created.absoluteFilePath()) {
            QDir(configDir).rmdir(folderName);
            result.folderCreated = false;
            return result;
        }
    }
    if (!save(pluginPath, bytes)) {
        if (result.folderCreated) {
            QDir(configDir).rmdir(folderName);
            result.folderCreated = false;
        }
        return result;
    }
    result.fileCreated = true;
    result.hash = digest(bytes);
    return result;
}

void removeRecordedUcPlugin(const QDir& configDir, const QJsonObject& state)
{
    if (state.value(QStringLiteral("plugin")).toString() != ucPluginRelativePath())
        return;
    const QString expected = state.value(QStringLiteral("pluginReplacement")).toString();
    if (expected.isEmpty())
        return;
    const QString pluginPath = validatedUcPluginPath(configDir);
    if (!pluginPath.isEmpty() && QFileInfo::exists(pluginPath)) {
        const auto current = fileData(pluginPath);
        if (!current.isNull() && digest(current) == expected)
            QFile::remove(pluginPath);
    }
    if (state.value(QStringLiteral("pluginFolderCreated")).toBool()) {
        const QString folderName = QString::fromLatin1(kUcPluginsDir);
        const QFileInfo folder(configDir.filePath(folderName));
        if (folder.isDir() && !folder.isSymLink()
            && folder.canonicalFilePath() == folder.absoluteFilePath())
            QDir(configDir).rmdir(folderName);
    }
}

void recordUcPlugin(const QDir& configDir, const QString& executable, QJsonObject& state)
{
    if (peImageBits(executable) != 64)
        return;
    const auto plugin = deployUcEosPlugin(configDir);
    if (!plugin.fileCreated)
        return;
    state.insert(QStringLiteral("plugin"), ucPluginRelativePath());
    state.insert(QStringLiteral("pluginReplacement"), plugin.hash);
    state.insert(QStringLiteral("pluginFolderCreated"), plugin.folderCreated);
}

bool reconcileUcPlugin(const QDir& root, const QDir& configDir, const QString& executable,
                       QJsonObject& state)
{
    if (peImageBits(executable) != 64)
        return true;
    const QString pluginPath = validatedUcPluginPath(configDir);
    if (pluginPath.isEmpty() || QFileInfo::exists(pluginPath))
        return true;
    const auto deployed = deployUcEosPlugin(configDir);
    if (!deployed.fileCreated)
        return true;
    state.insert(QStringLiteral("plugin"), ucPluginRelativePath());
    state.insert(QStringLiteral("pluginReplacement"), deployed.hash);
    state.insert(QStringLiteral("pluginFolderCreated"),
                 state.value(QStringLiteral("pluginFolderCreated")).toBool() || deployed.folderCreated);
    const QString statePath = root.filePath(QLatin1String(kSteamApiModeState));
    if (!save(statePath, QJsonDocument(state).toJson())) {
        removeRecordedUcPlugin(configDir, state);
        return false;
    }
    return true;
}

QByteArray ucEosSection(const UcEosConfig& raw)
{
    const auto config = normalizeUcEosConfig(raw);
    QByteArray body;
    if (ucEosConfigComplete(config)) {
        body += "ProductId=" + config.productId.toUtf8() + "\n";
        body += "SandboxId=" + config.sandboxId.toUtf8() + "\n";
        body += "DeploymentId=" + config.deploymentId.toUtf8() + "\n";
        body += "ClientId=" + config.clientId.toUtf8() + "\n";
        body += "ClientSecret=" + config.clientSecret.toUtf8() + "\n";
    }
    if (!config.displayName.isEmpty())
        body += "DisplayName=" + config.displayName.toUtf8() + "\n";
    if (config.keepGameApp)
        body += "KeepGameApp=1\n";
    if (config.noPresence)
        body += "NoPresence=1\n";
    if (config.verboseLog)
        body += "VerboseLog=1\n";
    return body.isEmpty() ? QByteArray() : QByteArray("[EOS]\n") + body;
}

std::optional<UcEosConfig> parseUcEosSection(const QByteArray& tail)
{
    const QByteArray tag("[EOS]\n");
    if (!tail.startsWith(tag) || !tail.endsWith('\n'))
        return std::nullopt;
    const QList<QByteArray> lines = tail.mid(tag.size()).split('\n');
    if (lines.isEmpty() || !lines.constLast().isEmpty())
        return std::nullopt;
    UcEosConfig config;
    QSet<QByteArray> seen;
    int ids = 0;
    for (qsizetype i = 0; i + 1 < lines.size(); ++i) {
        const QByteArray line = lines.at(i);
        const qsizetype split = line.indexOf('=');
        if (split <= 0 || line.contains('\r') || line.contains('\0'))
            return std::nullopt;
        const QByteArray key = line.left(split);
        const QByteArray value = line.mid(split + 1);
        if (seen.contains(key))
            return std::nullopt;
        seen.insert(key);
        const QString text = QString::fromUtf8(value);
        if (key == "ProductId") {
            config.productId = text;
            ++ids;
        } else if (key == "SandboxId") {
            config.sandboxId = text;
            ++ids;
        } else if (key == "DeploymentId") {
            config.deploymentId = text;
            ++ids;
        } else if (key == "ClientId") {
            config.clientId = text;
            ++ids;
        } else if (key == "ClientSecret") {
            config.clientSecret = text;
            ++ids;
        } else if (key == "DisplayName") {
            config.displayName = text;
        } else if (key == "KeepGameApp" && value == "1") {
            config.keepGameApp = true;
        } else if (key == "NoPresence" && value == "1") {
            config.noPresence = true;
        } else if (key == "VerboseLog" && value == "1") {
            config.verboseLog = true;
        } else {
            return std::nullopt;
        }
    }
    if (ids != 0 && ids != 5)
        return std::nullopt;
    const auto normalized = normalizeUcEosConfig(config);
    if (ucEosSection(normalized) != tail)
        return std::nullopt;
    return normalized;
}

struct UcTemplate
{
    bool forceOwnership = false;
    bool emulateTicket = true;
    bool unlockDlc = true;
};

QByteArray ucConfig(const QString& appId, bool overlay = true, bool legacy = false,
                    const UcEosConfig& eos = {}, const UcTemplate& options = {})
{
    // The multiplayer ID is separate from the game that owns the install and saves.
    const QByteArray id = appId.toLatin1();
    const QByteArray multiplayer = legacy ? id : QByteArray(kUcMultiplayerId);
    QByteArray config = "[Settings]\nAppId=" + multiplayer + "\nogAppId=" + id + "\n";
    config += options.forceOwnership ? "ForceOwnership=true\n" : "ForceOwnership=false\n";
    if (options.emulateTicket)
        config += "EmulateTicket=true\nPassthroughTicket=false\n";
    else
        config += "EmulateTicket=false\nPassthroughTicket=true\n";
    config += "GetStubbedLol=false\nLocalSaves=true\nPluginsFolder=.sprout-uc-online2-plugins\n";
    config += overlay ? "LoadOverlay=yes\n" : "LoadOverlay=no\n";
    if (options.unlockDlc)
        config += "[DLC]\nUnlockAll=1\n";
    return config + ucEosSection(eos);
}

struct UcIniConfig {
    bool overlay = true;
    UcEosConfig eos;
};

std::optional<UcIniConfig> parseUcTemplate(const QByteArray& bytes, const QByteArray& base,
                                           bool overlay)
{
    if (bytes == base)
        return UcIniConfig{overlay, {}};
    if (!bytes.startsWith(base))
        return std::nullopt;
    const auto eos = parseUcEosSection(bytes.mid(base.size()));
    if (!eos)
        return std::nullopt;
    return UcIniConfig{overlay, *eos};
}

std::optional<UcIniConfig> readUcConfig(const QString& path, const QString& appId)
{
    if (QFileInfo(path).isSymLink() || QFileInfo(path).size() > 8192)
        return std::nullopt;
    const auto bytes = fileData(path);
    // Accept current templates, the ForceOwnership=true template, previous disabled
    // templates and pre-Spacewar previews, each with an optional [EOS] section appended.
    const UcTemplate templates[] = {
        {},
        {true, true, true},
        {false, false, false},
    };
    for (const auto& options : templates) {
        for (const bool legacy : {false, true}) {
            for (const bool overlay : {true, false}) {
                const auto base = ucConfig(appId, overlay, legacy, {}, options);
                if (const auto parsed = parseUcTemplate(bytes, base, overlay))
                    return parsed;
            }
            if (options.emulateTicket || options.unlockDlc)
                continue;
            // Oldest templates omitted the overlay setting.
            const auto enabled = ucConfig(appId, true, legacy, {}, options);
            const auto noOverlay = enabled.first(enabled.lastIndexOf("LoadOverlay="));
            if (const auto parsed = parseUcTemplate(bytes, noOverlay, true))
                return parsed;
        }
    }
    return std::nullopt;
}

std::optional<bool> readOverlay(const QString& path, const QString& appId)
{
    const auto config = readUcConfig(path, appId);
    if (!config)
        return std::nullopt;
    return config->overlay;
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
    const bool restored = state.contains(QStringLiteral("originalUcConfig"))
        ? save(path, QByteArray::fromBase64(
              state.value(QStringLiteral("originalUcConfig")).toString().toLatin1()))
        : (!QFileInfo::exists(path) || QFile::remove(path));
    if (restored)
        removeRecordedUcPlugin(dir, state);
    return restored;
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

bool writeUcConfigForMode(const QString& configPath, SteamApiMode mode, const QString& appId,
                          const UcEosConfig& eos)
{
    return mode != SteamApiMode::UcOnline2 || save(configPath, ucConfig(appId, true, false, eos));
}

QString enableSteamApiMode(const QDir& root, const QString& statePath, const QString& executable,
                           const QString& appId, const QString& replacement, SteamApiMode mode,
                           const QString& dll, const UcEosConfig& eos)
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
    if (mode == SteamApiMode::UcOnline2)
        recordUcPlugin(exe.dir(), executable, state);
    if (!save(statePath, QJsonDocument(state).toJson())) {
        if (!backedUp)
            QFile::remove(backup);
        removeRecordedUcPlugin(exe.dir(), state);
        return message("Could not save the compatibility settings.");
    }

    QString error;
    if ((!online || setOnlineFixOverlayEnabled(root.path(), false, &error))
        && save(dll, incoming)
        && save(appIdPath, isUcMode(state) ? QByteArray(kUcMultiplayerId) : appId.toLatin1())
        && writeUcConfigForMode(configPath, mode, appId, eos))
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
    const auto current = readUcConfig(path, id);
    if (!requested.has_value() || !current.has_value() || current->overlay == *requested)
        return current ? std::optional<bool>(current->overlay) : std::nullopt;
    if (!save(path, ucConfig(id, *requested, false, current->eos)))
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

bool setUcEosConfig(const QString& installPath, const UcEosConfig& config)
{
    const auto canonical = QFileInfo(installPath).canonicalFilePath();
    if (installPath.isEmpty() || canonical.isEmpty())
        return false;
    const QDir root(canonical);
    QLockFile lock(root.filePath(QLatin1String(kSteamApiModeState)) + QStringLiteral(".lock"));
    if (!lock.tryLock())
        return false;
    const auto state = readState(root);
    if (!isUcMode(state))
        return false;
    const auto dll = safeDllPath(root, state.value(QStringLiteral("dll")).toString());
    const auto dir = configDirectory(root, state, dll);
    if (dll.isEmpty() || dir.isEmpty())
        return false;
    const auto path = QDir(dir).filePath(QLatin1String(kUcConfig));
    const auto id = state.value(QStringLiteral("appId")).toString();
    const auto current = readUcConfig(path, id);
    if (!current)
        return false;
    const QByteArray desired = ucConfig(id, current->overlay, false, config);
    if (fileData(path) == desired)
        return true;
    return save(path, desired);
}

bool prepareUcMultiplayer(const QString& installPath, const QString& gameId)
{
    const auto canonical = QFileInfo(installPath).canonicalFilePath();
    if (canonical.isEmpty() || gameId.isEmpty())
        return false;
    const QDir root(canonical);
    const QString statePath = root.filePath(QLatin1String(kSteamApiModeState));
    QLockFile lock(statePath + QStringLiteral(".lock"));
    if (!lock.tryLock())
        return false;
    QJsonObject state = readState(root);
    if (!isUcMode(state) || state.value(QStringLiteral("appId")).toString() != gameId)
        return false;
    const auto appFile = managedSteamAppIdFile(canonical);
    if (appFile.isEmpty())
        return false;
    const auto id = fileData(appFile).trimmed();
    const auto ini = QFileInfo(appFile).dir().filePath(QLatin1String(kUcConfig));
    const auto parsed = readUcConfig(ini, gameId);
    if (!managedId(state, id) || !parsed.has_value())
        return false;

    // Repair a bootstrapper selected by earlier releases only when both original
    // libraries are identical. Reuse the normal restore/install path under this lock.
    if (state.value(QStringLiteral("dll")).toString() == dllName(64)) {
        const auto exe = managedSteamExecutable(canonical);
        const auto engine = exe.isEmpty() ? QString() : unrealSteamLibrary(root, QFileInfo(exe));
        if (!engine.isEmpty() && digest(fileData(engine)) == state.value(QStringLiteral("originalHash")).toString()) {
            const auto kit = bundledSteamApiDll(SteamApiMode::UcOnline2, exe);
            QString target;
            if (activeSteamApiDll(canonical, exe).isEmpty()
                || QFileInfo::exists(engine + QLatin1String(kBackup))
                || !validateKit(root, exe, gameId, kit, SteamApiMode::UcOnline2, target).isEmpty()
                || target != engine || !restore(root, statePath, state).isEmpty()
                || !enableSteamApiMode(root, statePath, exe, gameId, kit, SteamApiMode::UcOnline2,
                                       engine, parsed->eos).isEmpty())
                return false;
            state = readState(root);
        }
    }

    const auto exe = managedSteamExecutable(canonical);
    if (!exe.isEmpty())
        reconcileUcPlugin(root, QFileInfo(appFile).dir(), exe, state);

    // Each atomic write is safe to retry. Leave the original restore records untouched.
    const auto desired = ucConfig(gameId, parsed->overlay, false, parsed->eos);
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
                           const QString& appId, const QString& replacement, SteamApiMode mode,
                           const UcEosConfig& eos)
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
    return enableSteamApiMode(root, statePath, executable, appId, replacement, mode, dll, eos);
}

} // namespace arachnel::core
