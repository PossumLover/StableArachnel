#include "mod_archive.h"

#include <QCoreApplication>
#include <QDir>
#include <QDirListing>
#include <QElapsedTimer>
#include <QFile>
#include <QHash>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QStringTokenizer>
#include <QTemporaryDir>
#include <QtEndian>

#include <algorithm>
#include <array>
#include <utility>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace arachnel::mods {
namespace archive {
bool inflateRaw(QByteArrayView data, qsizetype expected, QByteArray& out);
}
namespace {

constexpr qint64 maxFile = 256LL << 20;
constexpr qint64 maxTotal = 2LL << 30;
constexpr qint64 maxMetadata = 16LL << 20;
constexpr int maxEntries = 20000;
constexpr int maxDepth = 48;

struct Entry {
    QString path;
    bool dir = false;
    qint64 size = 0;
    quint32 crc = 0;
    quint32 packed = 0;
    quint32 offset = 0;
    quint16 method = 0;
    quint16 flags = 0;

    QByteArray zipName() const { return path.toUtf8() + (dir ? "/" : ""); }
};

bool isLink(const QFileInfo& info)
{
    if (info.isSymLink() || info.isJunction() || info.isShortcut())
        return true;
#ifdef Q_OS_WIN
    const QString path = QDir::toNativeSeparators(info.absoluteFilePath());
    const DWORD attributes = GetFileAttributesW(reinterpret_cast<LPCWSTR>(path.utf16()));
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT);
#else
    return false;
#endif
}

bool safeLocation(QFileInfo info)
{
    for (;;) {
        if (isLink(info))
            return false;
        if (info.isRoot())
            return true;
        const QFileInfo parent(info.absolutePath());
        if (parent.absoluteFilePath() == info.absoluteFilePath())
            return false;
        info = parent;
    }
}

bool safeComponent(const QString& part)
{
    static const QRegularExpression forbidden(R"([<>:"\\|?*\x00-\x1f\x7f])");
    static const QRegularExpression device(
        R"(^(?:con|prn|aux|nul|clock\$|conin\$|conout\$|(?:com|lpt)[0-9¹²³]) *(?:\.|$))",
        QRegularExpression::CaseInsensitiveOption);
    return !part.isEmpty() && part.toUtf8().size() <= 255 && !part.endsWith('.')
        && !part.endsWith(' ') && !part.endsWith(".lnk", Qt::CaseInsensitive)
        && !part.contains(forbidden) && !part.contains(device);
}

// Track implicit parents as well: "a/b" followed by "A" cannot become a file,
// and a later explicit directory record is permitted exactly once.
struct Manifest {
    struct Node {
        QString spelling;
        bool dir;
        bool explicitEntry;
    };
    QHash<QString, Node> nodes;
    QList<Entry> entries;
    qint64 total = 0;
    qint64 names = 0;

    bool add(const Entry& entry)
    {
        if (entry.path.size() > 1024 || entry.path.count('/') >= maxDepth
            || entry.size < 0 || entry.size > maxFile || (entry.dir && entry.size)
            || (total += entry.size) > maxTotal || (names += entry.path.size()) > maxMetadata / 2)
            return false;
        QString prefix;
        for (const QString& part : entry.path.split('/')) {
            if (!safeComponent(part))
                return false;
            if (!prefix.isEmpty())
                prefix += '/';
            prefix += part;
            const bool leaf = prefix == entry.path;
            const bool dir = !leaf || entry.dir;
            const QString key = prefix.normalized(QString::NormalizationForm_C).toCaseFolded();
            auto it = nodes.find(key);
            if (it == nodes.end()) {
                if (nodes.size() >= maxEntries)
                    return false;
                nodes.insert(key, {prefix, dir, leaf});
            } else {
                if (it->spelling != prefix || !dir || !it->dir || (leaf && it->explicitEntry))
                    return false;
                it->explicitEntry |= leaf;
            }
        }
        entries.append(entry);
        return true;
    }
};

