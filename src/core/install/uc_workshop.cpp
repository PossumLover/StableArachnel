#include "uc_workshop.h"

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QScopeGuard>
#include <QSet>
#include <QTemporaryDir>

#include <algorithm>
#include <optional>

namespace arachnel::core {
namespace {

constexpr auto entries = QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot;
constexpr qint64 maxPayload = 1024LL * 1024 * 1024;
constexpr qint64 maxFile = 512LL * 1024 * 1024;
constexpr qint64 maxSidecar = 16 * 1024 * 1024;
constexpr qint64 maxState = 128 * 1024;

bool plain(const QFileInfo& file)
{
    return !file.isSymLink() && !file.isJunction() && !file.isShortcut();
}

bool validId(const QString& id)
{
    const auto number = id.toULongLong();
    return number && QString::number(number) == id;
}

bool validTitle(QString& title)
{
    title = title.trimmed();
    for (auto& ch : title)
        if (ch.unicode() < 0x20 || ch.unicode() == 0x7f)
            ch = ' ';
    return title.toUtf8().size() <= 4096;
}

bool safeRelative(const QString& path)
{
    return !path.isEmpty() && path != "." && path != ".." && !path.startsWith("../")
        && !QDir::isAbsolutePath(path) && !path.contains('\\') && !path.contains(QChar::Null)
        && !path.contains(QChar(':'));
}

QByteArray fileHash(const QString& path)
{
    QFile file(path);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    return file.open(QIODevice::ReadOnly) && hash.addData(&file)
        ? hash.result().toHex() : QByteArray();
}

bool writeBytes(const QString& path, const QByteArray& bytes)
{
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
}

struct Tree {
    QString digest;
    qint64 size = 0;
};

std::optional<Tree> tree(const QString& path)
{
    const QFileInfo info(path);
    if (path.isEmpty() || !info.isAbsolute() || !plain(info) || !info.isDir())
        return std::nullopt;
    const QDir root(info.canonicalFilePath());
    if (root.path().isEmpty())
        return std::nullopt;
    QStringList names;
    qint64 size = 0;
    QDirIterator it(root.path(), entries, QDirIterator::Subdirectories);
    QList<QPair<QString, QString>> files;
    while (it.hasNext()) {
        it.next();
        const auto entry = it.fileInfo();
        const auto relative = root.relativeFilePath(entry.absoluteFilePath());
        if (!plain(entry) || !safeRelative(relative) || QFileInfo(relative).fileName().endsWith(' ')
            || QFileInfo(relative).fileName().endsWith('.'))
            return std::nullopt;
        if (entry.isDir()) {
            names << 'D' + relative;
        } else {
            if (!entry.isFile() || entry.size() <= 0 || entry.size() > maxFile || files.size() >= 50000)
                return std::nullopt;
            const auto hash = fileHash(entry.absoluteFilePath());
            if (hash.isEmpty() || size > maxPayload - entry.size() || entry.size() != QFileInfo(entry).size())
                return std::nullopt;
            files << qMakePair(relative, QString::fromLatin1(hash));
            size += entry.size();
        }
    }
    std::sort(names.begin(), names.end());
    std::sort(files.begin(), files.end());
    QCryptographicHash hash(QCryptographicHash::Sha256);
    for (const auto& name : names)
        hash.addData(name.toUtf8() + '\0');
    for (const auto& file : files)
        hash.addData(file.first.toUtf8() + '\0' + file.second.toUtf8() + '\0');
    return Tree{QString::fromLatin1(hash.result().toHex()), size};
}

bool copyTree(const QDir& source, const QString& target)
{
    const auto expected = tree(source.path());
    if (!expected)
        return false;
    if (!QDir().mkpath(target))
        return false;
    QDirIterator it(source.path(), entries, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        const auto info = it.fileInfo();
        if (!plain(info))
            return false;
        const auto dest = QDir(target).filePath(source.relativeFilePath(info.absoluteFilePath()));
        if (info.isDir() && !QDir().mkpath(dest))
            return false;
        if (info.isFile() && !QFile::copy(info.absoluteFilePath(), dest))
            return false;
    }
    const auto copied = tree(target);
    return copied && copied->digest == expected->digest;
}

struct ItemLine {
    QString key;
    QString text;
};

QByteArray workshopDigest(QByteArrayView body)
{
    const auto hash = QCryptographicHash::hash(body, QCryptographicHash::Sha256);
    return QCryptographicHash::hash(hash.toHex() + char(10), QCryptographicHash::Sha256)
        .toHex().toUpper();
}

// Verify and remove only Sprout's previous ownership marker. A mismatched
// marker is an edit: the complete configuration must be left for review.
bool validGeneratedMarker(const QString& original)
{
    constexpr auto marker = "; Sprout Workshop=";
    const auto at = original.indexOf(QLatin1String(marker));
    if (at < 0)
        return true;
    const auto sectionAt = original.lastIndexOf(QStringLiteral("[Workshop]\n"), at);
    const auto end = original.indexOf('\n', at);
    return sectionAt >= 0 && end == original.size() - 1
        && original.indexOf(QLatin1String(marker), at + 1) < 0
        && original.mid(at + int(QByteArrayView(marker).size()), 64)
            == QString::fromLatin1(workshopDigest(original.mid(sectionAt, at - sectionAt).toUtf8()));
}

QByteArray section(QString original, const QString& folder, const QList<UcWorkshopItem>& items,
                   const QSet<QString>& owned)
{
    QStringList output, workshop;
    bool inside = false;
    for (const auto& line : original.split('\n')) {
        const auto trimmed = line.trimmed();
        if (trimmed.startsWith('[') && trimmed.endsWith(']')) {
            const auto isWorkshop = trimmed.compare("[Workshop]", Qt::CaseInsensitive) == 0;
            if (isWorkshop && inside)
                return {};
            inside = isWorkshop;
            if (!inside)
                output << line;
            continue;
        }
        if (inside) {
            if (!trimmed.startsWith(QLatin1String("; Sprout Workshop=")))
                workshop << line;
        } else {
            output << line;
        }
    }

    QStringList retained;
    QSet<QString> external, managed = owned;
    for (const auto& item : items)
        managed.insert(item.id);
    for (const auto& line : workshop) {
        const auto trimmed = line.trimmed();
        const auto split = line.indexOf('=');
        const auto key = split > 0 ? line.left(split).trimmed() : QString();
        if (validId(key)) {
            if (external.contains(key))
                return {};
            external.insert(key);
            if (managed.contains(key))
                continue;
        } else if (key.compare("Folder", Qt::CaseInsensitive) == 0) {
            continue;
        }
        if (!trimmed.isEmpty() || !retained.isEmpty())
            retained << line;
    }
    while (!retained.isEmpty() && retained.last().trimmed().isEmpty())
        retained.removeLast();
    while (!output.isEmpty() && output.last().isEmpty())
        output.removeLast();
    if (items.isEmpty() && retained.isEmpty()) {
        if (output.isEmpty())
            return {};
        return output.join(QChar::LineFeed).toUtf8() + '\n';
    }

    // Keep the generated, checksummed block last: UC's settings parser can
    // then distinguish its ownership marker from all other plugin sections.
    output << "" << "[Workshop]";
    output += retained;
    if (!items.isEmpty()) {
        if (!folder.isEmpty())
            output << "Folder=" + folder;
        for (const auto& item : items)
            output << item.id + '=' + item.name;
    }
    output << "";
    const auto body = output.join(QChar::LineFeed).toUtf8();
    const auto at = body.lastIndexOf("[Workshop]\n");
    if (at < 0)
        return {};
    return body + "; Sprout Workshop=" + workshopDigest(QByteArrayView(body).sliced(at)) + "\n";
}


struct Move {
    QString from, to;
    void undo() const
    {
        if (QFileInfo::exists(from))
            QFile::remove(from);
        if (QFileInfo::exists(to))
            QDir().rename(to, from);
    }
};

} // namespace

bool writeUcWorkshop(const QString& gameRoot, const QString& configPath,
                     const QList<UcWorkshopItem>& items)
{
    const QFileInfo rootInfo(gameRoot), iniFile(configPath);
    const QDir root(rootInfo.canonicalFilePath());
    if (!rootInfo.isDir() || !plain(rootInfo) || root.path().isEmpty() || root.absolutePath() == "/"
        || !iniFile.exists() || !iniFile.isFile() || !plain(iniFile)
        || iniFile.size() > maxState)
        return false;
    QDir workshop(root.filePath("mods/workshop"));
    if (!QDir().mkpath(workshop.path())
        || QFileInfo(workshop.path()).canonicalFilePath() != workshop.absolutePath())
        return false;
    const auto ini = QFileInfo(iniFile.canonicalFilePath());
    if (!ini.isFile() || ini.size() > maxState)
        return false;
    const auto statePath = workshop.filePath(".sprout-uc-workshop.json");
    QByteArray oldIni, oldState;
    QFile file(ini.absoluteFilePath());
    if (!file.open(QIODevice::ReadOnly))
        return false;
    oldIni = file.readAll();
    file.close();
    if (oldIni.size() > maxState || QString::fromUtf8(oldIni).toUtf8() != oldIni)
        return false;
    if (!validGeneratedMarker(QString::fromUtf8(oldIni)))
        return false;
    QStringList oldIds;
    QJsonObject hashes, sidecars;
    if (QFileInfo::exists(statePath)) {
        QFile state(statePath);
        if (!plain(QFileInfo(statePath)) || !state.open(QIODevice::ReadOnly) || state.size() > maxState)
            return false;
        oldState = state.readAll();
        const auto json = QJsonDocument::fromJson(oldState).object();
        oldIds = json.value("ids").toVariant().toStringList();
        hashes = json.value("hashes").toObject();
        sidecars = json.value("sidecars").toObject();
        if (QSet<QString>(oldIds.begin(), oldIds.end()).size() != oldIds.size())
            return false;
        for (const auto& id : oldIds)
            if (!validId(id) || !hashes.contains(id))
                return false;
    }

    QList<UcWorkshopItem> unique;
    for (const auto& item : items) {
        if (!validId(item.id))
            return false;
        for (const auto& existing : unique)
            if (existing.id == item.id)
                return false;
        unique << item;
    }
    QStringList ids;
    QSet<QString> idSet;
    for (const auto& item : unique) {
        ids << item.id;
        idSet.insert(item.id);
    }
    QTemporaryDir stage(root.filePath(".sprout-workshop-XXXXXX"));
    if (!stage.isValid())
        return false;
    QJsonObject nextHashes;
    for (const auto& item : unique) {
        auto title = item.name;
        auto version = item.version;
        if (!validTitle(title) || !validTitle(version) || !copyTree(QDir(item.payload), stage.filePath(item.id)))
            return false;
        QByteArray text = "[Item]\nTitle=" + title.toUtf8() + '\n';
        const auto number = version.toULongLong();
        if (number && QString::number(number) == version)
            text += "Updated=" + QByteArray::number(number) + '\n';
        if (!writeBytes(stage.filePath(item.id + ".ini"), text))
            return false;
        const QFileInfo preview(item.thumbnail);
        if (!item.thumbnail.isEmpty() && (!preview.isFile() || !plain(preview)
            || preview.size() <= 0 || preview.size() > maxSidecar))
            return false;
        if (!item.thumbnail.isEmpty()
            && !QFile::copy(QFileInfo(item.thumbnail).canonicalFilePath(), stage.filePath(item.id + ".preview"))) {
            return false;
        }
    }

    QHash<QString, QString> oldSidecarHashes;
    for (auto it = sidecars.constBegin(); it != sidecars.constEnd(); ++it) {
        const auto name = it.key();
        const QFileInfo info(workshop.filePath(name));
        if (name != name.section('.', 0, 0) + ".ini" && name != name.section('.', 0, 0) + ".preview")
            return false;
        if (!validId(name.section('.', 0, 0)) || !info.exists())
            continue;
        if (!info.isFile() || !plain(info) || info.size() <= 0 || info.size() > maxSidecar)
            return false;
        const auto hash = QString::fromLatin1(fileHash(info.absoluteFilePath()));
        if (hash.isEmpty())
            return false;
        if (hash == it.value().toString())
            oldSidecarHashes.insert(name, hash);
    }
    QSet<QString> oldOwned;
    for (const auto& id : oldIds) {
        const QFileInfo dir(workshop.filePath(id));
        if (!dir.exists())
            continue;
        const auto current = tree(dir.absoluteFilePath());
        if (!current || current->digest != hashes.value(id).toString()) {
            if (idSet.contains(id))
                return false; // Never replace a modified UC export during repair.
            continue; // User-modified exports are kept and only delisted.
        }
        oldOwned << id;
    }
    QSet<QString> adopted;
    for (const auto& item : unique) {
        if (oldOwned.contains(item.id))
            continue;
        const QDir directory(workshop.filePath(item.id));
        if (!directory.exists())
            continue;
        const auto actual = tree(directory.absolutePath());
        const auto expected = tree(stage.filePath(item.id));
        if (!actual || !expected || actual->digest != expected->digest)
            return false; // Preserve foreign content and leave its claim unchanged.
        adopted.insert(item.id); // The mod transaction placed and verified this exact payload.
        oldOwned.insert(item.id);
    }

    QList<Move> moves;
    bool committed = false;
    auto guard = qScopeGuard([&] {
        if (committed)
            return;
        for (auto it = moves.crbegin(); it != moves.crend(); ++it)
            it->undo();
        writeBytes(ini.absoluteFilePath(), oldIni);
        if (oldState.isEmpty())
            QFile::remove(statePath);
        else
            writeBytes(statePath, oldState);
    });
    for (const auto& id : oldOwned) {
        moves.append({workshop.filePath(id), stage.filePath("old-" + id)});
        if (!QDir().rename(moves.last().from, moves.last().to))
            return false;
    }
    for (auto it = oldSidecarHashes.cbegin(); it != oldSidecarHashes.cend(); ++it) {
        moves.append({workshop.filePath(it.key()), stage.filePath("old-" + it.key())});
        if (!QDir().rename(moves.last().from, moves.last().to))
            return false;
    }
    QJsonObject nextSidecars;
    for (const auto& item : unique) {
        for (const auto& suffix : {".ini", ".preview"}) {
            const auto source = QFileInfo(stage.filePath(item.id + suffix));
            if (!source.exists())
                continue;
            const auto dest = workshop.filePath(item.id + suffix);
            if (QFileInfo::exists(dest))
                continue; // Retain an edited or externally managed sidecar.
            if (!QFile::rename(source.absoluteFilePath(), dest))
                return false;
            moves.append({dest, stage.filePath("new-" + source.fileName())});
            const auto hash = QString::fromLatin1(fileHash(dest));
            if (hash.isEmpty())
                return false;
            nextSidecars.insert(item.id + suffix, hash);
        }
        const auto dest = workshop.filePath(item.id);
        if (!adopted.contains(item.id)) {
            if (!QDir().rename(stage.filePath(item.id), dest))
                return false;
            moves.append({dest, stage.filePath("new-" + item.id)});
        }
        const auto exported = tree(dest);
        if (!exported)
            return false;
        nextHashes.insert(item.id, exported->digest);
    }

    QJsonArray idsJson;
    for (const auto& id : ids)
        idsJson << id;
    const auto folder = QDir(ini.absolutePath()).relativeFilePath(workshop.path());
    auto nextIni = section(QString::fromUtf8(oldIni), folder, unique,
                           QSet<QString>(oldIds.cbegin(), oldIds.cend()));
    if (nextIni.isEmpty())
        return false;
    if (nextIni.size() > maxState || !writeBytes(ini.absoluteFilePath(), nextIni)
        || !writeBytes(statePath, QJsonDocument(QJsonObject{{"version", 1}, {"ids", idsJson},
            {"hashes", nextHashes}, {"sidecars", nextSidecars}}).toJson(QJsonDocument::Compact)))
        return false;
    committed = true;
    return true;
}

} // namespace arachnel::core
