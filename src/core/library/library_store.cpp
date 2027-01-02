#include "library_store.h"

#include "catalog_types.h"
#include "private_file.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <QUuid>

#include <algorithm>
#include <utility>

namespace arachnel::core {

namespace {

QString eosAppId(const LibraryGame& game)
{
    const auto appId = game.steamAppId.trimmed();
    if (!appId.isEmpty())
        return appId;
    return game.id.startsWith(QStringLiteral("steam-")) ? game.id.mid(6) : QString();
}

QString libraryFilePath()
{
    const QString dir =
        QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dir);
    return dir + QStringLiteral("/library.json");
}

QJsonArray componentsToJson(const QVector<InstalledComponent>& components)
{
    QJsonArray array;
    for (const auto& component : components) {
        QJsonObject obj;
        obj.insert(QStringLiteral("id"), component.id);
        obj.insert(QStringLiteral("title"), component.title);
        obj.insert(QStringLiteral("uploadDate"), component.uploadDate);
        obj.insert(QStringLiteral("installed"), component.installed);
        obj.insert(QStringLiteral("enabled"), component.enabled);
        array.append(obj);
    }
    return array;
}

QVector<InstalledComponent> componentsFromJson(const QJsonArray& array)
{
    QVector<InstalledComponent> components;
    components.reserve(array.size());
    for (const QJsonValue& value : array) {
        const QJsonObject obj = value.toObject();
        InstalledComponent component;
        component.id = obj.value(QStringLiteral("id")).toString();
        component.title = obj.value(QStringLiteral("title")).toString();
        component.uploadDate = obj.value(QStringLiteral("uploadDate")).toString();
        component.installed = obj.value(QStringLiteral("installed")).toBool();
        // Missing key → on (legacy library.json).
        component.enabled = obj.contains(QStringLiteral("enabled"))
                                ? obj.value(QStringLiteral("enabled")).toBool()
                                : true;
        components.append(component);
    }
    return components;
}

QJsonArray launchOptionsToJson(const QVector<GameLaunchOption>& options)
{
    QJsonArray array;
    for (const auto& opt : options) {
        QJsonObject obj;
        obj.insert(QStringLiteral("id"), opt.id);
        obj.insert(QStringLiteral("title"), opt.title);
        obj.insert(QStringLiteral("executable"), opt.executable);
        obj.insert(QStringLiteral("workingDirectory"), opt.workingDirectory);
        obj.insert(QStringLiteral("arguments"), QJsonArray::fromStringList(opt.arguments));
        obj.insert(QStringLiteral("type"), opt.type);
        obj.insert(QStringLiteral("isDefault"), opt.isDefault);
        array.append(obj);
    }
    return array;
}

QVector<GameLaunchOption> launchOptionsFromJson(const QJsonArray& array)
{
    QVector<GameLaunchOption> options;
    options.reserve(array.size());
    for (const QJsonValue& value : array) {
        const QJsonObject obj = value.toObject();
        GameLaunchOption opt;
        opt.id = obj.value(QStringLiteral("id")).toString();
        opt.title = obj.value(QStringLiteral("title")).toString();
        opt.executable = obj.value(QStringLiteral("executable")).toString();
        opt.workingDirectory = obj.value(QStringLiteral("workingDirectory")).toString();
        const QJsonArray argsArr = obj.value(QStringLiteral("arguments")).toArray();
        for (const QJsonValue& a : argsArr)
            opt.arguments.append(a.toString());
        opt.type = obj.value(QStringLiteral("type")).toString();
        opt.isDefault = obj.value(QStringLiteral("isDefault")).toBool();
        options.append(opt);
    }
    return options;
}

} // namespace

LibraryStore::LibraryStore(QObject* parent)
    : LibraryStore(libraryFilePath(), parent)
{
}

