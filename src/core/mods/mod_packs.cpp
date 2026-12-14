#include "mod_packs.h"

#include "mod_archive.h"
#include "mod_store.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QTemporaryDir>

#include <algorithm>
#include <utility>

namespace arachnel::mods {
namespace {

const QString configTarget = QStringLiteral("BepInEx/config");
const QString configId = QStringLiteral("sprout-bepinex-config");
const QString manifestName = QStringLiteral("manifest.json");
constexpr qint64 maxJsonBytes = 16 * 1024 * 1024;

ModResult invalidPack()
{
    return {false, QCoreApplication::translate("Mods", "The modpack is incomplete or invalid.")};
}

ModResult profileError()
{
    return {false, QCoreApplication::translate("Mods", "Could not read or update the mod profiles.")};
}

QString key(const QString& value)
{
    return value.normalized(QString::NormalizationForm_C).toCaseFolded();
}

bool linked(const QFileInfo& info)
{
    return info.isSymLink() || info.isJunction() || info.isShortcut();
}

bool outsideGame(const ModContext& ctx, const QString& directory)
{
    const QString game = key(QDir(ctx.gameRoot).canonicalPath());
    const QString path = key(QDir(directory).canonicalPath());
    return QDir::isAbsolutePath(ctx.gameRoot) && QDir::isAbsolutePath(directory)
        && !game.isEmpty() && !path.isEmpty() && path != game
        && !path.startsWith(game + '/');
}

bool validId(const QString& id)
{
    static const QRegularExpression pattern(QStringLiteral("\\A[A-Za-z0-9_-]{1,96}\\z"));
    return pattern.match(id).hasMatch();
}

bool readIds(const QJsonValue& value, QStringList& ids)
{
    if (!value.isArray())
        return false;
    QSet<QString> seen;
    for (const auto& item : value.toArray()) {
        const QString id = item.toString();
        if (!validId(id) || seen.contains(key(id)))
            return false;
        seen.insert(key(id));
        ids.append(id);
    }
    return true;
}

QJsonObject readJson(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > maxJsonBytes)
        return {};
    const QByteArray data = file.read(maxJsonBytes + 1);
    if (data.size() > maxJsonBytes || file.error() != QFile::NoError)
        return {};
    return QJsonDocument::fromJson(data).object();
}

bool writeJson(const QString& path, const QJsonObject& object)
{
    const QByteArray data = QJsonDocument(object).toJson(QJsonDocument::Compact);
    QSaveFile file(path);
    return data.size() <= maxJsonBytes && file.open(QIODevice::WriteOnly)
        && file.write(data) == data.size() && file.commit();
}

QString profilesPath(const ModContext& ctx)
{
    return QDir(ctx.dataRoot).filePath(QStringLiteral("profiles.json"));
}

bool validName(const QString& name)
{
    static const QRegularExpression forbidden(QStringLiteral(R"([\p{C}<>:"/\\|?*])"));
    return !name.isEmpty() && name.size() <= 96 && name == name.trimmed()
        && !name.endsWith('.') && !name.contains(forbidden);
}

bool loadProfiles(const ModContext& ctx, QJsonObject& profiles)
{
    const QFileInfo file(profilesPath(ctx));
    if (!outsideGame(ctx, ctx.dataRoot) || linked(file))
        return false;
    if (!file.exists())
        return true;
    if (!file.isFile())
        return false;
    const auto root = readJson(file.filePath());
    if (root.value("version").toInt() != 1 || !root.value("profiles").isObject())
        return false;
    profiles = root.value("profiles").toObject();
    for (auto it = profiles.begin(); it != profiles.end(); ++it) {
        QStringList ids;
        if (!validName(it.key()) || !readIds(it.value(), ids))
            return false;
    }
    return true;
}

ModResult storeProfiles(const ModContext& ctx, const QJsonObject& profiles)
{
    if (!writeJson(profilesPath(ctx), {{"version", 1}, {"profiles", profiles}}))
        return profileError();
    return {true, {}};
}

} // namespace

QStringList profileNames(const ModContext& ctx)
{
    QJsonObject profiles;
    return loadProfiles(ctx, profiles) ? profiles.keys() : QStringList{};
}

