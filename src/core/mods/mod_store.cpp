#include "mod_store.h"

#include "mod_workshop.h"

#include "../install/steam_api_mode.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QUuid>

#include <filesystem>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif
#include <utility>

namespace arachnel::mods {
namespace {

struct File {
    QString digest;
    QString original; // Empty means that the game had no file at this path.
    QString sourceName = {}; // Only used while staging a package update.
};

struct Entry {
    ModInput input;
    bool enabled = true;
    QString generation;
    QMap<QString, File> files; // Relative to the package, without the target.
};

using Ledger = QMap<QString, Entry>;

struct Store {
    QString game, data, ledger, pending;
    QString gameId, appId;
};

QString verifiedPayload(const Store& store, const Entry& entry);

void syncWorkshop(const ModContext&, const Store&, const Ledger&);

[[noreturn]] void fail(const QString& message)
{
    throw ModResult{false, message};
}

void require(bool valid)
{
    if (!valid)
        fail(QCoreApplication::translate("Mods", "Invalid mod data or damaged mod ledger."));
}

[[noreturn]] void unsafe(const QString& path)
{
    fail(QCoreApplication::translate("Mods", "Unsafe or conflicting mod path: %1").arg(path));
}

[[noreturn]] void ioError(const QString& path)
{
    fail(QCoreApplication::translate("Mods", "Could not read or write %1.").arg(path));
}

QString key(const QString& path)
{
    return path.normalized(QString::NormalizationForm_C).toCaseFolded();
}

QString join(const QString& base, const QString& name)
{
    return base.isEmpty() ? name : QDir(base).filePath(name);
}

bool validName(const QString& name)
{
    static const QRegularExpression invalid(R"([<>:"/\\|?*\x00-\x1f]|[ .]\z)");
    static const QRegularExpression device(
        R"(\A(?:con|prn|aux|nul|conin\$|conout\$|(?:com|lpt)[0-9¹²³]) *(?:\.|\z))",
        QRegularExpression::CaseInsensitiveOption);
    return !name.isEmpty() && !invalid.match(name).hasMatch() && !device.match(name).hasMatch();
}

void validateRelative(const QString& path)
{
    for (const auto& part : path.split('/')) {
        if (!validName(part))
            unsafe(path);
    }
}

constexpr auto allEntries = QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot;

void checkNode(const QFileInfo& info, bool directory)
{
    if (info.isSymLink() || info.isJunction() || info.isShortcut())
        unsafe(info.filePath());
    if (!info.exists())
        return;
    if (directory ? !info.isDir() : !info.isFile())
        unsafe(info.filePath());
    if (!directory) {
#ifdef Q_OS_WIN
        const auto path = QDir::toNativeSeparators(info.absoluteFilePath()).toStdWString();
        const auto handle = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
            FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (handle == INVALID_HANDLE_VALUE)
            ioError(info.filePath());
        BY_HANDLE_FILE_INFORMATION details{};
        const bool single = GetFileInformationByHandle(handle, &details)
            && details.nNumberOfLinks == 1 && !(details.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT);
        CloseHandle(handle);
        if (!single)
            unsafe(info.filePath());
#else
        std::error_code error;
        if (std::filesystem::hard_link_count(info.filesystemFilePath(), error) != 1 || error)
            unsafe(info.filePath());
#endif
    }
}

// One snapshot per read-only pass, so checking every sibling doesn't repeatedly
// enumerate the entire directory. A null name marks a case collision.
class DirectoryNames {
public:
    void check(const QString& base, const QString& name, const QFileInfo& info)
    {
        auto it = entries.constFind(base);
        if (it == entries.cend()) {
            const QDir parent(base);
            if (!parent.exists())
                return;
            if (!parent.isReadable())
                ioError(base);
            QHash<QString, QString> names;
            const auto listing = parent.entryList(allEntries, QDir::Unsorted);
            for (const auto& item : listing) {
                const QString folded = key(item);
                names.insert(folded, names.contains(folded) ? QString() : item);
            }
            it = entries.insert(base, names);
        }
        const auto actual = it->constFind(key(name));
        if (actual == it->cend() ? info.exists() : actual.value() != name)
            unsafe(info.filePath()); // Includes Windows short-name aliases.
    }

