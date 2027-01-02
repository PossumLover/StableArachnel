#include "steam_api_mode.h"
#include "uc_plugins.h"
#include "uc_overlay_proxy.h"

#include "file_utils.h"
#include "game_detection.h"
#include "library_model.h"
#include "uc_workshop.h"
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
#include <QMap>
#include <QSaveFile>
#include <QScopeGuard>
#include <QSet>
#include <functional>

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

struct UcTemplate
{
    bool forceOwnership = false;
    bool emulateTicket = true;
    bool unlockDlc = true;
};

QByteArray ucSettings(const QByteArray& gameId, const QByteArray& multiplayerId,
                      const UcTemplate& options)
{
    QByteArray settings = "[Settings]\nAppId=" + multiplayerId + "\nogAppId=" + gameId + "\n";
    settings += options.forceOwnership ? "ForceOwnership=true\n" : "ForceOwnership=false\n";
    if (options.emulateTicket)
        settings += "EmulateTicket=true\nPassthroughTicket=false\n";
    else
        settings += "EmulateTicket=false\nPassthroughTicket=true\n";
    settings += "GetStubbedLol=false\nLocalSaves=true\nPluginsFolder=.sprout-uc-online2-plugins\n";
    return settings;
}

constexpr QByteArrayView overlayOn("LoadOverlay=yes\n");
constexpr QByteArrayView overlayOff("LoadOverlay=no\n");

// Distinguish the generated list from user-authored sections. An edited list
// fails the round trip and is preserved by the same rules as other custom INIs.
constexpr QByteArrayView dlcMarker("; Sprout installed DLC ");
constexpr QByteArrayView dlcUnlockAll("[DLC]\nUnlockAll=1\n");
constexpr qsizetype maxUcConfigBytes = 256 * 1024;

QByteArray installedDlcSection(const LibraryGame& game)
{
    QMap<uint, QString> titles;
    for (const auto& component : game.components) {
        if (!component.installed || !component.enabled || !component.id.startsWith("steam-"))
            continue;
        const auto number = component.id.mid(6);
        const auto id = number.toUInt();
        if (!id || QString::number(id) != number || number == game.steamAppId || titles.contains(id))
            continue;
        auto title = component.title.simplified();
        title.remove(QChar::Null);
        titles.insert(id, title.isEmpty() ? QStringLiteral("DLC ") + number : title);
    }
    QByteArray section(dlcUnlockAll.toByteArray());
    for (auto it = titles.cbegin(); it != titles.cend(); ++it)
        section += QByteArray::number(it.key()) + '=' + it.value().toUtf8() + '\n';
    return dlcMarker.toByteArray() + digest(section).toLatin1() + '\n' + section;
}

struct UcIniConfig {
    bool overlay = true;
    UcEosConfig eos;
    QByteArray dlc;
    UcPhotonConfig photon;
    QByteArray workshop;
    std::optional<bool> realFriendGame;
};

QByteArray ucConfig(const QString& appId, const UcIniConfig& config = {})
{
    auto bytes = ucSettings(appId.toLatin1(), kUcMultiplayerId, UcTemplate{});
    if (config.realFriendGame.has_value())
        bytes += *config.realFriendGame ? "RealFriendGame=true\n" : "RealFriendGame=false\n";
    bytes.append(config.overlay ? overlayOn : overlayOff);
    bytes.append(config.dlc.isEmpty() ? dlcUnlockAll.toByteArray() : config.dlc);
    return bytes + ucEosSection(config.eos) + ucPhotonSections(config.photon) + config.workshop;
}

// The checksum covers only the generated DLC block, even when EOS is absent.
static qsizetype sectionSize(QByteArrayView bytes)
{
    auto next = bytes.indexOf("\n[");
    const auto markerAt = bytes.indexOf(dlcMarker);
    const auto annotation = markerAt > 0 && bytes.at(markerAt - 1) == '\n' ? markerAt - 1 : -1;
    if (annotation >= 0 && (next < 0 || annotation < next))
        next = annotation;
    return next < 0 ? bytes.size() : next + 1;
}

// The marker immediately precedes [DLC]. Start the boundary search after
// the header so the next plugin section never contributes to the checksum.
bool parseDlcSection(QByteArrayView& tail, UcIniConfig& config)
{
    if (tail.startsWith(dlcUnlockAll)) {
        tail.slice(dlcUnlockAll.size());
        return true;
    }
    if (!tail.startsWith(dlcMarker))
        return false;
    const auto lineEnd = tail.indexOf('\n');
    if (lineEnd != dlcMarker.size() + 64)
        return false;
    const auto body = tail.sliced(lineEnd + 1);
    if (!body.startsWith(dlcUnlockAll))
        return false;
    const auto size = sectionSize(body);
    if (tail.sliced(dlcMarker.size(), 64) != digest(body.first(size).toByteArray()).toLatin1())
        return false;
    config.dlc = tail.first(lineEnd + 1 + size).toByteArray();
    tail.slice(config.dlc.size());
    return true;
}

bool parseWorkshopSection(QByteArray section)
{
    constexpr QByteArrayView marker("; Sprout Workshop=");
    const auto at = section.indexOf(marker);
    if (at >= 0) {
        if (section.size() < at + int(marker.size()) + 65
            || section.at(at + int(marker.size()) + 64) != char(10)
            || !section.endsWith(char(10)) || section.count(marker) != 1)
            return false;
        const auto body = section.left(at);
        const auto first = QCryptographicHash::hash(body, QCryptographicHash::Sha256);
        const auto expected = QCryptographicHash::hash(first.toHex() + char(10), QCryptographicHash::Sha256)
            .toHex().toUpper();
        if (section.sliced(at + int(marker.size()), 64) != expected)
            return false;
        section.truncate(at);
    }
    if (!section.startsWith("[Workshop]\n") || !section.endsWith(char(10)))
        return false;
    QSet<qulonglong> ids;
    bool folderSeen = false;
    auto lines = section.mid(11).split('\n');
    lines.removeLast();
    for (const auto& line : lines) {
        const auto decoded = QString::fromUtf8(line);
        if (decoded.toUtf8() != line)
            return false;
        for (const auto ch : decoded) {
            if (ch.unicode() < 0x20 || ch.unicode() == 0x7f)
                return false;
        }
        if (line.isEmpty() || line.startsWith(';'))
            continue;
        const auto split = line.indexOf('=');
        if (split <= 0)
            return false;
        const auto key = line.first(split);
        if (key.compare("Folder", Qt::CaseInsensitive) == 0) {
            if (folderSeen)
                return false;
            folderSeen = true;
            continue;
        }
        if (key == "ItemIds")
            continue; // Retained user-authored legacy content; never generated here.
        bool ok = false;
        const auto id = key.toULongLong(&ok);
        if (!ok || !id || QByteArray::number(id) != key || ids.contains(id))
            return false;
        ids.insert(id);
    }
    return true;
}