LibraryStore::LibraryStore(const QString& filePath, QObject* parent)
    : QObject(parent), m_filePath(filePath)
{
    // upsertGame / setGames / removeGame each save; installs and cover applies fire them in
    // bursts, and every save rewrote the whole indented JSON. Coalesce into one write.
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(400);
    connect(&m_saveTimer, &QTimer::timeout, this, &LibraryStore::flush);
    if (QCoreApplication::instance())
        connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, this,
                &LibraryStore::flush);
}

LibraryStore::~LibraryStore()
{
    flush();
}

void LibraryStore::setGames(QVector<LibraryGame> games)
{
    if (m_blocked || m_cleared)
        return;
    QHash<QString, QString> retained;
    for (auto& game : games) {
        auto& secret = game.ucEosConfig.clientSecret;
        if (!secret.isEmpty()) {
            if (m_eosSecrets.value(game.id) != secret)
                m_eosVersions.insert(game.id, QUuid::createUuid().toString(QUuid::WithoutBraces));
            retained.insert(game.id, std::exchange(secret, QString{}));
        } else if (m_eosSecrets.contains(game.id))
            retained.insert(game.id, m_eosSecrets.value(game.id));
    }
    m_secretsDirty |= retained != m_eosSecrets;
    m_eosSecrets = std::move(retained);
    m_games = std::move(games);
    emit gamesChanged();
    save();
}

const LibraryGame* LibraryStore::gameById(const QString& id) const
{
    const QString resolved = repairCatalogEntryId(id);
    for (const auto& game : m_games) {
        if (game.id == resolved || game.id == id)
            return &game;
    }
    return nullptr;
}

void LibraryStore::upsertGame(LibraryGame game)
{
    if (m_blocked || m_cleared)
        return;
    if (!game.ucEosConfig.clientSecret.isEmpty())
        storeEosSecret(game);
    for (auto& existing : m_games) {
        if (existing.id == game.id) {
            existing = std::move(game);
            emit gamesChanged();
            save();
            return;
        }
    }
    m_games.append(std::move(game));
    emit gamesChanged();
    save();
}

void LibraryStore::removeGame(const QString& id)
{
    if (m_blocked || m_cleared)
        return;
    const auto it = std::find_if(m_games.begin(), m_games.end(),
                                 [&](const LibraryGame& game) { return game.id == id; });
    if (it == m_games.end())
        return;
    m_secretsDirty |= m_eosSecrets.remove(id) > 0;
    m_games.erase(it);
    emit gamesChanged();
    save();
}

void LibraryStore::recordPlaytime(const QString& id, qint64 deltaMs, qint64 sessionMs, bool ended)
{
    const LibraryGame* existing = gameById(id);
    if (!existing)
        return;
    LibraryGame updated = *existing;
    updated.playtimeMs = qMax<qint64>(0, updated.playtimeMs + deltaMs);
    if (ended && sessionMs > 0)
        updated.lastSessionMs = qMax<qint64>(0, sessionMs);
    upsertGame(updated);
    if (ended)
        flush();
}

void LibraryStore::setPlayStatus(const QString& id, const QString& status)
{
    if (!status.isEmpty() && status != QStringLiteral("backlog") && status != QStringLiteral("playing")
        && status != QStringLiteral("completed"))
        return;
    const auto* existing = gameById(id);
    if (!existing || existing->playStatus == status)
        return;
    LibraryGame updated = *existing;
    updated.playStatus = status;
    upsertGame(updated);
}