    void created(const QString& directory)
    {
        const QFileInfo info(directory);
        auto it = entries.find(info.absolutePath());
        if (it != entries.end())
            it->insert(key(info.fileName()), info.fileName());
    }

private:
    QHash<QString, QHash<QString, QString>> entries;
};

// Inspect components before descending, including aliases on case-sensitive disks.
QString checked(QString base, const QString& relative, bool directory = false,
                DirectoryNames* snapshot = nullptr)
{
    validateRelative(relative);
    DirectoryNames local;
    const auto parts = relative.split('/');
    for (qsizetype i = 0; i < parts.size(); ++i) {
        const QString path = join(base, parts[i]);
        const QFileInfo info(path);
        checkNode(info, directory || i + 1 < parts.size());
        (snapshot ? *snapshot : local).check(base, parts[i], info);
        base = path;
    }
    return base;
}

QString rootPath(QString path)
{
    path = QDir::fromNativeSeparators(path);
    if (!QDir::isAbsolutePath(path) || path.startsWith("//") || path.startsWith(':'))
        unsafe(path);
#ifdef Q_OS_WIN
    if (path.mid(1, 2) != ":/")
        unsafe(path);
    const int prefix = 3;
#else
    const int prefix = 1;
#endif
    if (path.endsWith('/'))
        path.chop(1);
    return checked(path.left(prefix), path.mid(prefix), true);
}

bool overlaps(const QString& a, const QString& b)
{
    return (key(a) + '/').startsWith(key(b) + '/') || (key(b) + '/').startsWith(key(a) + '/');
}

Store openStore(const ModContext& context)
{
    const QString game = rootPath(context.gameRoot);
    const QString data = rootPath(context.dataRoot);
    if (overlaps(game, data) || !QDir(game).exists())
        unsafe(game);
    return {game, data, checked(data, "mods.json"), checked(data, "mods.pending"),
            context.gameId, context.appId};
}

QString sha(const QByteArray& bytes)
{
    return QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
}

QString digest(const QString& path)
{
    checkNode(QFileInfo(path), false);
    if (!QFileInfo::exists(path))
        return {};
    QFile source(path);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!source.open(QIODevice::ReadOnly) || !hash.addData(&source) || source.error() != QFile::NoError)
        ioError(path);
    return QString::fromLatin1(hash.result().toHex());
}

void verify(const QString& path, const QString& expected)
{
    if (digest(path) != expected)
        fail(QCoreApplication::translate("Mods", "File changed or missing: %1").arg(path));
}

void mkdirs(const QString& path, QStringList* created = nullptr, DirectoryNames* names = nullptr)
{
    QStringList missing;
    for (QString dir = path; !QDir(dir).exists(); dir = QFileInfo(dir).absolutePath()) {
        if (QFileInfo(dir).absolutePath() == dir)
            ioError(path);
        missing.prepend(dir);
    }
    for (const auto& dir : missing) {
        if (!QDir().mkdir(dir))
            ioError(dir);
        if (created)
            created->prepend(dir);
        if (names)
            names->created(dir);
    }
}

struct Blob {
    QString path, hash;
    bool packageSource = false;
};

void replaceFile(const QString& path, const QString& expected, const Blob& replacement,
                 QStringList* created = nullptr, DirectoryNames* names = nullptr)
{
    verify(path, expected);
    if (expected == replacement.hash)
        return;
    if (replacement.hash.isEmpty()) {
        if (!QFile::remove(path))
            ioError(path);
        return;
    }
    mkdirs(QFileInfo(path).absolutePath(), created, names);
    QFile source(replacement.path);
    QSaveFile output(path);
    if (!source.open(QIODevice::ReadOnly) || !output.open(QIODevice::WriteOnly))
        ioError(path);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    while (!source.atEnd()) {
        const auto chunk = source.read(256 * 1024);
        if (chunk.isEmpty() || output.write(chunk) != chunk.size())
            ioError(path);
        hash.addData(chunk);
    }
    if (source.error() != QFile::NoError || QString::fromLatin1(hash.result().toHex()) != replacement.hash)
        ioError(replacement.path);
#ifndef Q_OS_WIN
    auto permissions = source.permissions();
    if (replacement.packageSource)
        permissions |= QFileDevice::WriteOwner;
    if (!output.setPermissions(permissions))
        ioError(path);
#endif
    verify(path, expected);
    if (!output.commit())
        ioError(path);
}