ModResult saveProfile(const ModContext& ctx, const QString& name)
{
    if (!validName(name))
        return {false, QCoreApplication::translate("Mods", "Invalid profile name.")};
    QString error;
    const auto mods = installedMods(ctx, &error);
    if (!error.isEmpty())
        return {false, error};
    QJsonObject profiles;
    // installedMods has validated the context, including disjoint game and data paths.
    if (!QDir().mkpath(ctx.dataRoot) || !loadProfiles(ctx, profiles))
        return profileError();
    QJsonArray enabled;
    for (const auto& entry : mods) {
        const auto mod = entry.toMap();
        if (mod.value("enabled").toBool())
            enabled.append(mod.value("id").toString());
    }
    QStringList checked;
    if (!readIds(enabled, checked))
        return profileError();
    profiles.insert(name, enabled);
    return storeProfiles(ctx, profiles);
}

ModResult activateProfile(const ModContext& ctx, const QString& name)
{
    QJsonObject profiles;
    QStringList ids;
    if (!loadProfiles(ctx, profiles) || !readIds(profiles.value(name), ids))
        return profileError();
    return applyProfile(ctx, ids);
}

ModResult deleteProfile(const ModContext& ctx, const QString& name)
{
    QJsonObject profiles;
    if (!loadProfiles(ctx, profiles) || !profiles.contains(name))
        return profileError();
    profiles.remove(name);
    return storeProfiles(ctx, profiles);
}

namespace {

bool safePart(const QString& part)
{
    static const QSet<QString> reserved{"steam_api.dll", "steam_api64.dll", "steam_appid.txt",
                                       "steam_emu.ini"};
    static const QRegularExpression forbidden(QStringLiteral(R"([\x00-\x1f\x7f<>:"/\\|?*])"));
    static const QRegularExpression device(
        QStringLiteral(R"(^(?:con|prn|aux|nul|clock\$|conin\$|conout\$|(?:com|lpt)[0-9¹²³]) *(?:\.|$))"),
        QRegularExpression::CaseInsensitiveOption);
    return !part.isEmpty() && part.toUtf8().size() <= 255 && !part.endsWith('.') && !part.endsWith(' ')
        && !part.endsWith(".lnk", Qt::CaseInsensitive)
        && !part.startsWith(".sprout", Qt::CaseInsensitive)
        && !part.startsWith(".arachnel", Qt::CaseInsensitive) && !reserved.contains(key(part))
        && !forbidden.match(part).hasMatch() && !device.match(part).hasMatch();
}

bool safeTarget(const QString& target)
{
    if (target.isEmpty())
        return true;
    const auto parts = target.split('/');
    return parts.size() <= 64 && std::all_of(parts.begin(), parts.end(), safePart);
}

// Resolve the complete enabled set without recursing through untrusted dependencies.
bool validPackages(const QList<ModInput>& packages)
{
    QSet<QString> ids;
    QHash<QString, qsizetype> pending;
    QMultiHash<QString, QString> dependents;
    QStringList ready;
    for (const auto& mod : packages) {
        if (!validId(mod.id) || ids.contains(key(mod.id)) || !safeTarget(mod.target)
            || mod.dependencies.size() != QSet<QString>(mod.dependencies.cbegin(),
                                                        mod.dependencies.cend()).size())
            return false;
        if (key(mod.id) == configId && (mod.id != configId || mod.target != configTarget))
            return false;
        ids.insert(key(mod.id));
        if (mod.dependencies.isEmpty())
            ready.append(mod.id);
        else
            pending.insert(mod.id, mod.dependencies.size());
        for (const auto& dep : mod.dependencies)
            dependents.insert(dep, mod.id);
    }
    while (!ready.isEmpty()) {
        const auto id = ready.takeLast();
        for (const auto& child : dependents.values(id)) {
            if (--pending[child] == 0)
                ready.append(child);
        }
    }
    return !packages.isEmpty()
        && std::all_of(pending.cbegin(), pending.cend(), [](qsizetype n) { return n == 0; });
}

QString digest(const QString& path)
{
    QFile file(path);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!file.open(QIODevice::ReadOnly) || !hash.addData(&file) || file.error() != QFile::NoError)
        return {};
    return QString::fromLatin1(hash.result().toHex());
}