quint32 checksum(QByteArrayView bytes)
{
    static constexpr auto table = [] {
        std::array<quint32, 256> values{};
        for (quint32 i = 0; i < 256; ++i) {
            quint32 value = i;
            for (int bit = 0; bit < 8; ++bit)
                value = (value >> 1) ^ ((value & 1) ? 0xedb88320u : 0);
            values[i] = value;
        }
        return values;
    }();
    quint32 crc = 0xffffffffu;
    for (char ch : bytes)
        crc = (crc >> 8) ^ table[(crc ^ quint8(ch)) & 255];
    return ~crc;
}

quint16 u16(const QByteArray& data, int at)
{
    return qFromLittleEndian<quint16>(data.constData() + at);
}

quint32 u32(const QByteArray& data, int at)
{
    return qFromLittleEndian<quint32>(data.constData() + at);
}

bool readLocal(QFile& file, Entry& entry, const QByteArray& name, qint64 end)
{
    if (!file.seek(entry.offset))
        return false;
    const QByteArray header = file.read(30);
    if (header.size() != 30 || u32(header, 0) != 0x04034b50 || u16(header, 6) != entry.flags
        || u16(header, 8) != entry.method || u16(header, 26) != name.size()
        || file.read(name.size()) != name)
        return false;
    if (!(entry.flags & 8) && (u32(header, 14) != entry.crc || u32(header, 18) != entry.packed
                               || u32(header, 22) != entry.size))
        return false;
    const qint64 start = file.pos() + u16(header, 28);
    if (start + entry.packed > end)
        return false;
    entry.offset = quint32(start);
    return true;
}

bool readCentral(QFile& file, Manifest& manifest, qint64 end)
{
    const QByteArray h = file.read(46);
    if (h.size() != 46 || u32(h, 0) != 0x02014b50 || u16(h, 34) != 0)
        return false;
    Entry e;
    e.flags = u16(h, 8);
    e.method = u16(h, 10);
    e.crc = u32(h, 16);
    e.packed = u32(h, 20);
    e.size = u32(h, 24);
    e.offset = u32(h, 42);
    if ((e.flags & ~0x080e) || (e.method != 0 && e.method != 8)
        || (e.method == 0 && e.packed != e.size) || e.packed > maxFile + (1 << 20))
        return false;
    const QByteArray name = file.read(u16(h, 28));
    if (name.size() != u16(h, 28) || !name.isValidUtf8())
        return false;
    e.dir = name.endsWith('/');
    e.path = QString::fromUtf8(name);
    if (e.dir)
        e.path.chop(1);
    const quint32 attributes = u32(h, 38);
    const quint32 type = attributes >> 28;
    if ((attributes & 0x408) || ((attributes & 0x10) && !e.dir)
        || (type && type != (e.dir ? 4u : 8u)) || e.zipName() != name)
        return false;
    const qint64 next = file.pos() + u16(h, 30) + u16(h, 32);
    return next <= end && file.seek(next) && manifest.add(e);
}

bool readZip(QFile& file, Manifest& manifest)
{
    if (!file.seek(std::max<qint64>(0, file.size() - 65557)))
        return false;
    const QByteArray tail = file.read(65557);
    int at = int(tail.size()) - 22;
    while (at >= 0 && (u32(tail, at) != 0x06054b50 || at + 22 + u16(tail, at + 20) != tail.size()))
        --at;
    if (at < 0 || u32(tail, at + 4) != 0)
        return false;
    const int count = u16(tail, at + 10);
    const qint64 start = u32(tail, at + 16);
    const qint64 end = start + u32(tail, at + 12);
    if (count != u16(tail, at + 8) || count > maxEntries || end - start > maxMetadata
        || end != file.size() - tail.size() + at || !file.seek(start))
        return false;
    for (int i = 0; i < count; ++i) {
        if (!readCentral(file, manifest, end))
            return false;
    }
    if (file.pos() != end)
        return false;
    auto& entries = manifest.entries;
    std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) {
        return a.offset < b.offset;
    });
    for (qsizetype i = 0; i < entries.size(); ++i) {
        const qint64 limit = i + 1 < entries.size() ? entries[i + 1].offset : start;
        if (!readLocal(file, entries[i], entries[i].zipName(), limit))
            return false;
    }
    return true;
}