QVariantMap describe(const Entry& entry)
{
    const auto& m = entry.input;
    QStringList names;
    for (auto it = entry.files.cbegin(); it != entry.files.cend(); ++it)
        names.append(join(m.target, it.key()));
    return {{"id", m.id}, {"name", m.name}, {"version", m.version}, {"source", m.source},
            {"sourceId", m.sourceId}, {"target", m.target}, {"dependencies", m.dependencies},
            {"enabled", entry.enabled}, {"files", names}};
}

QByteArray encode(const Store& store, const Ledger& ledger)
{
    QJsonArray mods;
    for (const auto& entry : ledger) {
        auto object = QJsonObject::fromVariantMap(describe(entry));
        object.insert("generation", entry.generation);
        QJsonObject files;
        for (auto it = entry.files.cbegin(); it != entry.files.cend(); ++it)
            files.insert(it.key(), QJsonArray{it->digest, it->original});
        object.insert("files", files);
        mods.append(object);
    }
    return QJsonDocument(QJsonObject{{"schema", 1}, {"game", store.game}, {"gameId", store.gameId},
                                     {"appId", store.appId}, {"mods", mods}}).toJson(QJsonDocument::Compact);
}

void save(const QString& path, const QByteArray& data, const QString& previous)
{
    const auto bytes = QJsonDocument(QJsonObject{{"data", QString::fromUtf8(data)}, {"hash", sha(data)},
                                                {"previous", previous}}).toJson(QJsonDocument::Compact);
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit())
        ioError(path);
}

void validateId(const QString& id)
{
    static const QRegularExpression valid(R"(\A[A-Za-z0-9_-]{1,96}\z)");
    require(valid.match(id).hasMatch());
}

void validateDependencies(const Ledger& ledger)
{
    QSet<QString> resolved;
    while (resolved.size() < ledger.size()) {
        const auto count = resolved.size();
        for (const auto& entry : ledger) {
            bool ready = true;
            for (const auto& id : entry.input.dependencies) {
                const auto dependency = ledger.constFind(id);
                if (dependency == ledger.cend() || (entry.enabled && !dependency->enabled))
                    fail(QCoreApplication::translate("Mods", "%1 requires %2.").arg(entry.input.id, id));
                ready &= resolved.contains(id);
            }
            if (ready)
                resolved.insert(entry.input.id);
        }
        if (resolved.size() == count)
            fail(QCoreApplication::translate("Mods", "Circular mod dependency."));
    }
}

Entry decodeEntry(const QJsonObject& object)
{
    static const QRegularExpression generation(R"(\A[0-9a-f]{32}\z)");
    static const QRegularExpression hash(R"(\A[0-9a-f]{64}\z)");
    Entry entry;
    auto& m = entry.input;
    m.id = object["id"].toString();
    validateId(m.id);
    m.name = object["name"].toString();
    m.version = object["version"].toString();
    m.source = object["source"].toString();
    m.sourceId = object["sourceId"].toString();
    m.target = object["target"].toString();
    if (!m.target.isEmpty())
        validateRelative(m.target);
    for (const auto& id : object["dependencies"].toArray())
        m.dependencies.append(id.toString());
    entry.enabled = object["enabled"].toBool();
    entry.generation = object["generation"].toString();
    require(generation.match(entry.generation).hasMatch());
    const auto files = object["files"].toObject();
    require(!files.isEmpty());
    for (auto it = files.begin(); it != files.end(); ++it) {
        validateRelative(it.key());
        const auto hashes = it.value().toArray();
        File file{hashes.at(0).toString(), hashes.at(1).toString()};
        require(hash.match(file.digest).hasMatch()
                && (file.original.isEmpty() || hash.match(file.original).hasMatch()));
        entry.files.insert(it.key(), file);
    }
    return entry;
}