// With a destination, hash the staged copy. Without one, hash the extracted files.
bool scanTree(const QString& source, const QString& destination, QJsonObject& hashes,
              const QSet<QString>& excluded = {}, const QString& prefix = {}, int depth = 0)
{
    const QFileInfo root(source);
    if (depth > 64 || linked(root) || !root.isDir() || !root.isReadable())
        return false;
    const auto entries = QDir(source).entryInfoList(
        QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
    QSet<QString> names;
    for (const auto& entry : entries) {
        const QString name = entry.fileName();
        if (linked(entry) || !safePart(name) || names.contains(key(name)))
            return false;
        names.insert(key(name));
        const QString path = prefix + name;
        const QString target = destination.isEmpty() ? QString{} : QDir(destination).filePath(name);
        if (entry.isDir()) {
            if (!scanTree(entry.filePath(), target, hashes, excluded, path + '/', depth + 1))
                return false;
            continue;
        }
        if (!entry.isFile())
            return false;
        if (excluded.contains(key(path)))
            continue;
        if (!target.isEmpty() && (!QDir().mkpath(destination) || !QFile::copy(entry.filePath(), target)))
            return false;
        const QString hash = digest(target.isEmpty() ? entry.filePath() : target);
        if (hash.isEmpty())
            return false;
        hashes.insert(path, hash);
    }
    return true;
}

QString payloadFolder(const QString& root, const QString& id)
{
    // A valid ID can itself be a Windows device name.
    return QDir(root).filePath(QStringLiteral("payloads/mod-") + id);
}

QJsonObject metadata(const ModInput& mod, const QJsonObject& hashes)
{
    return {{"id", mod.id}, {"name", mod.name}, {"version", mod.version},
            {"source", mod.source}, {"sourceId", mod.sourceId}, {"target", mod.target},
            {"dependencies", QJsonArray::fromStringList(mod.dependencies)}, {"files", hashes}};
}

bool loadMetadata(const QJsonObject& json, ModInput& mod)
{
    for (const auto field : {"id", "name", "version", "source", "sourceId", "target"}) {
        if (!json.value(field).isString())
            return false;
    }
    mod.id = json.value("id").toString();
    mod.name = json.value("name").toString();
    mod.version = json.value("version").toString();
    mod.source = json.value("source").toString();
    mod.sourceId = json.value("sourceId").toString();
    mod.target = json.value("target").toString();
    return readIds(json.value("dependencies"), mod.dependencies);
}

ModResult collectMods(const ModContext& ctx, QList<ModInput>& packages, QSet<QString>& ownedConfig)
{
    QString error;
    const auto installed = installedMods(ctx, &error);
    if (!error.isEmpty())
        return {false, error};
    for (const auto& entry : installed) {
        const auto row = entry.toMap();
        if (!row.value("enabled").toBool())
            continue;
        ModInput mod{row.value("id").toString(), row.value("name").toString(),
                     row.value("version").toString(), row.value("source").toString(),
                     row.value("sourceId").toString(), {}, row.value("target").toString(),
                     row.value("dependencies").toStringList()};
        if (!validId(mod.id))
            return invalidPack();
        if (mod.id == configId && mod.target == configTarget)
            continue;
        const QString prefix = key(configTarget) + '/';
        for (const auto& path : row.value("files").toStringList()) {
            if (key(path).startsWith(prefix))
                ownedConfig.insert(key(path).mid(prefix.size()));
        }
        mod.folder = modPayload(ctx, mod.id);
        if (!QDir::isAbsolutePath(mod.folder))
            return invalidPack();
        packages.append(mod);
    }
    return {true, {}};
}

ModResult appendConfig(const ModContext& ctx, const QString& stage, const QSet<QString>& owned,
                       QJsonArray& entries)
{
    const QDir game(ctx.gameRoot);
    const QFileInfo config(game.filePath(configTarget));
    if (linked(QFileInfo(game.filePath("BepInEx"))) || linked(config))
        return invalidPack();
    if (!config.exists())
        return {true, {}};
    QJsonObject hashes;
    if (!scanTree(config.filePath(), payloadFolder(stage, configId), hashes, owned))
        return {false, QCoreApplication::translate("Mods", "Could not copy BepInEx configuration.")};
    if (!hashes.isEmpty()) {
        ModInput mod;
        mod.id = configId;
        mod.name = QCoreApplication::translate("Mods", "BepInEx configuration");
        mod.source = QStringLiteral("local");
        mod.target = configTarget;
        entries.append(metadata(mod, hashes));
    }
    return {true, {}};
}

bool sameGame(const ModContext& ctx, const QJsonObject& manifest)
{
    if (!manifest.value("appId").isString() || !manifest.value("gameId").isString())
        return false;
    if (manifest.value("appId").toString() != ctx.appId)
        return false;
    return !ctx.appId.isEmpty()
        || (!ctx.gameId.isEmpty() && manifest.value("gameId").toString() == ctx.gameId);
}

bool validLayout(const QDir& root, const QList<ModInput>& packages)
{
    constexpr auto filters = QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot;
    const auto names = root.entryList(filters);
    if (names.size() != 2 || !names.contains(manifestName) || !names.contains("payloads"))
        return false;
    const auto folders = QDir(root.filePath("payloads")).entryList(filters);
    QSet<QString> expected;
    for (const auto& mod : packages)
        expected.insert(QFileInfo(payloadFolder(root.path(), mod.id)).fileName());
    return expected == QSet<QString>(folders.begin(), folders.end());
}

bool safeOutput(const ModContext& ctx, const QFileInfo& output)
{
    if (!outsideGame(ctx, ctx.dataRoot) || !outsideGame(ctx, output.absolutePath())
        || linked(output) || !safePart(output.fileName()))
        return false;
    const auto parent = key(output.dir().canonicalPath());
    const auto data = key(QDir(ctx.dataRoot).canonicalPath());
    return parent != data && !parent.startsWith(data + '/');
}

} // namespace

