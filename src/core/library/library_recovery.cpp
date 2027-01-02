#include "library_recovery.h"

#include "library_store.h"
#include "private_file.h"
#include "../util/atomic_json.h"

#include <QCryptographicHash>
#include <QFileInfo>
#include <QJsonObject>
#include <QSet>

#include <algorithm>
#include <initializer_list>

namespace arachnel::core {
namespace {

bool fieldsMatch(const QJsonObject& object, QJsonValue::Type type,
                 std::initializer_list<const char*> keys)
{
    for (const char* key : keys) {
        const auto value = object.value(QLatin1StringView(key));
        if (!value.isUndefined() && value.type() != type)
            return false;
    }
    return true;
}

bool validChildren(const QJsonValue& children, bool components)
{
    if (children.isUndefined())
        return true;
    if (!children.isArray())
        return false;
    const auto array = children.toArray();
    for (const auto& child : array) {
        if (!child.isObject())
            return false;
        const auto object = child.toObject();
        if (components) {
            if (!fieldsMatch(object, QJsonValue::String, {"id", "title", "uploadDate"})
                || !fieldsMatch(object, QJsonValue::Bool, {"installed", "enabled"}))
                return false;
            continue;
        }
        if (!fieldsMatch(object, QJsonValue::String,
                         {"id", "title", "executable", "workingDirectory", "type"})
            || !fieldsMatch(object, QJsonValue::Bool, {"isDefault"})
            || !fieldsMatch(object, QJsonValue::Array, {"arguments"}))
            return false;
        const auto args = object.value(QStringLiteral("arguments")).toArray();
        if (!std::all_of(args.begin(), args.end(), [](const QJsonValue& arg) {
                return arg.isString();
            }))
            return false;
    }
    return true;
}

bool validGame(const QJsonObject& game)
{
    // Older records omit optional fields. Reject type errors instead of silently
    // converting them to defaults on the next write.
    if (!fieldsMatch(game, QJsonValue::String,
                     {"title", "coverUrl", "sourceId", "sourceName", "version", "installPath",
                      "description", "genres", "sizeLabel", "uploadDate", "magnetUri",
                      "downloadPath", "libraryId", "lastPlayedAt", "playStatus", "launchArgs",
                      "executableOverride", "protonId", "artituxMode", "steamAppId",
                      "selectedLaunchOptionId"})
        || !fieldsMatch(game, QJsonValue::Bool, {"hasUpdate", "autoUpdate", "drmFlagged", "forceVrFloor"}))
        return false;
    for (const char* key : {"playtimeMs", "lastSessionMs"}) {
        const auto value = game.value(QLatin1StringView(key));
        if (!value.isUndefined() && value.toInteger(-1) < 0)
            return false;
    }
    const auto kind = game.value(QStringLiteral("installKind"));
    if (!kind.isUndefined()
        && (kind.toInt(-1) < 0 || kind.toInt() > static_cast<int>(InstallKind::FixDownload)))
        return false;
    const auto eos = game.value(QStringLiteral("ucEosConfig"));
    if (!eos.isUndefined()) {
        if (!eos.isObject())
            return false;
        const auto config = eos.toObject();
        if (!fieldsMatch(config, QJsonValue::String,
                         {"productId", "sandboxId", "deploymentId", "clientId", "clientSecret",
                          "displayName", "secretVersion"})
            || !fieldsMatch(config, QJsonValue::Bool, {"keepGameApp", "noPresence", "allowPresence", "verboseLog", "hasClientSecret",
                                                            "useCustomApp", "disableSteamAccounts", "anonAuth", "steamAccounts"}))
            return false;
    }
    const auto photon = game.value(QStringLiteral("ucPhotonConfig"));
    if (!photon.isUndefined()) {
        if (!photon.isObject())
            return false;
        const auto config = photon.toObject();
        if (!fieldsMatch(config, QJsonValue::String,
                         {"realtimeAppId", "voiceAppId", "fusionAppId", "nickname"})
            || !fieldsMatch(config, QJsonValue::Bool, {"keepGameApp", "verboseLog"}))
            return false;
    }
    return validChildren(game.value(QStringLiteral("components")), true)
        && validChildren(game.value(QStringLiteral("launchOptions")), false);
}

bool validLibrary(const QJsonArray& games)
{
    QSet<QString> ids;
    for (const auto& value : games) {
        const auto game = value.toObject();
        const auto id = game.value(QStringLiteral("id")).toString();
        if (id.trimmed().isEmpty() || ids.contains(id) || !validGame(game))
            return false;
        ids.insert(id);
    }
    return true;
}

enum class State { Missing, Unreadable, Invalid, Valid };

struct Snapshot {
    State state = State::Unreadable;
    QByteArray bytes;
    QJsonArray games;
    QDateTime date;
};

Snapshot inspect(const QString& path)
{
    Snapshot result;
    const QFileInfo info(path);
    if (info.isSymLink())
        return result;
    if (!info.exists()) {
        result.state = State::Missing;
        return result;
    }
    QFile file(path);
    if (!info.isFile() || !file.open(QIODevice::ReadOnly))
        return result;
    result.bytes = file.readAll();
    if (file.error() != QFileDevice::NoError || result.bytes.size() != file.size())
        return result;
    result.date = file.fileTime(QFileDevice::FileModificationTime);
    const auto doc = QJsonDocument::fromJson(result.bytes);
    result.games = doc.array();
    result.state = doc.isArray() && validLibrary(result.games) ? State::Valid : State::Invalid;
    return result;
}

QByteArray digest(const QByteArray& bytes)
{
    return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
}

bool writeBytes(const QString& path, const QByteArray& bytes, QString& error)
{
    if (QFileInfo(path).isSymLink()) {
        error = LibraryRecovery::tr("Cannot replace a linked library file: %1").arg(path);
        return false;
    }
    QSaveFile file(path);
    if (file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit())
        return true;
    error = QStringLiteral("%1: %2").arg(path, file.errorString());
    return false;
}

bool preserve(const QString& path, const QByteArray& bytes, QString& error)
{
    // Repeated starts with the same damage should not create unlimited copies.
    const auto archive = path + QStringLiteral(".corrupt-")
        + QString::fromLatin1(digest(bytes).toHex());
    if (!QFileInfo::exists(archive))
        return writeBytes(archive, bytes, error);
    QFile existing(archive);
    if (!QFileInfo(archive).isSymLink() && QFileInfo(archive).isFile()
        && existing.open(QIODevice::ReadOnly) && existing.readAll() == bytes
        && existing.error() == QFileDevice::NoError)
        return true;
    error = LibraryRecovery::tr("Could not verify the preserved library file: %1").arg(archive);
    return false;
}

// Old sidecars stored a single value per game. The empty version denotes
// that legacy value until its last library reference rotates out.
QJsonObject versions(const QJsonValue& entry)
{
    if (entry.isString())
        return QJsonObject{{QString(), entry}};
    return entry.toObject();
}

// Keep the last committed versions available until both library files are safe.
QJsonObject stageSecrets(QJsonObject staged, const QJsonObject& retained)
{
    for (auto it = retained.constBegin(); it != retained.constEnd(); ++it) {
        auto values = versions(staged.value(it.key()));
        const auto keep = it.value().toObject();
        for (auto v = keep.constBegin(); v != keep.constEnd(); ++v)
            values.insert(v.key(), v.value());
        staged.insert(it.key(), values);
    }
    return staged;
}

QByteArray sanitizedBackup(const QJsonArray& games, const QByteArray& original,
                           const QSet<QString>& cleared, QJsonObject& retained,
                           const QJsonObject& disk)
{
    QJsonArray sanitized = games;
    bool changed = false;
    for (qsizetype i = 0; i < games.size(); ++i) {
        auto game = games.at(i).toObject();
        const auto id = game.value(QStringLiteral("id")).toString();
        auto eos = game.value(QStringLiteral("ucEosConfig")).toObject();
        const auto inlineSecret = eos.take(QStringLiteral("clientSecret"));
        if (inlineSecret.isUndefined() && !eos.value(QStringLiteral("hasClientSecret")).toBool())
            continue;
        const auto version = eos.value(QStringLiteral("secretVersion")).toString();
        const auto secret = inlineSecret.isUndefined()
            ? versions(disk.value(id)).value(version).toString() : inlineSecret.toString();
        if (cleared.contains(id)) {
            eos.remove(QStringLiteral("secretVersion"));
            eos.insert(QStringLiteral("hasClientSecret"), false);
        } else {
            if (!secret.isEmpty()) {
                auto values = retained.value(id).toObject();
                values.insert(version, secret);
                retained.insert(id, values);
            }
            if (inlineSecret.isUndefined())
                continue;
            eos.insert(QStringLiteral("hasClientSecret"), !secret.isEmpty());
        }
        game.insert(QStringLiteral("ucEosConfig"), eos);
        sanitized.replace(i, game);
        changed = true;
    }
    return changed ? QJsonDocument(sanitized).toJson() : original;
}

QString backupPath(const QString& primary)
{
    return primary + QStringLiteral(".bak");
}

} // namespace

void LibraryStore::load()
{
    if (m_cleared)
        return;
    const auto primary = inspect(m_filePath);
    if (primary.state == State::Valid) {
        const bool recovering = m_blocked;
        applyLibrary(primary.games);
        if (recovering) {
            auto& recovery = LibraryRecovery::instance();
            recovery.reset();
            emit recovery.recovered();
        }
        return;
    }
    if (primary.state == State::Missing && !m_blocked) {
        const QFileInfo backup(backupPath(m_filePath));
        if (!backup.exists() && !backup.isSymLink())
            return; // First run: no previous generation and saving is allowed.
    }

    m_saveTimer.stop();
    m_blocked = true;
    QString error;
    if (primary.state == State::Invalid)
        preserve(m_filePath, primary.bytes, error);
    else if (primary.state == State::Unreadable)
        error = LibraryRecovery::tr("Cannot read %1. Check file access and retry.").arg(m_filePath);
    LibraryRecovery::instance().offer(this, error);
}

bool LibraryStore::writeLibrary(const QJsonArray& array, QString& error)
{
    if (!validLibrary(array)) {
        error = LibraryRecovery::tr("The updated library contains invalid game records.");
        return false;
    }
    // Re-read immediately before rotation, including when a caller saved without load().
    const auto previous = inspect(m_filePath);
    if (previous.state == State::Invalid || previous.state == State::Unreadable) {
        error = LibraryRecovery::tr("Cannot safely replace %1. Check the file or restart Sprout.")
                    .arg(m_filePath);
        return false;
    }
    const bool rotate = previous.state == State::Valid && previous.games != array;
    if (!rotate && previous.state == State::Valid && !m_secretsDirty)
        return true;

    // Publish new credentials without discarding either committed generation.
    // A failed backup or primary write leaves every old reference resolvable.
    const auto path = m_filePath + QStringLiteral(".eos");
    QJsonObject disk;
    if (QFile::exists(path)) {
        const auto doc = QJsonDocument::fromJson(readPrivateFile(path));
        if (!doc.isObject())
            m_secretsReadable = false;
        disk = doc.object();
    }
    if (!m_secretsReadable && m_secretsDirty) {
        error = tr("Could not read saved EOS secrets. Check file access and restart Sprout.");
        return false;
    }
    QJsonObject retained;
    QSet<QString> cleared;
    for (const auto& game : m_games) {
        if (!m_eosSecrets.contains(game.id)) {
            // Explicit removal takes precedence over restoring an old secret.
            cleared.insert(game.id);
            continue;
        }
        const auto version = m_eosVersions.value(game.id);
        const auto secret = m_eosSecrets.value(game.id);
        retained.insert(game.id, QJsonObject{{version, secret}});
    }
    const auto backup = rotate ? previous : inspect(backupPath(m_filePath));
    const auto bytes = sanitizedBackup(backup.games, backup.bytes, cleared, retained, disk);
    const auto staged = stageSecrets(disk, retained);
    if (m_secretsReadable && staged != disk && !saveEosSecrets(staged, error))
        return false;
    if (rotate && !writeBytes(backupPath(m_filePath), bytes, error))
        return false;
    if (!saveJsonAtomically(m_filePath, QJsonDocument(array), &error))
        return false;
    if (m_secretsReadable && retained != staged && !saveEosSecrets(retained, error)) {
        m_secretsDirty = true;
        return false;
    }
    m_secretsDirty = false;
    return true;
}

void LibraryStore::stopForDataClear()
{
    m_cleared = true;
    m_saveTimer.stop();
    m_dirty = false;
    if (m_blocked && LibraryRecovery::instance().m_store == this)
        LibraryRecovery::instance().reset();
}

LibraryRecovery& LibraryRecovery::instance()
{
    static LibraryRecovery recovery;
    return recovery;
}

bool LibraryRecovery::pending() const
{
    return !m_store.isNull();
}

void LibraryRecovery::offer(LibraryStore* store, const QString& error)
{
    disconnect(m_destroyed);
    m_store = store;
    m_destroyed = connect(store, &QObject::destroyed, this, &LibraryRecovery::reset);
    const auto backup = inspect(backupPath(store->m_filePath));
    const bool valid = backup.state == State::Valid;
    m_backupCount = valid ? static_cast<int>(backup.games.size()) : -1;
    m_backupDate = valid ? backup.date : QDateTime();
    m_backupHash = valid ? digest(backup.bytes) : QByteArray();
    m_error = error;
    emit changed();
}

void LibraryRecovery::reset()
{
    disconnect(m_destroyed);
    m_store.clear();
    m_backupCount = -1;
    m_backupDate = {};
    m_backupHash.clear();
    m_error.clear();
    emit changed();
}

void LibraryRecovery::fail(const QString& error)
{
    m_error = error;
    emit changed();
}

void LibraryRecovery::retry()
{
    if (m_store)
        m_store->load();
}

void LibraryRecovery::restore()
{
    resolve(true);
}

void LibraryRecovery::startEmpty()
{
    resolve(false);
}

void LibraryRecovery::resolve(bool useBackup)
{
    if (!m_store || (useBackup && m_backupCount < 0))
        return;
    const auto path = m_store->m_filePath;
    const auto primary = inspect(path);
    if (primary.state == State::Valid || primary.state == State::Unreadable) {
        fail(tr("The library changed or is inaccessible. Retry before continuing."));
        return;
    }
    QString error;
    if (primary.state == State::Invalid && !preserve(path, primary.bytes, error)) {
        fail(error);
        return;
    }
    QJsonArray games;
    QByteArray bytes("[]\n");
    if (useBackup) {
        const auto backup = inspect(backupPath(path));
        if (backup.state != State::Valid || digest(backup.bytes) != m_backupHash) {
            offer(m_store, tr("The backup changed. Review the new details before restoring."));
            return;
        }
        games = backup.games;
        bytes = backup.bytes;
    }
    if (!writeBytes(path, bytes, error)) {
        fail(error);
        return;
    }
    m_store->applyLibrary(games);
    reset();
    emit recovered();
}

} // namespace arachnel::core