void LibraryStore::applyLibrary(const QJsonArray& array)
{
    m_saveTimer.stop();
    m_dirty = false;
    m_saveFailed = false;
    m_blocked = false;
    const auto path = m_filePath + QStringLiteral(".eos");
    QJsonObject secrets;
    m_eosSecrets.clear();
    m_eosVersions.clear();
    m_secretsDirty = false;
    m_secretsReadable = true;
    if (QFile::exists(path)) {
        const auto document = QJsonDocument::fromJson(readPrivateFile(path));
        m_secretsReadable = document.isObject();
        if (!m_secretsReadable)
            emit saveFailed(tr("Could not read the saved EOS secrets. Check file access and restart Sprout."));
        secrets = document.object();
    }
    bool migrateSecrets = false;
    bool migratePhoton = false;
    QVector<LibraryGame> games;
    games.reserve(array.size());
    for (const auto& value : array) {
        const QJsonObject obj = value.toObject();
        LibraryGame game;
        game.id = obj.value(QStringLiteral("id")).toString();
        game.title = obj.value(QStringLiteral("title")).toString();
        game.coverUrl = obj.value(QStringLiteral("coverUrl")).toString();
        game.sourceId = obj.value(QStringLiteral("sourceId")).toString();
        game.sourceName = obj.value(QStringLiteral("sourceName")).toString();
        game.version = obj.value(QStringLiteral("version")).toString();
        game.installPath = obj.value(QStringLiteral("installPath")).toString();
        game.description = obj.value(QStringLiteral("description")).toString();
        game.genres = obj.value(QStringLiteral("genres")).toString();
        game.sizeLabel = obj.value(QStringLiteral("sizeLabel")).toString();
        game.installKind =
            static_cast<InstallKind>(obj.value(QStringLiteral("installKind")).toInt());
        game.hasUpdate = obj.value(QStringLiteral("hasUpdate")).toBool();
        game.autoUpdate = obj.value(QStringLiteral("autoUpdate")).toBool(true);
        game.uploadDate = obj.value(QStringLiteral("uploadDate")).toString();
        game.magnetUri = obj.value(QStringLiteral("magnetUri")).toString();
        game.downloadPath = obj.value(QStringLiteral("downloadPath")).toString();
        game.libraryId = obj.value(QStringLiteral("libraryId")).toString();
        game.lastPlayedAt = obj.value(QStringLiteral("lastPlayedAt")).toString();
        const QString status = obj.value(QStringLiteral("playStatus")).toString();
        if (status == QStringLiteral("backlog") || status == QStringLiteral("playing") || status == QStringLiteral("completed"))
            game.playStatus = status;
        game.playtimeMs = qMax<qint64>(0, obj.value(QStringLiteral("playtimeMs")).toInteger());
        game.lastSessionMs = qMax<qint64>(0, obj.value(QStringLiteral("lastSessionMs")).toInteger());
        const QJsonObject eos = obj.value(QStringLiteral("ucEosConfig")).toObject();
        game.ucEosConfig = normalizeUcEosConfig(ucEosConfigFromMap(eos.toVariantMap()));
        game.ucEosConfig.allowPresence = eos.value(QStringLiteral("allowPresence")).toBool();
        game.ucPhotonConfig = normalizeUcPhotonConfig(
            ucPhotonConfigFromMap(obj.value(QStringLiteral("ucPhotonConfig")).toObject().toVariantMap()));
        if (!game.ucPhotonConfig.mode && ucPhotonPreferenceMode(game.ucPhotonConfig) != UcPhotonMode::Automatic) {
            game.ucPhotonConfig.mode = ucPhotonPreferenceMode(game.ucPhotonConfig);
            migratePhoton = true;
        }
        if (eos.contains(QStringLiteral("clientSecret"))) {
            migrateSecrets = true;
            storeEosSecret(game);
        } else if (eos.value(QStringLiteral("hasClientSecret")).toBool()) {
            const auto version = eos.value(QStringLiteral("secretVersion")).toString();
            m_eosVersions.insert(game.id, version);
            const auto entry = secrets.value(game.id);
            const auto secret = entry.isString() && version.isEmpty()
                ? entry.toString() : entry.toObject().value(version).toString();
            if (secret.isEmpty() && m_secretsReadable)
                emit saveFailed(tr("The saved EOS secret for %1 is missing. Re-enter it in game settings.")
                                    .arg(game.title.isEmpty() ? game.id : game.title));
            if (!secret.isEmpty() || !m_secretsReadable)
                m_eosSecrets.insert(game.id, secret);
        }
        game.launchArgs = obj.value(QStringLiteral("launchArgs")).toString();
        game.executableOverride = obj.value(QStringLiteral("executableOverride")).toString();
        game.protonId = obj.value(QStringLiteral("protonId")).toString();
        const QString artituxMode = obj.value(QStringLiteral("artituxMode")).toString().trimmed().toLower();
        if (artituxMode == QStringLiteral("on") || artituxMode == QStringLiteral("off"))
            game.artituxMode = artituxMode;
        game.forceVrFloor = obj.value(QStringLiteral("forceVrFloor")).toBool();
        game.drmFlagged = obj.value(QStringLiteral("drmFlagged")).toBool(false);
        game.steamAppId = obj.value(QStringLiteral("steamAppId")).toString();
        game.selectedLaunchOptionId = obj.value(QStringLiteral("selectedLaunchOptionId")).toString();
        game.launchOptions = launchOptionsFromJson(obj.value(QStringLiteral("launchOptions")).toArray());
        game.components = componentsFromJson(obj.value(QStringLiteral("components")).toArray());
        games.append(game);
    }
    m_games = std::move(games);
    if (migrateSecrets)
        m_secretsDirty = true;
    if (migrateSecrets || migratePhoton)
        save();
    emit gamesChanged();
}