bool materialize(const QDir& root, const Entry& e, const QByteArray& bytes)
{
    if (bytes.size() != e.size || checksum(bytes) != e.crc)
        return false;
    const QString path = root.filePath(e.path);
    if (e.dir)
        return root.mkpath(e.path);
    QFile output(path);
    return QDir().mkpath(QFileInfo(path).absolutePath()) && output.open(QIODevice::NewOnly | QIODevice::WriteOnly)
        && output.write(bytes) == bytes.size() && output.flush();
}

bool unpackZip(QFile& file, const QDir& root)
{
    Manifest manifest;
    if (!readZip(file, manifest))
        return false;
    for (const Entry& e : std::as_const(manifest.entries)) {
        if (!file.seek(e.offset))
            return false;
        QByteArray bytes = file.read(e.packed);
        if (bytes.size() != e.packed)
            return false;
        if (e.method == 8) {
            QByteArray decoded;
            if (!archive::inflateRaw(bytes, e.size, decoded))
                return false;
            bytes.swap(decoded);
        }
        if (!materialize(root, e, bytes))
            return false;
    }
    return true;
}

bool collect(const QDir& root, const QString& prefix, Manifest& manifest)
{
    using Flag = QDirListing::IteratorFlag;
    QDirListing listing(root.filePath(prefix), Flag::IncludeHidden);
    for (const auto& item : listing) {
        const QFileInfo info = item.fileInfo();
        if (isLink(info) || !info.isReadable() || (!info.isDir() && !info.isFile()))
            return false;
        const QString path = prefix + info.fileName();
        if (!manifest.add({path, info.isDir(), info.isDir() ? 0 : info.size()}))
            return false;
        if (info.isDir() && !collect(root, path + '/', manifest))
            return false;
    }
    return true;
}

void put16(QByteArray& data, quint16 value)
{
    value = qToLittleEndian(value);
    data.append(reinterpret_cast<const char*>(&value), 2);
}

void put32(QByteArray& data, quint32 value)
{
    value = qToLittleEndian(value);
    data.append(reinterpret_cast<const char*>(&value), 4);
}

QByteArray zipHeader(const Entry& e, bool central)
{
    const QByteArray name = e.zipName();
    QByteArray h;
    put32(h, central ? 0x02014b50 : 0x04034b50);
    if (central)
        put16(h, 20);
    put16(h, 20);
    put16(h, 0x0800); // UTF-8, stored
    put16(h, 0);
    put16(h, 0);
    put16(h, 33); // DOS epoch
    put32(h, e.crc);
    put32(h, quint32(e.size));
    put32(h, quint32(e.size));
    put16(h, quint16(name.size()));
    put16(h, 0);
    if (central) {
        put16(h, 0);
        put16(h, 0);
        put16(h, 0);
        put32(h, e.dir ? 0x10 : 0);
        put32(h, e.offset);
    }
    return h + name;
}

bool writeZip(const QDir& root, Manifest& manifest, QSaveFile& output)
{
    QByteArray central;
    for (Entry& e : manifest.entries) {
        QByteArray bytes;
        if (!e.dir) {
            QFile file(root.filePath(e.path));
            if (!safeLocation(QFileInfo(file)) || !file.open(QIODevice::ReadOnly))
                return false;
            bytes = file.read(e.size + 1);
            if (bytes.size() != e.size || file.error() != QFileDevice::NoError)
                return false;
        }
        e.offset = quint32(output.pos());
        e.crc = checksum(bytes);
        const QByteArray header = zipHeader(e, false);
        central += zipHeader(e, true);
        if (central.size() > maxMetadata || output.write(header) != header.size()
            || output.write(bytes) != bytes.size())
            return false;
    }
    const quint32 size = quint32(central.size());
    const quint16 count = quint16(manifest.entries.size());
    put32(central, 0x06054b50);
    put32(central, 0);
    put16(central, count);
    put16(central, count);
    put32(central, size);
    put32(central, quint32(output.pos()));
    put16(central, 0);
    return output.write(central) == central.size() && output.commit();
}

QString sevenZip()
{
#ifdef Q_OS_WIN
    for (const char* key : {"ProgramW6432", "ProgramFiles", "ProgramFiles(x86)"}) {
        const QString base = qEnvironmentVariable(key);
        const QString candidate = base + "/7-Zip/7z.exe";
        if (QDir::isAbsolutePath(base) && QFileInfo(candidate).isFile())
            return candidate;
    }
#endif
    for (const QString& name : QStringList{"7zz", "7z", "7za"}) {
        const QString path = QStandardPaths::findExecutable(name);
        if (!path.isEmpty())
            return path;
    }
    return {};
}