bool parsePluginSections(QByteArrayView tail, bool expectsDlc, UcIniConfig& config)
{
    QByteArray photonSections;
    bool eosSeen = false;
    bool dlcSeen = false;
    while (!tail.empty()) {
        // Separators do not belong to the preceding section. In particular, do
        // not attach a Workshop ownership comment to DLC, EOS or Photon.
        if (tail.startsWith(char(10))) {
            tail.slice(1);
            continue;
        }
        if (tail.startsWith("[DLC]") || tail.startsWith(dlcMarker)) {
            if (!expectsDlc || dlcSeen || !parseDlcSection(tail, config))
                return false;
            dlcSeen = true;
            continue;
        }
        const auto size = sectionSize(tail);
        const auto section = tail.first(size).toByteArray();
        if (section.startsWith("[Workshop]\n")) {
            constexpr QByteArrayView marker("; Sprout Workshop=");
            const auto at = section.indexOf(marker);
            if (at >= 0) {
                const auto end = section.indexOf('\n', int(at) + int(marker.size()));
                if (end < 0 || end + 1 != size)
                    return false;
            }
            if (!config.workshop.isEmpty() || !parseWorkshopSection(section))
                return false;
            config.workshop = section;
        } else if (section.startsWith("[EOS]\n")) {
            const auto eos = parseUcEosSection(section);
            if (!eos || eosSeen)
                return false;
            config.eos = *eos;
            eosSeen = true;
        } else if (section.startsWith("[Realtime]\n") || section.startsWith("[Fusion]\n")
                   || section.startsWith("[Bolt]\n")) {
            photonSections += section;
        } else {
            return false;
        }
        tail.slice(size);
    }
    const auto photon = parseUcPhotonSections(photonSections);
    if (!photon || dlcSeen != expectsDlc)
        return false;
    config.photon = *photon;
    return true;
}

std::optional<UcIniConfig> parseUcTemplate(QByteArray bytes, const QByteArray& gameId)
{
    // Users may append a section with a Windows editor or leave a blank separator.
    bytes.replace("\r\n", "\n");
    QByteArray normalized;
    auto lines = bytes.split('\n');
    if (bytes.endsWith('\n'))
        lines.removeLast();
    for (const auto& line : lines) {
        if (line.startsWith('[')) {
            while (normalized.endsWith("\n\n"))
                normalized.chop(1);
        }
        normalized += line + '\n';
    }
    bytes = normalized;

    // Sprout has generated a few policy variants over time. Accept only exact
    // known templates (plus the optional overlay, generated DLC list and plugin
    // sections); any other settings require review and are left untouched.
    std::optional<bool> realFriendGame;
    if (bytes.startsWith("[Settings]\n")) {
        const auto settingsEnd = sectionSize(bytes);
        const auto friendAt = bytes.indexOf("\nRealFriendGame=");
        if (friendAt >= 0 && friendAt < settingsEnd) {
            const auto lineEnd = bytes.indexOf('\n', friendAt + 1);
            if (lineEnd < 0)
                return std::nullopt;
            const auto line = bytes.mid(friendAt + 1, lineEnd - friendAt - 1);
            if (line != "RealFriendGame=true" && line != "RealFriendGame=false")
                return std::nullopt;
            realFriendGame = line.endsWith("true");
            bytes.remove(friendAt + 1, lineEnd - friendAt);
        }
    }
    const UcTemplate templates[] = {
        {},                    // ForceOwnership=false, emulated tickets, all DLC answered
        {true, true, true},    // short-lived ForceOwnership=true build
        {false, false, false}, // original genuine-ticket build with no DLC override
    };
    for (const auto& options : templates) {
        for (const bool legacy : {false, true}) {
            const QByteArray multiplayer = legacy ? gameId : QByteArray(kUcMultiplayerId);
            const auto settings = ucSettings(gameId, multiplayer, options);
            if (!bytes.startsWith(settings))
                continue;
            UcIniConfig config;
            config.realFriendGame = realFriendGame;
            auto tail = QByteArrayView(bytes).sliced(settings.size());
            if (tail.startsWith(overlayOn))
                tail.slice(overlayOn.size());
            else if (tail.startsWith(overlayOff)) {
                config.overlay = false;
                tail.slice(overlayOff.size());
            }
            if (!parsePluginSections(tail, options.unlockDlc, config))
                return std::nullopt;
            return config;
        }
    }
    return std::nullopt;
}

std::optional<UcIniConfig> readUcConfig(const QString& path, const QString& appId)
{
    const QFileInfo file(path);
    if (file.isSymLink() || file.size() > maxUcConfigBytes)
        return std::nullopt;
    return parseUcTemplate(fileData(path), appId.toLatin1());
}