void LibraryStore::save()
{
    if (m_blocked || m_cleared)
        return;
    m_dirty = true;
    if (!m_saveTimer.isActive())
        m_saveTimer.start(400);
}

UcEosConfig LibraryStore::eosConfig(const LibraryGame& game) const
{
    auto config = game.ucEosConfig;
    if (ucEosDefaultsNoPresence(game.steamAppId) && !config.allowPresence)
        config.noPresence = true;
    if (ucEosDefaultsSteamAccounts(eosAppId(game)) && !config.disableSteamAccounts)
        config.steamAccounts = true;
    config.clientSecret = m_eosSecrets.value(game.id);
    return config;
}

void LibraryStore::setEosConfig(LibraryGame game, const UcEosConfig& config)
{
    if (m_blocked || m_cleared)
        return;
    game.ucEosConfig = normalizeUcEosConfig(config);
    game.ucEosConfig.allowPresence = ucEosDefaultsNoPresence(game.steamAppId) && !config.noPresence;
    game.ucEosConfig.disableSteamAccounts = ucEosDefaultsSteamAccounts(eosAppId(game)) && !config.steamAccounts;
    storeEosSecret(game);
    upsertGame(std::move(game));
}

UcPhotonConfig LibraryStore::photonConfig(const LibraryGame& game) const
{
    return normalizeUcPhotonConfig(game.ucPhotonConfig);
}

void LibraryStore::setPhotonConfig(LibraryGame game, const UcPhotonConfig& config)
{
    if (m_blocked || m_cleared)
        return;
    game.ucPhotonConfig = normalizeUcPhotonConfig(config);
    upsertGame(std::move(game));
}

void LibraryStore::storeEosSecret(LibraryGame& game)
{
    const auto secret = std::exchange(game.ucEosConfig.clientSecret, QString{});
    if (m_eosSecrets.value(game.id) != secret) {
        if (secret.isEmpty())
            m_eosSecrets.remove(game.id);
        else {
            m_eosVersions.insert(game.id, QUuid::createUuid().toString(QUuid::WithoutBraces));
            m_eosSecrets.insert(game.id, secret);
        }
        m_secretsDirty = true;
    }
}

bool LibraryStore::saveEosSecrets(const QJsonObject& secrets, QString& error)
{
    const auto path = m_filePath + QStringLiteral(".eos");
    if (m_secretsReadable) {
        const bool saved = secrets.isEmpty()
            ? (!QFile::exists(path) || QFile::remove(path))
            : writePrivateFile(path, QJsonDocument(secrets).toJson(QJsonDocument::Compact));
        if (saved)
            return true;
    }
    error = tr("Could not save EOS secrets. Check file access and restart Sprout.");
    return false;
}