Ledger load(const Store& store, const QString& path, QString* previous = nullptr)
{
    if (!QFileInfo::exists(path))
        return {};
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        ioError(path);
    const auto envelope = QJsonDocument::fromJson(file.readAll()).object();
    const auto data = envelope["data"].toString().toUtf8();
    require(file.error() == QFile::NoError && envelope["hash"].toString() == sha(data));
    if (previous)
        *previous = envelope["previous"].toString();
    Ledger ledger;
    QSet<QString> generations;
    const auto mods = QJsonDocument::fromJson(data).object()["mods"].toArray();
    for (const auto& value : mods) {
        const auto entry = decodeEntry(value.toObject());
        require(!generations.contains(entry.generation));
        generations.insert(entry.generation);
        ledger.insert(entry.input.id, entry);
    }
    require(encode(store, ledger) == data);
    validateDependencies(ledger);
    return ledger;
}

QMap<QString, File> scan(const QString& root)
{
    QMap<QString, File> files;
    QStringList directories{QString()};
    QSet<QString> seen;
    while (!directories.isEmpty()) {
        const QString relative = directories.takeLast();
        const QDir dir(join(root, relative));
        if (!dir.exists() || !dir.isReadable())
            ioError(dir.path());
        const auto items = dir.entryInfoList(allEntries, QDir::Unsorted);
        for (const auto& info : items) {
            const QString name = join(relative, info.fileName());
            if (!validName(info.fileName()) || seen.contains(key(name)))
                unsafe(info.filePath());
            seen.insert(key(name));
            checkNode(info, info.isDir());
            if (info.isDir()) {
                directories.append(name);
            } else {
                const auto hash = digest(info.filePath());
                if (hash.isEmpty())
                    ioError(info.filePath());
                files.insert(name, File{hash, {}});
            }
        }
    }
    if (files.isEmpty())
        fail(QCoreApplication::translate("Mods", "Mod package contains no files."));
    return files;
}

QString cache(const Entry& entry, bool original = false)
{
    return "mods/" + entry.generation + (original ? "/original" : "/payload");
}

QString verifiedPayload(const Store& store, const Entry& entry)
{
    const auto path = checked(store.data, cache(entry), true);
    const auto files = scan(path);
    require(files.keys() == entry.files.keys());
    for (auto it = files.begin(); it != files.end(); ++it)
        require(it->digest == entry.files.value(it.key()).digest);
    return path;
}

void syncWorkshop(const ModContext& context, const Store& store, const Ledger& mods)
{
    if (core::installedSteamApiMode(context.gameRoot) != core::SteamApiMode::UcOnline2)
        return;
    QList<core::UcWorkshopItem> items;
    for (auto it = mods.cbegin(); it != mods.cend(); ++it) {
        const auto& entry = *it;
        if (!entry.enabled || !entry.input.id.startsWith("workshop-"))
            continue;
        const auto id = entry.input.id.mid(9);
        require(entry.input.source == "workshop" && entry.input.sourceId == id);
        require(QRegularExpression("^100[1-5]$").match(entry.generation).hasMatch());
        items.append({id, entry.input.name, entry.input.version, verifiedPayload(store, entry),
                      cachedWorkshopPreview(context, id)});
    }
    if (!core::synchronizeUcWorkshop(context.gameRoot, items))
        fail(QCoreApplication::translate("Mods", "Could not update UC-ONLINE2 Workshop."));
}

struct Owner {
    QString id, relative;
    Blob payload, original;
    bool enabled;
    Blob active() const { return enabled ? payload : original; }
};

using Index = QMap<QString, Owner>;