template<typename Consumer>
bool runSevenZip(const QString& program, const QString& path, bool list, Consumer consume)
{
    QProcess process;
    process.setStandardInputFile(QProcess::nullDevice());
    process.setStandardErrorFile(QProcess::nullDevice());
    QStringList args = list ? QStringList{"l", "-slt", "-ba"} : QStringList{"x", "-so"};
    args << "-t7z" << "-sccUTF-8" << "-bd" << "-y" << "--" << path;
    process.start(program, args, QIODevice::ReadOnly);
    if (!process.waitForStarted(5000))
        return false;
    QElapsedTimer timer;
    timer.start();
    while (process.state() != QProcess::NotRunning) {
        process.waitForReadyRead(500);
        if (timer.elapsed() > 300000 || !consume(process.readAllStandardOutput())) {
            process.kill();
            process.waitForFinished(5000);
            return false;
        }
    }
    return process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0
        && consume(process.readAllStandardOutput());
}

bool addSevenEntry(const QHash<QString, QString>& fields, Manifest& manifest)
{
    if (fields.value("Encrypted") != "-" || fields.contains("Symbolic Link")
        || fields.contains("Hard Link") || fields.contains("Reparse Point")
        || fields.contains("Alternate Stream") || fields.value("Anti") == "+")
        return false;
    const QString attributes = fields.value("Attributes").trimmed();
    const QString dos = attributes.section(' ', 0, 0);
    const QString unixMode = attributes.section(' ', -1);
    if (dos.contains('L') || (unixMode.size() >= 10 && !unixMode.startsWith('-')
                              && !unixMode.startsWith('d')))
        return false;
    Entry entry;
    entry.path = fields.value("Path");
    entry.path.replace('\\', '/');
    entry.dir = dos.contains('D') || unixMode.startsWith('d') || fields.value("Folder") == "+";
    bool ok = false;
    entry.size = fields.value("Size").toLongLong(&ok);
    if (!ok)
        return false;
    const QString crc = fields.value("CRC");
    if (!crc.isEmpty() || entry.size) {
        entry.crc = crc.toUInt(&ok, 16);
        if (!ok || crc.size() != 8)
            return false;
    }
    return manifest.add(entry);
}

bool parseSevenListing(const QByteArray& data, Manifest& manifest)
{
    if (!data.isValidUtf8() || data.contains('\0'))
        return false;
    QHash<QString, QString> fields;
    const QString listing = QString::fromUtf8(data);
    for (QStringView line : QStringView(listing).tokenize(u'\n')) {
        if (line.endsWith(u'\r'))
            line.chop(1);
        if (line.isEmpty()) {
            if (!fields.isEmpty() && !addSevenEntry(fields, manifest))
                return false;
            fields.clear();
            continue;
        }
        const qsizetype sep = line.indexOf(u" = ");
        if (sep <= 0 || sep > 64 || fields.size() >= 64 || line.contains(u'\r'))
            return false;
        const QString key = line.left(sep).toString();
        if (fields.contains(key) || (fields.isEmpty() && key != "Path"))
            return false;
        fields.insert(key, line.mid(sep + 3).toString());
    }
    return fields.isEmpty() || addSevenEntry(fields, manifest);
}

bool unpackSeven(const QString& program, const QString& path, const QDir& root)
{
    QByteArray listing;
    Manifest manifest;
    if (!runSevenZip(program, path, true, [&](const QByteArray& chunk) {
            if (listing.size() + chunk.size() > maxMetadata)
                return false;
            listing += chunk;
            return true;
        }) || !parseSevenListing(listing, manifest))
        return false;

    // A single pass also handles solid archives. Only this process creates paths;
    // check each stream boundary against the preflight size and CRC.
    const auto& entries = std::as_const(manifest.entries);
    qsizetype index = 0;
    QByteArray bytes;
    const auto consume = [&](QByteArrayView chunk) {
        while (index < entries.size()) {
            const Entry& e = entries[index];
            const qsizetype count = std::min<qsizetype>(chunk.size(), e.size - bytes.size());
            bytes.append(chunk.first(count));
            chunk = chunk.sliced(count);
            if (bytes.size() < e.size)
                break;
            if (!materialize(root, e, bytes))
                return false;
            bytes.clear();
            ++index;
        }
        return chunk.isEmpty();
    };
    return runSevenZip(program, path, false, consume) && index == entries.size();
}