void LibraryStore::flush()
{
    m_saveTimer.stop();
    if (!m_dirty || m_blocked || m_cleared)
        return;

    QJsonArray array;
    for (const auto& game : m_games) {
        QJsonObject obj;
        obj.insert(QStringLiteral("id"), game.id);
        obj.insert(QStringLiteral("title"), game.title);
        obj.insert(QStringLiteral("coverUrl"), game.coverUrl);
        obj.insert(QStringLiteral("sourceId"), game.sourceId);
        obj.insert(QStringLiteral("sourceName"), game.sourceName);
        obj.insert(QStringLiteral("version"), game.version);
        obj.insert(QStringLiteral("installPath"), game.installPath);
        obj.insert(QStringLiteral("description"), game.description);
        obj.insert(QStringLiteral("genres"), game.genres);
        obj.insert(QStringLiteral("sizeLabel"), game.sizeLabel);
        obj.insert(QStringLiteral("installKind"), static_cast<int>(game.installKind));
        obj.insert(QStringLiteral("hasUpdate"), game.hasUpdate);
        obj.insert(QStringLiteral("autoUpdate"), game.autoUpdate);
        obj.insert(QStringLiteral("uploadDate"), game.uploadDate);
        obj.insert(QStringLiteral("magnetUri"), game.magnetUri);
        obj.insert(QStringLiteral("downloadPath"), game.downloadPath);
        obj.insert(QStringLiteral("libraryId"), game.libraryId);
        obj.insert(QStringLiteral("lastPlayedAt"), game.lastPlayedAt);
        obj.insert(QStringLiteral("playStatus"), game.playStatus);
        obj.insert(QStringLiteral("playtimeMs"), game.playtimeMs);
        obj.insert(QStringLiteral("lastSessionMs"), game.lastSessionMs);
        if (!ucEosConfigEmpty(game.ucEosConfig) || m_eosSecrets.contains(game.id)) {
            auto eos = ucEosConfigMap(game.ucEosConfig);
            eos.insert(QStringLiteral("hasClientSecret"), m_eosSecrets.contains(game.id));
            if (game.ucEosConfig.allowPresence)
                eos.insert(QStringLiteral("allowPresence"), true);
            if (m_eosSecrets.contains(game.id) && !m_eosVersions.value(game.id).isEmpty())
                eos.insert(QStringLiteral("secretVersion"), m_eosVersions.value(game.id));
            obj.insert(QStringLiteral("ucEosConfig"), QJsonObject::fromVariantMap(eos));
        }
        if (!ucPhotonConfigEmpty(game.ucPhotonConfig))
            obj.insert(QStringLiteral("ucPhotonConfig"),
                       QJsonObject::fromVariantMap(ucPhotonConfigMap(game.ucPhotonConfig)));
        obj.insert(QStringLiteral("launchArgs"), game.launchArgs);
        obj.insert(QStringLiteral("executableOverride"), game.executableOverride);
        obj.insert(QStringLiteral("protonId"), game.protonId);
        if (!game.artituxMode.isEmpty())
            obj.insert(QStringLiteral("artituxMode"), game.artituxMode);
        obj.insert(QStringLiteral("forceVrFloor"), game.forceVrFloor);
        obj.insert(QStringLiteral("drmFlagged"), game.drmFlagged);
        obj.insert(QStringLiteral("steamAppId"), game.steamAppId);
        if (!game.selectedLaunchOptionId.isEmpty())
            obj.insert(QStringLiteral("selectedLaunchOptionId"), game.selectedLaunchOptionId);
        if (!game.launchOptions.isEmpty())
            obj.insert(QStringLiteral("launchOptions"), launchOptionsToJson(game.launchOptions));
        obj.insert(QStringLiteral("components"), componentsToJson(game.components));
        array.append(obj);
    }

    QString error;
    if (writeLibrary(array, error)) {
        m_dirty = false;
        m_saveFailed = false;
    } else {
        m_saveTimer.start(5000);
        if (!std::exchange(m_saveFailed, true))
            emit saveFailed(error);
    }
}

} // namespace arachnel::core