Index indexFiles(const Store& store, const Ledger& ledger)
{
    Index index;
    DirectoryNames names;
    QSet<QString> ids, files;
    QMap<QString, QString> directories;
    for (const auto& entry : ledger) {
        const auto& m = entry.input;
        require(!ids.contains(key(m.id)));
        ids.insert(key(m.id));
        for (auto it = entry.files.cbegin(); it != entry.files.cend(); ++it) {
            const QString path = join(m.target, it.key());
            const QString folded = key(path);
            if (files.contains(folded) || directories.contains(folded))
                unsafe(path);
            files.insert(folded);
            for (auto pos = path.indexOf('/'); pos >= 0; pos = path.indexOf('/', pos + 1)) {
                const auto dir = path.left(pos);
                if (files.contains(key(dir)) || directories.value(key(dir), dir) != dir)
                    unsafe(path);
                directories.insert(key(dir), dir);
            }
            const auto payload = checked(store.data, join(cache(entry), it.key()), false, &names);
            const auto original = checked(store.data, join(cache(entry, true), it.key()), false, &names);
            index.insert(path, {m.id, it.key(), {payload, it->digest}, {original, it->original}, entry.enabled});
        }
    }
    return index;
}

void verifyInstalled(const Store& store, const Index& files, const Ledger& state, const Ledger& other)
{
    DirectoryNames names;
    for (auto it = files.begin(); it != files.end(); ++it) {
        const auto prior = other.constFind(it->id);
        if (prior != other.cend() && prior->generation == state.constFind(it->id)->generation
            && prior->enabled == it->enabled)
            continue;
        verify(it->payload.path, it->payload.hash);
        verify(it->original.path, it->original.hash);
        verify(checked(store.game, it.key(), false, &names), it->active().hash);
    }
}

void stage(const Store& store, const Index& old, Ledger& next)
{
    const auto files = indexFiles(store, next);
    DirectoryNames names;
    QMap<QString, QString> reserved;
    for (auto it = old.begin(); it != old.end(); ++it)
        reserved.insert(key(it.key()), it.key());

    for (auto it = files.begin(); it != files.end(); ++it) {
        auto& entry = next[it->id];
        if (entry.input.folder.isEmpty())
            continue;
        const QString game = checked(store.game, it.key(), false, &names);
        const auto prior = old.constFind(it.key());
        if (reserved.value(key(it.key()), it.key()) != it.key()
            || (prior != old.cend() && prior->id != it->id))
            unsafe(game);
        const auto& file = entry.files[it->relative];
        const auto source = checked(entry.input.folder, file.sourceName.isEmpty() ? it->relative : file.sourceName,
                                    false, &names);
        replaceFile(it->payload.path, {}, {source, it->payload.hash, true});
        const Blob original = prior == old.cend() ? Blob{game, digest(game)} : prior->original;
        entry.files[it->relative].original = original.hash;
        if (!original.hash.isEmpty())
            replaceFile(it->original.path, {}, original);
    }
}

// Only collect known files from retired generations. Never recursively delete a
// cache tree: an unexpected file or changed backup belongs to the user.
void discardFile(const Store& store, const QString& relative, const QString& hash, DirectoryNames& names)
{
    if (hash.isEmpty())
        return;
    try {
        const auto path = checked(store.data, relative, false, &names);
        if (digest(path) != hash || !QFile::remove(path))
            return;
        auto dir = QFileInfo(path).absolutePath();
        while (dir.startsWith(join(store.data, "mods/")) && QDir().rmdir(dir))
            dir = QFileInfo(dir).absolutePath();
    } catch (const ModResult&) {
        // Cleanup is best effort, after the transaction decision.
    }
}

void discard(const Store& store, const Ledger& retired, const Ledger& keep)
{
    DirectoryNames names;
    QSet<QString> live;
    for (const auto& entry : keep)
        live.insert(entry.generation);
    for (const auto& entry : retired) {
        if (live.contains(entry.generation))
            continue;
        for (auto it = entry.files.cbegin(); it != entry.files.cend(); ++it) {
            discardFile(store, join(cache(entry), it.key()), it->digest, names);
            discardFile(store, join(cache(entry, true), it.key()), it->original, names);
        }
    }
}

struct Change {
    QString name;
    Blob before, after;
};