ModResult exportPack(const ModContext& ctx, const QString& outputPath, bool includeConfig)
{
    if (!safeOutput(ctx, QFileInfo(outputPath)) || (ctx.appId.isEmpty() && ctx.gameId.isEmpty()))
        return invalidPack();
    QList<ModInput> packages;
    QSet<QString> ownedConfig;
    const auto result = collectMods(ctx, packages, ownedConfig);
    if (!result.ok)
        return result;
    if (packages.isEmpty())
        return {false, QCoreApplication::translate("Mods", "Enable at least one mod to export a modpack.")};
    if (!validPackages(packages))
        return invalidPack();
    QTemporaryDir stage(QDir(ctx.dataRoot).filePath(QStringLiteral("pack-XXXXXX")));
    if (!stage.isValid())
        return {false, QCoreApplication::translate("Mods", "Could not create the modpack folder.")};
    QJsonArray entries;
    for (const auto& mod : std::as_const(packages)) {
        QJsonObject hashes;
        if (!scanTree(mod.folder, payloadFolder(stage.path(), mod.id), hashes))
            return {false, QCoreApplication::translate("Mods", "Could not copy the modpack files.")};
        if (hashes.isEmpty())
            return invalidPack();
        entries.append(metadata(mod, hashes));
    }
    if (includeConfig) {
        const auto config = appendConfig(ctx, stage.path(), ownedConfig, entries);
        if (!config.ok)
            return config;
    }
    const QJsonObject manifest{{"version", 1}, {"appId", ctx.appId}, {"gameId", ctx.gameId},
                               {"packages", entries}};
    if (!writeJson(stage.filePath(manifestName), manifest))
        return {false, QCoreApplication::translate("Mods", "Could not save the modpack manifest.")};
    return writeModZip(stage.path(), outputPath);
}

ModResult preparePack(const ModContext& ctx, const QString& archivePath,
                      const QString& emptyDestination, QList<ModInput>& packages)
{
    packages.clear();
    const QFileInfo destination(emptyDestination);
    if (!destination.isAbsolute() || linked(destination)
        || !outsideGame(ctx, destination.exists() ? emptyDestination : destination.absolutePath()))
        return invalidPack();
    const auto extracted = extractModArchive(archivePath, emptyDestination);
    if (!extracted.ok)
        return extracted;
    const QDir root(emptyDestination);
    const QFileInfo file(root.filePath(manifestName));
    if (linked(file) || !file.isFile() || linked(QFileInfo(root.filePath("payloads"))))
        return invalidPack();
    const auto manifest = readJson(file.filePath());
    if (manifest.value("version").toInt() != 1)
        return invalidPack();
    if (!sameGame(ctx, manifest))
        return {false, QCoreApplication::translate("Mods", "This modpack is for a different game.")};
    const auto entries = manifest.value("packages").toArray();
    QList<ModInput> reviewed;
    for (const auto& entry : entries) {
        ModInput mod;
        if (!loadMetadata(entry.toObject(), mod))
            return invalidPack();
        reviewed.append(mod);
    }
    if (!validPackages(reviewed) || !validLayout(root, reviewed))
        return invalidPack();
    for (qsizetype i = 0; i < reviewed.size(); ++i) {
        auto& mod = reviewed[i];
        mod.folder = payloadFolder(emptyDestination, mod.id);
        QJsonObject hashes;
        if (!scanTree(mod.folder, {}, hashes) || hashes.isEmpty()
            || hashes != entries.at(i).toObject().value("files").toObject())
            return {false, QCoreApplication::translate("Mods", "Modpack file verification failed.")};
    }
    packages = std::move(reviewed);
    return {true, {}};
}

} // namespace arachnel::mods