bool emptyOrMissing(const QFileInfo& dest)
{
    constexpr auto filters = QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System;
    return !dest.isRoot() && safeLocation(dest) && dest.dir().exists()
        && (!dest.exists() || (dest.isDir() && dest.isReadable()
                              && QDir(dest.absoluteFilePath()).isEmpty(filters)));
}

bool publish(QTemporaryDir& staging, const QString& destination)
{
    const QFileInfo dest(destination);
    if (!emptyOrMissing(dest))
        return false;
    const bool existed = dest.exists();
    QDir parent = dest.dir();
    if (existed && !parent.rmdir(destination))
        return false;
    if (!parent.rename(staging.path(), destination)) {
        if (existed)
            parent.mkdir(destination);
        return false;
    }
    staging.setAutoRemove(false);
    return true;
}

} // namespace

ModResult extractModArchive(const QString& archivePath, const QString& emptyDestination)
{
    const QFileInfo source(archivePath);
    const QFileInfo dest(QDir::cleanPath(emptyDestination));
    if (emptyDestination.isEmpty() || !emptyOrMissing(dest))
        return {false, QCoreApplication::translate("Mods", "Choose an empty folder for the extracted mod.")};
    QFile file(source.absoluteFilePath());
    if (!source.isFile() || !safeLocation(source) || source.size() > maxTotal + 2 * maxMetadata
        || !file.open(QIODevice::ReadOnly))
        return {false, QCoreApplication::translate("Mods", "Cannot open the mod archive or it exceeds the size limit.")};
    QTemporaryDir staging(dest.dir().absoluteFilePath(".mod-import-XXXXXX"));
    if (!staging.isValid())
        return {false, QCoreApplication::translate("Mods", "Cannot create a temporary mod folder.")};
    const QDir root(staging.path());
    bool ok = false;
    if (file.peek(6) == QByteArray::fromHex("377abcaf271c")) {
        const QString program = sevenZip();
        if (program.isEmpty())
            return {false, QCoreApplication::translate("Mods", "Install 7-Zip to import .7z mod archives.")};
        ok = unpackSeven(program, source.absoluteFilePath(), root);
    } else {
        ok = unpackZip(file, root);
    }
    if (!ok)
        return {false, QCoreApplication::translate("Mods", "Cannot extract the mod archive. It may be corrupt, unsafe, unsupported or too large.")};
    if (!publish(staging, dest.absoluteFilePath()))
        return {false, QCoreApplication::translate("Mods", "Cannot move the extracted mod into the destination folder.")};
    return {true, {}};
}

ModResult writeModZip(const QString& folder, const QString& outputPath)
{
    const QFileInfo source(QDir::cleanPath(folder));
    const QFileInfo dest(outputPath);
    if (folder.isEmpty() || outputPath.isEmpty() || !source.isDir() || !source.isReadable()
        || !safeLocation(source) || !safeLocation(dest) || !dest.dir().exists()
        || (dest.exists() && !dest.isFile()))
        return {false, QCoreApplication::translate("Mods", "Invalid mod folder or ZIP output path.")};
    const QDir root(source.canonicalFilePath());
    const QString parent = dest.dir().canonicalPath();
    const QString relative = root.relativeFilePath(parent);
    if (relative == "." || (!QDir::isAbsolutePath(relative) && relative != ".." && !relative.startsWith("../")))
        return {false, QCoreApplication::translate("Mods", "Save the ZIP file outside the mod folder.")};
    Manifest manifest;
    if (!collect(root, {}, manifest))
        return {false, QCoreApplication::translate("Mods", "The mod folder contains unsafe, unreadable or oversized entries.")};
    QSaveFile output(dest.absoluteFilePath());
    if (!output.open(QIODevice::WriteOnly) || !writeZip(root, manifest, output))
        return {false, QCoreApplication::translate("Mods", "Cannot write the mod ZIP file.")};
    return {true, {}};
}

} // namespace arachnel::mods