QList<Change> changes(const Index& old, const Index& next)
{
    QList<Change> result;
    for (auto it = old.begin(); it != old.end(); ++it) {
        const auto replacement = next.constFind(it.key());
        const auto after = replacement == next.cend() ? it->original : replacement->active();
        if (it->active().hash != after.hash)
            result.append({it.key(), it->active(), after});
    }
    for (auto it = next.begin(); it != next.end(); ++it) {
        if (!old.contains(it.key()) && it->original.hash != it->active().hash)
            result.append({it.key(), it->original, it->active()});
    }
    return result;
}

void rollback(const Store& store, const QList<Change>& plan, qsizetype count)
{
    bool failed = false;
    while (count > 0) {
        const auto& change = plan.at(--count);
        try {
            const auto path = checked(store.game, change.name);
            if (digest(path) != change.before.hash)
                replaceFile(path, change.after.hash, change.before);
        } catch (const ModResult&) {
            failed = true;
        }
    }
    if (failed || !QFile::remove(store.pending))
        fail(QCoreApplication::translate("Mods", "Mod rollback is incomplete. Backups have been retained."));
}

// The atomic ledger replacement is the commit point. Both sets of immutable
// generations remain available until a pending transaction has been resolved.
void recover(const Store& store, const Ledger& current)
{
    if (!QFileInfo::exists(store.pending))
        return;
    QString previous;
    const auto pending = load(store, store.pending, &previous);
    const auto data = encode(store, current);
    if (data == encode(store, pending)) {
        if (!QFile::remove(store.pending))
            ioError(store.pending);
        return;
    }
    require(sha(data) == previous);
    const auto plan = changes(indexFiles(store, current), indexFiles(store, pending));
    rollback(store, plan, plan.size());
    discard(store, pending, current);
}

Ledger readCurrent(const Store& store)
{
    const auto ledger = load(store, store.ledger);
    recover(store, ledger);
    if (!QFileInfo::exists(store.ledger)) {
        const QDir cacheRoot(checked(store.data, "mods", true));
        if (cacheRoot.exists() && (!cacheRoot.isReadable() || !cacheRoot.isEmpty(allEntries)))
            fail(QCoreApplication::translate("Mods", "The mod ledger is missing. Cached files have been retained."));
    }
    return ledger;
}

template<typename Edit>
ModResult transact(const ModContext& context, Edit edit)
{
    try {
        const Store store = openStore(context);
        const Ledger current = readCurrent(store);
        const auto old = indexFiles(store, current);
        Ledger next = current;
        edit(store, next);
        validateDependencies(next);
        verifyInstalled(store, old, current, next);
        mkdirs(store.data);
        // Establish a baseline before creating the first cache generation.
        if (!QFileInfo::exists(store.ledger))
            save(store.ledger, encode(store, current), {});
        QList<Change> plan;
        QStringList created;
        qsizetype applied = 0;
        bool journaled = false;
        try {
            stage(store, old, next);
            const auto files = indexFiles(store, next);
            plan = changes(old, files);
            const auto previous = sha(encode(store, current));
            const auto data = encode(store, next);
            save(store.pending, data, previous);
            journaled = true;
            DirectoryNames names;
            for (const auto& change : std::as_const(plan)) {
                const auto path = checked(store.game, change.name, false, &names);
                replaceFile(path, change.before.hash, change.after, &created, &names);
                ++applied;
            }
            verifyInstalled(store, files, next, current);
            syncWorkshop(context, store, next);
            save(store.ledger, data, previous);
        } catch (const ModResult&) {
            if (journaled)
                rollback(store, plan, applied);
            syncWorkshop(context, store, current);
            for (const auto& dir : std::as_const(created))
                QDir().rmdir(dir);
            discard(store, next, current);
            throw;
        }
        QFile::remove(store.pending);
        discard(store, current, next);
        return {true, {}};
    } catch (const ModResult& result) {
        return result;
    }
}

} // namespace

QVariantList installedMods(const ModContext& context, QString* error)
{
    if (error)
        error->clear();
    try {
        const auto store = openStore(context);
        const auto ledger = readCurrent(store);
        indexFiles(store, ledger);
        syncWorkshop(context, store, ledger);
        QVariantList result;
        for (const auto& entry : ledger)
            result.append(describe(entry));
        return result;
    } catch (const ModResult& result) {
        if (error)
            *error = result.error;
        return {};
    }
}