// Adoption may start with a user's handwritten UC file rather than a Sprout
// template. Preserve only the documented Workshop section; all other custom
// settings remain untouched in the restore-point backup.
std::optional<QByteArray> readForeignWorkshop(const QString& path)
{
    const QFileInfo file(path);
    if (!file.exists())
        return QByteArray{};
    auto bytes = fileData(path);
    if (bytes.isNull() || bytes.size() > maxUcConfigBytes)
        return std::nullopt;
    bytes.replace("\r\n", "\n");
    QByteArray workshop;
    auto tail = QByteArrayView(bytes);
    while (!tail.empty()) {
        const auto size = sectionSize(tail);
        const auto section = tail.first(size).toByteArray();
        if (section.startsWith("[Workshop]\n")) {
            constexpr QByteArrayView marker("; Sprout Workshop=");
            const auto at = section.indexOf(marker);
            if (!workshop.isEmpty() || !parseWorkshopSection(section)
                || (at >= 0 && section.indexOf('\n', int(at) + int(marker.size())) + 1 != size))
                return std::nullopt;
            workshop = section;
        }
        tail.slice(size);
    }
    return workshop;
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
bool managedId(const QJsonObject& state, QByteArray value)
{
    // Alyx writes a terminating NUL after the newline on launch.
    // Keep rejecting extra data after the ID, including embedded NULs.
    if (value.endsWith('\0')) {
        value.chop(1);
        value = value.trimmed();
    }
    return value == state.value(QStringLiteral("appId")).toString().toLatin1()
        || (isUcMode(state) && value == kUcMultiplayerId);
}

// The packaged tree may itself be nested under WindowsNoEditor or another
// distribution folder. Derive it from the selected executable, never a scan.
QString unrealPackagePath(const QFileInfo& exe)
{
    QDir dir = exe.dir();
    if (exe.fileName().endsWith(QStringLiteral("-Win64-Shipping.exe"), Qt::CaseInsensitive)) {
        if (dir.dirName().compare(QStringLiteral("Win64"), Qt::CaseInsensitive) != 0
            || !dir.cdUp() || dir.dirName().compare(QStringLiteral("Binaries"), Qt::CaseInsensitive) != 0
            || !dir.cdUp() || !dir.cdUp())
            return {};
    }
    return dir.canonicalPath();
}

// A packaged Unreal game can have a bootstrap EXE at the root whose real
// shipping process starts from <Project>/Binaries/Win64. Any executable already
// inside that folder is the shipping process itself.
QString unrealShippingExecutable(const QDir& root, const QFileInfo& exe)
{
    if (!exe.isFile() || exe.isSymLink() || peImageBits(exe.filePath()) != 64)
        return {};
    const QString rootPath = root.canonicalPath();
    const QString canonical = exe.canonicalFilePath();
    if (rootPath.isEmpty() || canonical.isEmpty()
        || !canonical.startsWith(rootPath + QLatin1Char('/')))
        return {};
    const QFileInfo canonicalExe(canonical);
    const auto package = unrealPackagePath(canonicalExe);
    if (package != rootPath && !package.startsWith(rootPath + u'/'))
        return {};
    if (canonicalExe.canonicalPath() != package)
        return QDir(package).exists(QStringLiteral("Engine/Binaries")) ? canonical : QString();
    const auto name = canonicalExe.completeBaseName();
    const auto shipping = QDir(package).filePath(name + QStringLiteral("/Binaries/Win64/")
                                        + name + QStringLiteral("-Win64-Shipping.exe"));
    const QFileInfo shippingInfo(shipping);
    if (!shippingInfo.isFile() || shippingInfo.isSymLink() || peImageBits(shipping) != 64)
        return {};
    const QString shippingCanonical = shippingInfo.canonicalFilePath();
    return !shippingCanonical.isEmpty() && shippingCanonical.startsWith(package + QLatin1Char('/'))
        ? shippingCanonical : QString();
}

// UC-ONLINE2 reads union-crax.ini, steam_appid.txt and PluginsFolder from the
// process executable's own directory. For an Unreal bootstrap that is the
// shipping executable in Binaries/Win64, not the root launcher.
QString runtimeConfigDirectory(const QDir& root, const QFileInfo& exe)
{
    const auto shipping = unrealShippingExecutable(root, exe);
    return shipping.isEmpty() ? exe.absolutePath() : QFileInfo(shipping).absolutePath();
}

QString relativeConfigDirectory(const QDir& root, const QString& dir)
{
    const QString rootPath = root.canonicalPath();
    const QString canonical = QFileInfo(dir).canonicalFilePath();
    if (rootPath.isEmpty() || canonical.isEmpty())
        return {};
    if (canonical == rootPath)
        return QStringLiteral(".");
    if (!canonical.startsWith(rootPath + QLatin1Char('/')))
        return {};
    const auto relative = root.relativeFilePath(canonical);
    return relative.isEmpty() || QDir::isAbsolutePath(relative) || relative.contains(u'\\')
        || QDir::cleanPath(relative) != relative || relative.startsWith(QStringLiteral("../"))
        ? QString() : relative;
}

// Older Offline Mode and UC installs always put the files next to the selected
// executable. UC installs now record the actual runtime directory explicitly.
QString configDirectory(const QDir& root, const QJsonObject& state, const QString& dll)
{
    if (isUcMode(state) && state.contains(QStringLiteral("configDir"))) {
        const auto relative = state.value(QStringLiteral("configDir")).toString();
        if (relative.isEmpty() || QDir::isAbsolutePath(relative) || QDir::cleanPath(relative) != relative
            || relative.startsWith(QStringLiteral("../")) || relative.contains(u'\\'))
            return {};
        const QString rootPath = root.canonicalPath();
        if (rootPath.isEmpty())
            return {};
        if (relative == QStringLiteral("."))
            return rootPath;
        const QFileInfo dir(QDir(rootPath).filePath(relative));
        if (dir.isSymLink() || !dir.isDir())
            return {};
        const QString canonical = dir.canonicalFilePath();
        if (canonical.isEmpty() || canonical == rootPath
            || !canonical.startsWith(rootPath + QLatin1Char('/'))
            || canonical != dir.absoluteFilePath())
            return {};
        return canonical;
    }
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
    return state.contains(QStringLiteral("originalUcConfig"))
        ? save(path, QByteArray::fromBase64(
              state.value(QStringLiteral("originalUcConfig")).toString().toLatin1()))
        : (!QFileInfo::exists(path) || QFile::remove(path));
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

QString restoreAppId(const QDir& root, const QString& appIdPath, const QJsonObject& state)
{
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

    return {};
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
    if (isUcMode(state) && !removeRecordedUcPlugin(configDir, state))
        return message("Could not remove EOS_custom.dll, unity_auth_bypass.dll or photon_universal.dll. Close the game and retry restoring original files.");
    if (isUcMode(state) && !removeRecordedUcOverlayProxy(configDir, state))
        return message("Could not remove the UC-ONLINE2 overlay proxy. Close the game and retry restoring original files.");
    if (!preserveAppIdEdits(appIdPath, state))
        return message("Could not restore the previous Steam app ID file.");
    if (isUcMode(state)) {
        const auto path = configDir.filePath(QLatin1String(kUcConfig));
        const auto config = readUcConfig(path, id);
        if ((!config || !config->workshop.isEmpty())
            && !preserveEdits(path, ucConfig(id), state.value(QStringLiteral("originalUcConfig"))))
            return message("Could not restore the previous UC-ONLINE2 configuration.");
    }
    const auto current = fileData(dll);
    const bool usingReplacement = digest(current) == state.value(QStringLiteral("replacement")).toString();
    // A repair or update can replace the offline DLL. Keep the newer game file.
    if ((usingReplacement || !QFileInfo::exists(dll)) && !save(dll, original))
        return message("Could not restore the original Steam API DLL.");

    const auto appIdError = restoreAppId(root, appIdPath, state);
    if (!appIdError.isEmpty())
        return appIdError;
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

// The shipping process loads the versioned engine Steamworks SDK directly,
// not a duplicate copy beside the executable.
QString unrealSteamLibrary(const QDir& root, const QFileInfo& exe)
{
    if (unrealShippingExecutable(root, exe).isEmpty())
        return {};
    const QDir package(unrealPackagePath(QFileInfo(exe.canonicalFilePath())));
    const QDir sdk(package.filePath(QStringLiteral("Engine/Binaries/ThirdParty/Steamworks")));
    const auto versions = sdk.entryList({QStringLiteral("Steamv*")}, QDir::Dirs | QDir::NoSymLinks);
    if (versions.size() != 1)
        return {};
    const auto path = sdk.filePath(versions.first() + QStringLiteral("/Win64/steam_api64.dll"));
    const auto dll = safeDllPath(root, root.relativeFilePath(path));
    return !dll.isEmpty() && peImageBits(dll) == 64 ? dll : QString();
}

// Unity resolves DllImport("steam_api64") to <Game>_Data/Plugins/x86_64 (or
// Plugins/x86 for 32-bit games). Some repacks and Sprout's steam_api repair
// also leave an unused duplicate beside the root executable.
QString unitySteamLibrary(const QDir& root, const QFileInfo& exe, int bits)
{
    if ((bits != 32 && bits != 64) || !exe.isFile() || exe.isSymLink()
        || peImageBits(exe.filePath()) != bits)
        return {};
    const QString rootPath = root.canonicalPath();
    const QFileInfo data(exe.dir().filePath(exe.completeBaseName() + QStringLiteral("_Data")));
    const QString dataPath = data.canonicalFilePath();
    if (rootPath.isEmpty() || !data.isDir() || data.isSymLink()
        || !dataPath.startsWith(rootPath + QLatin1Char('/')))
        return {};
    const auto platform = bits == 64 ? QStringLiteral("Plugins/x86_64")
                                     : QStringLiteral("Plugins/x86");
    const auto path = QDir(dataPath).filePath(platform + u'/' + dllName(bits));
    const auto dll = safeDllPath(root, root.relativeFilePath(path));
    return !dll.isEmpty() && peImageBits(dll) == bits ? dll : QString();
}

QString preferredEngineSteamLibrary(const QDir& root, const QFileInfo& exe, int bits)
{
    if (bits == 64) {
        const auto unreal = unrealSteamLibrary(root, exe);
        if (!unreal.isEmpty())
            return unreal;
    }
    return unitySteamLibrary(root, exe, bits);
}

// Fall back to the shallowest match. UC requires a unique fallback.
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
    if (mode == SteamApiMode::Offline || (mode == SteamApiMode::UcOnline2 && bits == 64))
        dll = preferredEngineSteamLibrary(root, QFileInfo(executable), bits);
    if (dll.isEmpty())
        dll = locateDll(root, adjacent, bits, mode);
    if (dll.isEmpty() && mode == SteamApiMode::Offline)
        return message("This game has no %1 for Offline Mode to replace.").arg(dllName(bits));
    if (dll.isEmpty())
        return message("Could not identify a unique matching Steam API DLL. Check the selected game executable.");
    if (mode == SteamApiMode::UcOnline2) {
        const QFileInfo exe(executable);
        const QDir configDir(runtimeConfigDirectory(root, exe));
        QJsonObject probe;
        if (configDir.path().isEmpty() || !recordUcConfig(probe, configDir.filePath(QLatin1String(kUcConfig))))
            return message("Could not back up the existing UC-ONLINE2 configuration.");
    }
    return {};
}

bool writeUcConfigForMode(const QString& configPath, SteamApiMode mode, const QString& appId,
                          const UcEosConfig& eos, const UcPhotonConfig& photon)
{
    UcIniConfig config;
    config.eos = eos;
    if (ucEosDefaultsNoPresence(appId) && !eos.allowPresence)
        config.eos.noPresence = true;
    if (ucEosDefaultsSteamAccounts(appId) && !eos.disableSteamAccounts)
        config.eos.steamAccounts = true;
    config.photon = photon;
    if (mode != SteamApiMode::UcOnline2)
        return true;
    const auto workshop = readForeignWorkshop(configPath);
    if (!workshop)
        return false;
    config.workshop = *workshop;
    if (ucConfig(appId, config).size() > maxUcConfigBytes)
        return false;
    return save(configPath, ucConfig(appId, config));
}

bool recordAppId(QJsonObject& state, const QString& path)
{
    if (!QFileInfo::exists(path))
        return true;
    const auto previous = fileData(path);
    if (previous.isNull())
        return false;
    state.insert(QStringLiteral("originalAppId"), QString::fromLatin1(previous.toBase64()));
    return true;
}

QString saveRestorePoint(const QString& backup, const QByteArray& original,
                         const QString& statePath, const QJsonObject& state)
{
    // An interruption after writing the backup but before saving state leaves an
    // orphan backup. Reuse it only if the original file is still intact.
    const bool backedUp = QFileInfo::exists(backup);
    if (backedUp && fileData(backup) != original)
        return message("Could not safely back up the game's existing Steam API files.");

    if (!backedUp && !save(backup, original))
        return message("Could not back up the original Steam API DLL.");
    if (!save(statePath, QJsonDocument(state).toJson())) {
        if (!backedUp)
            QFile::remove(backup);
        return message("Could not save the compatibility settings.");
    }

    return {};
}

QString enableSteamApiMode(const QDir& root, const QString& statePath, const QString& executable,
                           const QString& appId, const QString& replacement, SteamApiMode mode,
                           const QString& dll, const UcEosConfig& eos,
                           const UcPhotonConfig& photon)
{
    const QFileInfo exe(executable);
    const QString relative = root.relativeFilePath(dll);
    if (safeDllPath(root, relative).isEmpty())
        return message("Could not safely back up the game's existing Steam API files.");
    const QString backup = dll + QLatin1String(kBackup);
    const QDir appDir = mode == SteamApiMode::Offline
        ? QFileInfo(dll).dir() : QDir(runtimeConfigDirectory(root, exe));
    const QString appIdPath = appDir.filePath(QLatin1String(kAppId));
    const QByteArray original = fileData(dll);
    const QByteArray incoming = fileData(replacement);
    if (original.isEmpty() || incoming.isEmpty() || QFileInfo(appIdPath).isSymLink()
        || appDir.path().isEmpty())
        return message("Could not safely back up the game's existing Steam API files.");
    const bool online = detectOnlineFixOverlay(root.path()).enabled;
    QJsonObject state{{QStringLiteral("dll"), relative}, {QStringLiteral("replacement"), digest(incoming)},
                      {QStringLiteral("appId"), appId}, {QStringLiteral("onlineFix"), online}};
    state.insert(QStringLiteral("executable"), root.relativeFilePath(exe.canonicalFilePath()));
    state.insert(QStringLiteral("originalHash"), digest(original));
    const QString configPath = appDir.filePath(QLatin1String(kUcConfig));
    if (mode == SteamApiMode::UcOnline2) {
        const auto relativeConfig = relativeConfigDirectory(root, appDir.path());
        if (relativeConfig.isEmpty())
            return message("Could not safely back up the game's existing Steam API files.");
        state.insert(QStringLiteral("configDir"), relativeConfig);
        if (!recordUcConfig(state, configPath))
            return message("Could not back up the existing UC-ONLINE2 configuration.");
    }
    if (!recordAppId(state, appIdPath))
        return message("Could not back up the existing Steam app ID file.");
    const auto backupError = saveRestorePoint(backup, original, statePath, state);
    if (!backupError.isEmpty())
        return backupError;

    const bool usePlugins = isUcMode(state) && peImageBits(executable) == 64;
    QString error;
    ResolvedPhotonConfig resolved;
    if (usePlugins) {
        const auto detected = detectGameComponents(root.path(), executable);
        resolved = resolveUcPhotonConfig(photon, detected.photon);
        error = syncUcPlugins(statePath, appDir, state, detected, resolved);
    }
    if (error.isEmpty()
        && (!online || setOnlineFixOverlayEnabled(root.path(), false, &error))
        && save(dll, incoming)
        && save(appIdPath, isUcMode(state) ? QByteArray(kUcMultiplayerId) : appId.toLatin1())
        && writeUcConfigForMode(configPath, mode, appId, usePlugins ? eos : UcEosConfig{},
                                resolved.config))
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

static std::optional<UcIniConfig> managedUcConfig(
    const QString& installPath, const std::function<void(UcIniConfig&)>& edit = {})
{
    const auto canonical = QFileInfo(installPath).canonicalFilePath();
    if (installPath.isEmpty() || canonical.isEmpty())
        return std::nullopt;
    const QDir root(canonical);
    QLockFile lock(root.filePath(QLatin1String(kSteamApiModeState)) + QStringLiteral(".lock"));
    if (edit && !lock.tryLock())
        return std::nullopt;
    auto state = readState(root);
    if (!isUcMode(state))
        return std::nullopt;
    const auto dll = safeDllPath(root, state.value(QStringLiteral("dll")).toString());
    const auto dir = configDirectory(root, state, dll);
    if (dll.isEmpty() || dir.isEmpty())
        return std::nullopt;
    const auto path = QDir(dir).filePath(QLatin1String(kUcConfig));
    const auto id = state.value(QStringLiteral("appId")).toString();
    // Serialize title mod operations with all other managed UC INI edits.
    QLockFile ioLock(path + ".operations.lock");
    if (!ioLock.tryLock())
        return std::nullopt;
    state = readState(root);
    auto current = readUcConfig(path, id);
    if (!current || !edit)
        return current;
    const auto original = fileData(path);
    edit(*current);
    if (fileData(path) == original) {
        const auto desired = ucConfig(id, *current);
        if (desired.size() > maxUcConfigBytes || !save(path, desired))
            return std::nullopt;
        return current;
    }
    // The exporter replaces the raw section and its ownership checksum.
    // Reparse it before serializing instead of discarding the new entries.
    auto edited = readUcConfig(path, id);
    const bool valid = edited && edited->overlay == current->overlay
        && edited->realFriendGame == current->realFriendGame && edited->eos == current->eos
        && edited->dlc == current->dlc && edited->photon == current->photon;
    if (!valid) {
        save(path, original);
        return std::nullopt;
    }
    current = std::move(edited);
    const auto desired = ucConfig(id, *current);
    if (desired.size() > maxUcConfigBytes || (fileData(path) != desired && !save(path, desired))) {
        save(path, original);
        return std::nullopt;
    }
    return current;
}

std::optional<UcOptions> ucOptions(const QString& installPath)
{
    const auto config = managedUcConfig(installPath);
    if (!config)
        return std::nullopt;
    return UcOptions{.overlay = config->overlay, .listInstalledDlc = !config->dlc.isEmpty(),
                     .realFriendGame = config->realFriendGame.value_or(false),
                     .eos = config->eos, .photon = config->photon};
}

std::optional<bool> ucSteamOverlay(const QString& installPath)
{
    const auto options = ucOptions(installPath);
    return options ? std::optional<bool>(options->overlay) : std::nullopt;
}

bool synchronizeUcWorkshop(const QString& installPath, const QList<UcWorkshopItem>& items)
{
    const auto canonical = QFileInfo(installPath).canonicalFilePath();
    if (canonical.isEmpty() || installedSteamApiMode(canonical) != SteamApiMode::UcOnline2)
        return items.isEmpty();
    const auto appFile = managedSteamAppIdFile(canonical);
    if (appFile.isEmpty())
        return false;
    const auto ini = QFileInfo(appFile).dir().filePath(QLatin1String(kUcConfig));
    bool exported = false;
    const auto config = managedUcConfig(canonical, [&](UcIniConfig&) {
        exported = writeUcWorkshop(canonical, ini, items);
    });
    return exported && config.has_value();
}




bool setUcSteamOverlay(const QString& installPath, bool enabled)
{
    return managedUcConfig(installPath, [enabled](UcIniConfig& config) {
        config.overlay = enabled;
    }).has_value();
}

bool setUcRealFriendGame(const QString& installPath, bool enabled)
{
    return managedUcConfig(installPath, [enabled](UcIniConfig& config) {
        config.realFriendGame = enabled;
    }).has_value();
}

bool setUcInstalledDlc(const LibraryGame& game, bool enabled)
{
    return managedUcConfig(game.installPath, [&](UcIniConfig& config) {
        config.dlc = enabled ? installedDlcSection(game) : QByteArray();
    }).has_value();
}

bool setUcEosConfig(const QString& installPath, const UcEosConfig& eos)
{
    return managedUcConfig(installPath, [&](UcIniConfig& config) {
        config.eos = eos;
    }).has_value();
}

static bool restoreMigratedUcIni(const QDir& oldQ, const QDir& newQ, const QJsonObject& state,
                                 QJsonObject& next)
{
    const QString oldIni = oldQ.filePath(QLatin1String(kUcConfig));
    const QString newIni = newQ.filePath(QLatin1String(kUcConfig));
    const bool haveOldIni = QFileInfo::exists(oldIni);
    const bool haveNewIni = QFileInfo::exists(newIni);
    if (haveOldIni && haveNewIni && fileData(oldIni) != fileData(newIni))
        return false;
    const bool hasOriginal = state.contains(QStringLiteral("originalUcConfig"));
    if (!haveOldIni) {
        if (!hasOriginal)
            return true;
        const auto previous = QByteArray::fromBase64(
            state.value(QStringLiteral("originalUcConfig")).toString().toLatin1());
        next.remove(QStringLiteral("originalUcConfig"));
        return save(oldIni, previous);
    }
    const auto managed = fileData(oldIni);
    if (managed.isNull())
        return false;
    if (!haveNewIni && !save(newIni, managed))
        return false;
    if (hasOriginal) {
        const auto previous = QByteArray::fromBase64(
            state.value(QStringLiteral("originalUcConfig")).toString().toLatin1());
        next.remove(QStringLiteral("originalUcConfig"));
        return save(oldIni, previous);
    }
    const auto gameId = state.value(QStringLiteral("appId")).toString();
    if (!readOverlay(oldIni, gameId).has_value()
        && !preserveEdits(oldIni, ucConfig(gameId), QJsonValue()))
        return false;
    next.remove(QStringLiteral("originalUcConfig"));
    return QFile::remove(oldIni);
}

static bool restoreMigratedUcAppId(const QDir& oldQ, const QDir& newQ, const QJsonObject& state,
                                   QJsonObject& next)
{
    const QString oldApp = oldQ.filePath(QLatin1String(kAppId));
    const QString newApp = newQ.filePath(QLatin1String(kAppId));
    if (!preserveAppIdEdits(oldApp, state))
        return false;
    if (QFileInfo::exists(oldApp)) {
        if (state.contains(QStringLiteral("originalAppId"))) {
            const auto previous = QByteArray::fromBase64(
                state.value(QStringLiteral("originalAppId")).toString().toLatin1());
            if (!save(oldApp, previous))
                return false;
        } else if (!QFile::remove(oldApp)) {
            return false;
        }
    }
    if (QFileInfo::exists(newApp)) {
        const auto previous = fileData(newApp);
        if (previous.isNull())
            return false;
        next.insert(QStringLiteral("originalAppId"), QString::fromLatin1(previous.toBase64()));
    } else {
        next.remove(QStringLiteral("originalAppId"));
    }
    return save(newApp, QByteArray(kUcMultiplayerId));
}

static bool migrateUcConfigDirectory(const QString& oldDir, const QString& newDir,
                                     const QJsonObject& state, QJsonObject& next, bool& changed)
{
    if (QDir::cleanPath(oldDir) == QDir::cleanPath(newDir))
        return true;
    const QDir oldQ(oldDir);
    const QDir newQ(newDir);
    if (!oldQ.exists() || !newQ.exists())
        return false;
    if (!restoreMigratedUcIni(oldQ, newQ, state, next)
        || !restoreMigratedUcAppId(oldQ, newQ, state, next)
        || !removeRecordedUcPlugin(oldQ, state)
        || !removeRecordedUcOverlayProxy(oldQ, state))
        return false;
    next.remove(QStringLiteral("plugin"));
    next.remove(QStringLiteral("pluginReplacement"));
    next.remove(QStringLiteral("unityPlugin"));
    next.remove(QStringLiteral("unityPluginReplacement"));
    next.remove(QStringLiteral("photonPlugin"));
    next.remove(QStringLiteral("photonPluginReplacement"));
    next.remove(QStringLiteral("pluginFolderCreated"));
    next.remove(QStringLiteral("overlayProxy"));
    next.remove(QStringLiteral("overlayProxyReplacement"));
    changed = true;
    return true;
}

// Keep the original backup reachable by the current state file until the
// replacement state has committed. Undo only writes made by this attempt.
struct DllMigration {
    QString oldPath;
    QString newPath;
    QByteArray original;
    QByteArray replacement;
    bool installed = false;
    bool restored = false;

    ~DllMigration()
    {
        if (restored)
            save(oldPath, replacement);
        if (installed && save(newPath, original))
            QFile::remove(newPath + QLatin1String(kBackup));
    }

    void commit()
    {
        if (restored)
            QFile::remove(oldPath + QLatin1String(kBackup));
        installed = restored = false;
    }
};

static bool migrateDllTarget(DllMigration& migration, const QDir& root, const QFileInfo& exeInfo, int bits,
                             const QJsonObject& state, QJsonObject& next, bool& changed)
{
    const QString oldDll = safeDllPath(root, state.value(QStringLiteral("dll")).toString());
    if (oldDll.isEmpty())
        return false;
    const QString desiredDll = preferredEngineSteamLibrary(root, exeInfo, bits);
    if (desiredDll.isEmpty()
        || QFileInfo(oldDll).canonicalFilePath() == QFileInfo(desiredDll).canonicalFilePath())
        return true;
    const auto original = fileData(oldDll + QLatin1String(kBackup));
    const auto current = fileData(oldDll);
    const auto engineCurrent = fileData(desiredDll);
    const auto expectedOriginal = state.value(QStringLiteral("originalHash")).toString();
    const auto expectedReplacement = state.value(QStringLiteral("replacement")).toString();
    if (original.isEmpty() || current.isEmpty() || engineCurrent.isEmpty()
        || digest(original) != expectedOriginal || digest(current) != expectedReplacement)
        return false;
    const QString backup = desiredDll + QLatin1String(kBackup);
    migration.oldPath = oldDll;
    migration.newPath = desiredDll;
    migration.original = original;
    migration.replacement = current;
    if (digest(engineCurrent) != expectedReplacement
        || digest(fileData(backup)) != expectedOriginal) {
        if (digest(engineCurrent) != expectedOriginal || QFileInfo::exists(backup))
            return false;
        if (!save(backup, engineCurrent))
            return false;
        if (!save(desiredDll, current)) {
            QFile::remove(backup);
            return false;
        }
        migration.installed = true;
    }
    if (!save(oldDll, original))
        return false;
    migration.restored = true;
    next.insert(QStringLiteral("dll"), root.relativeFilePath(desiredDll));
    changed = true;
    return true;
}

// Keep both directories recoverable until the new state file commits.
// A null byte array records absence, distinct from an existing empty file.
static bool snapshotUcLayout(const QDir& from, const QDir& to, const QJsonObject& state,
                             QMap<QString, QByteArray>& files)
{
    if (from == to)
        return true;
    const auto capture = [&](const QString& path) {
        const QFileInfo info(path);
        if (info.isSymLink())
            return false;
        if (!info.exists()) {
            files.insert(path, QByteArray());
            return true;
        }
        if (!info.isFile() || info.canonicalFilePath() != info.absoluteFilePath())
            return false;
        const auto bytes = fileData(path);
        if (bytes.isNull())
            return false;
        files.insert(path, bytes);
        return true;
    };
    for (const auto& dir : {from, to}) {
        if (!capture(dir.filePath(QLatin1String(kAppId)))
            || !capture(dir.filePath(QLatin1String(kUcConfig))))
            return false;
    }
    // Only the old directory's recorded plugins can be removed by migration.
    const struct { const char* key; const char* path; } plugins[] = {
        {"plugin", ".sprout-uc-online2-plugins/EOS_custom.dll"},
        {"unityPlugin", ".sprout-uc-online2-plugins/unity_auth_bypass.dll"},
        {"photonPlugin", ".sprout-uc-online2-plugins/photon_universal.dll"},
        {"overlayProxy", "version.dll"},
    };
    for (const auto& plugin : plugins) {
        if (state.value(QLatin1String(plugin.key)).toString() != QLatin1String(plugin.path))
            continue;
        const auto path = from.filePath(QLatin1String(plugin.path));
        if (QFileInfo::exists(path) && !capture(path))
            return false;
    }
    return true;
}

// Earlier UC installs kept the config beside an Unreal bootstrapper and/or
// replaced a duplicate Steam DLL beside the selected executable. Move those
// Sprout-owned files to the shipping process's real locations in place.
static bool migrateUcLayout(const QDir& root, const QString& statePath, QJsonObject& state)
{
    if (!isUcMode(state))
        return true;
    const auto exe = managedSteamExecutable(root.path());
    if (exe.isEmpty())
        return false;
    const QFileInfo exeInfo(exe);
    if (!exeInfo.isFile() || exeInfo.isSymLink())
        return false;
    const QString oldDir = configDirectory(root, state, state.value(QStringLiteral("dll")).toString());
    const QString newDir = runtimeConfigDirectory(root, exeInfo);
    if (oldDir.isEmpty() || newDir.isEmpty())
        return false;
    const auto relative = relativeConfigDirectory(root, newDir);
    if (relative.isEmpty())
        return false;
    DllMigration migration;
    QJsonObject next = state;
    bool changed = false;
    QMap<QString, QByteArray> files;
    if (!snapshotUcLayout(QDir(oldDir), QDir(newDir), state, files)
        || !migrateDllTarget(migration, root, exeInfo, 64, state, next, changed))
        return false;
    auto rollback = qScopeGuard([&] {
        for (auto it = files.cbegin(); it != files.cend(); ++it) {
            const QFileInfo info(it.key());
            if (it.value().isNull()) {
                if (info.exists())
                    QFile::remove(it.key());
            } else if (!info.exists() || fileData(it.key()) != it.value()) {
                QDir().mkpath(info.absolutePath());
                save(it.key(), it.value());
            }
        }
    });
    if (!migrateUcConfigDirectory(oldDir, newDir, state, next, changed))
        return false;
    if (state.value(QStringLiteral("configDir")).toString() != relative) {
        next.insert(QStringLiteral("configDir"), relative);
        changed = true;
    }
    if (!changed)
        return true;
    if (!save(statePath, QJsonDocument(next).toJson()))
        return false;
    rollback.dismiss();
    migration.commit();
    state = next;
    return true;
}

// A null buffer denotes an absent file, distinct from a saved empty file.
struct OfflineAppIdMigration {
    QString oldPath;
    QString newPath;
    QByteArray oldId;
    QByteArray newId;
    bool oldWritten = false;
    bool newWritten = false;

    static bool read(const QString& path, QByteArray& data)
    {
        const QFileInfo file(path);
        if (file.isSymLink())
            return false;
        if (!file.exists())
            return true;
        data = fileData(path);
        return !data.isNull();
    }

    bool capture(const QJsonObject& state)
    {
        return oldPath == newPath
            || (read(oldPath, oldId) && read(newPath, newId)
                && (oldId.isNull() || managedId(state, oldId.trimmed())));
    }

    static bool restore(const QString& path, const QByteArray& data)
    {
        if (data.isNull())
            return !QFileInfo::exists(path) || QFile::remove(path);
        return save(path, data);
    }

    bool apply(QJsonObject& next)
    {
        if (oldPath == newPath)
            return true;
        const auto key = QStringLiteral("originalAppId");
        const auto previous = next.value(key);
        if (previous.isUndefined()) {
            if (!restore(oldPath, {}))
                return false;
        } else if (!save(oldPath, QByteArray::fromBase64(previous.toString().toLatin1()))) {
            return false;
        }
        oldWritten = true;
        if (newId.isNull())
            next.remove(key);
        else
            next.insert(key, QString::fromLatin1(newId.toBase64()));
        newWritten = save(newPath, next.value(QStringLiteral("appId")).toString().toLatin1());
        return newWritten;
    }

    void rollback() const
    {
        if (newWritten)
            restore(newPath, newId);
        if (oldWritten)
            restore(oldPath, oldId);
    }
};

// An earlier Offline Mode selection could pick a duplicate Steam API DLL beside
// the executable instead of the copy the engine actually loads. Move the active
// replacement (and its app ID file) to the engine copy in place.
static bool migrateOfflineLayout(const QDir& root, const QString& statePath, QJsonObject& state)
{
    if (isUcMode(state))
        return true;
    const auto exe = managedSteamExecutable(root.path());
    if (exe.isEmpty())
        return true;
    const QFileInfo exeInfo(exe);
    if (!exeInfo.isFile() || exeInfo.isSymLink())
        return false;
    const int bits = peImageBits(exe);
    if (bits != 32 && bits != 64)
        return false;
    const QString oldDll = safeDllPath(root, state.value(QStringLiteral("dll")).toString());
    if (oldDll.isEmpty())
        return false;
    const QString desiredDll = preferredEngineSteamLibrary(root, exeInfo, bits);
    if (desiredDll.isEmpty()
        || QFileInfo(oldDll).canonicalFilePath() == QFileInfo(desiredDll).canonicalFilePath())
        return true;

    OfflineAppIdMigration ids{QFileInfo(oldDll).dir().filePath(QLatin1String(kAppId)),
                              QFileInfo(desiredDll).dir().filePath(QLatin1String(kAppId))};
    if (!ids.capture(state))
        return false;
    auto rollbackIds = qScopeGuard([&] { ids.rollback(); });
    DllMigration migration;
    QJsonObject next = state;
    bool changed = false;
    if (!migrateDllTarget(migration, root, exeInfo, bits, state, next, changed))
        return false;
    if (!changed)
        return true;
    if (!ids.apply(next) || !save(statePath, QJsonDocument(next).toJson()))
        return false;
    rollbackIds.dismiss();
    migration.commit();
    state = next;
    return true;
}

bool prepareOfflineMode(const QString& installPath, QString* error)
{
    const auto canonical = QFileInfo(installPath).canonicalFilePath();
    if (canonical.isEmpty())
        return false;
    const QDir root(canonical);
    const QString statePath = root.filePath(QLatin1String(kSteamApiModeState));
    QLockFile lock(statePath + QStringLiteral(".lock"));
    if (!lock.tryLock()) {
        if (error)
            *error = message("The compatibility mode is already being changed for this game.");
        return false;
    }
    QJsonObject state = readState(root);
    if (state.isEmpty() || isUcMode(state))
        return true;
    if (!migrateOfflineLayout(root, statePath, state)) {
        if (error)
            *error = message("Could not update Offline Mode files. Close the game, then choose Original files and select Offline Mode again.");
        return false;
    }
    return true;
}

bool prepareUcMultiplayer(const QString& installPath, const QString& gameId, QString* error,
                          const LibraryGame* game, GameDetection* detection, bool replacePhotonSettings,
                          bool* migratedPhotonMode,
                          std::optional<UcPhotonConfig>* migratedPreference)
{
    if (migratedPhotonMode)
        *migratedPhotonMode = false;
    if (migratedPreference)
        migratedPreference->reset();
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
    if (!migrateUcLayout(root, statePath, state))
        return false;
    const auto appFile = managedSteamAppIdFile(canonical);
    if (appFile.isEmpty())
        return false;
    const auto id = fileData(appFile).trimmed();
    const auto ini = QFileInfo(appFile).dir().filePath(QLatin1String(kUcConfig));
    auto parsed = readUcConfig(ini, gameId);
    if (!managedId(state, id) || !parsed.has_value())
        return false;

    const auto dll = state.value(QStringLiteral("dll")).toString();
    const QDir pluginDir = QFileInfo(appFile).dir();
    const auto executable = managedSteamExecutable(installPath);
    const auto detected = detectGameComponents(canonical, executable);
    if (detection)
        *detection = detected;
    bool migration = false;
    // Existing installs may predate the linked-account default. Apply it on
    // normal launch, while respecting the library's per-game opt-out.
    if (game && QFileInfo(dll).fileName().compare(dllName(64), Qt::CaseInsensitive) == 0
        && ucEosDefaultsSteamAccounts(gameId) && !parsed->eos.steamAccounts) {
        if (game->ucEosConfig.disableSteamAccounts)
            parsed->eos.disableSteamAccounts = true;
        if (!parsed->eos.disableSteamAccounts)
            parsed->eos.steamAccounts = true;
    }
    std::optional<UcPhotonConfig> preferenceToSave;
    if (QFileInfo(dll).fileName().compare(dllName(64), Qt::CaseInsensitive) == 0) {
        const auto saved = game ? game->ucPhotonConfig : UcPhotonConfig{};
        const auto overrides = replacePhotonSettings
            ? saved : ucPhotonPreferenceForInstall(saved, parsed->photon);
        auto components = detected.photon;
        const auto preference = ucPhotonPreferenceMode(overrides);
        if (components.isEmpty() && (preference == UcPhotonMode::Local
            || (preference == UcPhotonMode::KeepGameApp && parsed->photon.boltKeepGameApp)
            || (!game && parsed->photon.localMode)))
            components << (parsed->photon.boltKeepGameApp ? QStringLiteral("Bolt") : QStringLiteral("Realtime"));
        if (replacePhotonSettings
            && ((preference == UcPhotonMode::Local && !ucPhotonSupportsLocal(components))
                || (preference == UcPhotonMode::Cloud && !ucPhotonSupportsCloud(components)))) {
            if (error)
                *error = message("The selected Photon mode is unavailable for this game.");
            return false;
        }
        const auto photon = resolveUcPhotonConfig(overrides, components);
        migration = !replacePhotonSettings && preference == UcPhotonMode::Automatic
            && !parsed->photon.localMode && photon.config.localMode
            && (!parsed->photon.realtimeAppId.isEmpty() || !parsed->photon.voiceAppId.isEmpty());
        if (!replacePhotonSettings && photon.ready && overrides != saved)
            preferenceToSave = overrides;
        const auto failure = syncUcPlugins(statePath, pluginDir, state, detected, photon);
        if (!failure.isEmpty()) {
            if (error)
                *error = failure;
            return false;
        }
        parsed->photon = photon.config;
    } else if (!parsed->photon.localMode && !parsed->photon.boltKeepGameApp) {
        parsed->photon = {};
    }

    // Each atomic write is safe to retry. Leave the original restore records untouched.
    if (game && !parsed->dlc.isEmpty())
        parsed->dlc = installedDlcSection(*game);
    const auto desired = ucConfig(gameId, *parsed);
    if (desired.size() > maxUcConfigBytes)
        return false;
    if (id != kUcMultiplayerId && !save(appFile, QByteArray(kUcMultiplayerId)))
        return false;
    const bool success = fileData(ini) == desired || save(ini, desired);
    if (success && migratedPhotonMode)
        *migratedPhotonMode = migration;
    if (success && migratedPreference)
        *migratedPreference = preferenceToSave;
    return success;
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

QString managedRuntimeExecutable(const QString& installPath, const QString& executable)
{
    const auto shipping = unrealShippingExecutable(QDir(installPath), QFileInfo(executable));
    return shipping.isEmpty() ? executable : shipping;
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
    const QString configDir = isUcMode(state) ? configDirectory(root, state, dll) : QString();
    if (isUcMode(state)) {
        if (configDir.isEmpty())
            return {};
        const int bits = peImageBits(exe.absoluteFilePath());
        const auto runtimeExe = unrealShippingExecutable(root, exe);
        const QString expectedDir = state.contains(QStringLiteral("configDir"))
            ? QFileInfo(runtimeExe.isEmpty() ? exe.canonicalFilePath() : runtimeExe).absolutePath()
            : exe.canonicalPath();
        if (!bits || exe.isSymLink() || configDir != expectedDir
            || (state.contains(QStringLiteral("executable"))
                && state.value(QStringLiteral("executable")).toString() != root.relativeFilePath(exe.canonicalFilePath()))
            || QFileInfo(dll).fileName().toLower() != dllName(bits))
            return {};
    }
    const QDir appDir = isUcMode(state) ? QDir(configDir) : QFileInfo(dll).dir();
    const QString appIdPath = appDir.filePath(QLatin1String(kAppId));
    if (QFileInfo(appIdPath).isSymLink()
        || !managedId(state, fileData(appIdPath).trimmed())
        || digest(fileData(dll)) != state.value(QStringLiteral("replacement")).toString())
        return {};
    if (isUcMode(state)) {
        const QString config = appDir.filePath(QLatin1String(kUcConfig));
        if (!readOverlay(config, state.value(QStringLiteral("appId")).toString()).has_value())
            return {};
    }
    return dll;
}

QString changeSteamApiMode(const QString& installPath, const QString& executable,
                           const QString& appId, const QString& replacement, SteamApiMode mode,
                           const UcEosConfig& eos, const UcPhotonConfig& photon)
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
    return enableSteamApiMode(root, statePath, executable, appId, replacement, mode, dll, eos,
                              photon);
}

} // namespace arachnel::core