ModResult previewInstall(const ModContext& context, const QList<ModInput>& packages, bool enableAll,
                         QVariantList& preview)
{
    try {
        auto next = readCurrent(openStore(context));
        QSet<QString> seen;
        require(preview.size() == packages.size());
        for (qsizetype i = 0; i < packages.size(); ++i) {
            const auto& input = packages[i];
            validateId(input.id);
            require(!seen.contains(key(input.id)));
            seen.insert(key(input.id));
            auto& entry = next[input.id];
            entry.input = input;
            entry.enabled |= enableAll;
            auto row = preview[i].toMap();
            row.insert("enabled", entry.enabled);
            if (!entry.enabled)
                row.insert("replacements", 0);
            preview[i] = row;
        }
        validateDependencies(next);
        return {true, {}};
    } catch (const ModResult& result) {
        return result;
    }
}

// On Windows preserve the spelling of a managed destination across case-only
// updates. The input still has to pass the exact source path checks.
static QMap<QString, File> updateFiles(const ModInput& input, const Entry& prior)
{
    const auto files = scan(input.folder);
#ifdef Q_OS_WIN
    if (prior.input.target == input.target && !prior.files.isEmpty()) {
        QMap<QString, QString> names;
        for (auto it = prior.files.cbegin(); it != prior.files.cend(); ++it)
            names.insert(it.key().toCaseFolded(), it.key());
        QMap<QString, File> updated;
        for (auto it = files.cbegin(); it != files.cend(); ++it) {
            const auto path = names.value(it.key().toCaseFolded(), it.key());
            updated.insert(path, File{it->digest, {}, it.key()});
        }
        return updated;
    }
#else
    Q_UNUSED(prior)
#endif
    return files;
}

ModResult installMods(const ModContext& context, const QList<ModInput>& packages, bool enableAll)
{
    return transact(context, [&](const Store& store, Ledger& ledger) {
        require(!packages.isEmpty());
        QSet<QString> ids;
        for (auto input : packages) {
            validateId(input.id);
            require(!ids.contains(key(input.id)));
            ids.insert(key(input.id));
            if (!input.target.isEmpty())
                validateRelative(input.target);
            input.folder = rootPath(input.folder);
            if (overlaps(input.folder, store.game) || overlaps(input.folder, join(store.data, "mods")))
                unsafe(input.folder);
            const auto generation = QUuid::createUuid().toString(QUuid::Id128);
            require(!QFileInfo::exists(checked(store.data, "mods/" + generation, true)));
            ledger.insert(input.id, {input, enableAll || ledger.value(input.id).enabled, generation, updateFiles(input, ledger.value(input.id))});
        }
    });
}

ModResult setModEnabled(const ModContext& context, const QString& id, bool enabled)
{
    return transact(context, [&](const Store&, Ledger& ledger) {
        require(ledger.contains(id));
        ledger[id].enabled = enabled;
    });
}

ModResult removeMod(const ModContext& context, const QString& id)
{
    return transact(context, [&](const Store&, Ledger& ledger) {
        require(ledger.remove(id) == 1);
    });
}

ModResult applyProfile(const ModContext& context, const QStringList& enabledIds)
{
    return transact(context, [&](const Store&, Ledger& ledger) {
        const QSet<QString> ids(enabledIds.cbegin(), enabledIds.cend());
        for (const auto& id : ids)
            require(ledger.contains(id));
        for (auto& entry : ledger)
            entry.enabled = ids.contains(entry.input.id);
    });
}

QString modPayload(const ModContext& context, const QString& id)
{
    try {
        const auto store = openStore(context);
        const auto ledger = readCurrent(store);
        const auto entry = ledger.constFind(id);
        if (entry == ledger.cend())
            return {};
        return verifiedPayload(store, *entry);
    } catch (const ModResult&) {
        return {};
    }
}

} // namespace arachnel::mods
