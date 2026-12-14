#include "mod_archive.h"

#include <QDataStream>
#include <QDir>
#include <QFile>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

#include <filesystem>

using namespace arachnel::mods;

namespace {

bool put(const QString& path, const QByteArray& bytes)
{
    QFile file(path);
    return QDir().mkpath(QFileInfo(path).absolutePath()) && file.open(QIODevice::WriteOnly)
        && file.write(bytes) == bytes.size() && file.flush();
}

QByteArray get(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

struct Member {
    QByteArray name;
    QByteArray data = "hello";
    quint32 attributes = 0100644u << 16;
    QByteArray compressed;
    int declared = -1;
};

quint32 crc32(const QByteArray& bytes)
{
    quint32 value = ~0u;
    for (char c : bytes) {
        value ^= quint8(c);
        for (int bit = 0; bit < 8; ++bit)
            value = (value >> 1) ^ ((value & 1) ? 0xedb88320u : 0u);
    }
    return ~value;
}

// Model a streaming producer: local sizes are zero, then a data descriptor
// follows each raw DEFLATE stream. Include an archive comment as well.
QByteArray streamingZip(const QList<Member>& members)
{
    QByteArray zip, central;
    QDataStream out(&zip, QIODevice::WriteOnly);
    QDataStream index(&central, QIODevice::WriteOnly);
    out.setByteOrder(QDataStream::LittleEndian);
    index.setByteOrder(QDataStream::LittleEndian);
    for (const auto& member : members) {
        const quint32 offset = zip.size();
        const auto& name = member.name;
        QByteArray raw = member.compressed;
        if (raw.isEmpty()) {
            const QByteArray framed = qCompress(member.data, 9);
            raw = framed.mid(6, framed.size() - 10); // omit Qt length, zlib header and Adler-32
        }
        const quint32 crc = crc32(member.data);
        const quint32 size = member.declared < 0 ? member.data.size() : member.declared;
        out << quint32(0x04034b50) << quint16(20) << quint16(8) << quint16(8)
            << quint32(0) << quint32(0) << quint32(0) << quint32(0)
            << quint16(name.size()) << quint16(0);
        out.writeRawData(name.constData(), name.size());
        out.writeRawData(raw.constData(), raw.size());
        out << quint32(0x08074b50) << crc << quint32(raw.size()) << size;
        index << quint32(0x02014b50) << quint16(0x0314) << quint16(20) << quint16(8)
              << quint16(8) << quint32(0) << crc << quint32(raw.size()) << size
              << quint16(name.size()) << quint16(0) << quint16(0) << quint16(0)
              << quint16(0) << member.attributes << offset;
        index.writeRawData(name.constData(), name.size());
    }
    const quint32 offset = zip.size();
    out.writeRawData(central.constData(), central.size());
    out << quint32(0x06054b50) << quint32(0) << quint16(members.size())
        << quint16(members.size()) << quint32(central.size()) << offset << quint16(4);
    out.writeRawData("test", 4);
    return zip;
}

} // namespace

class ModArchiveTests : public QObject {
    Q_OBJECT

private slots:
    void storedRoundTrip()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString name = QStringLiteral("skins/雪/é.bin");
        const QByteArray binary = QByteArray::fromHex("00ff01fe0002");
        QVERIFY(put(temp.filePath("in/" + name), binary));
        QVERIFY(put(temp.filePath("in/.hidden"), {}));
        QVERIFY(QDir().mkpath(temp.filePath("in/empty")));
        QVERIFY(QDir().mkpath(temp.filePath("out")));
        const QString zip = temp.filePath("mod.zip");
        QVERIFY(put(zip, "old archive"));
        const auto saved = writeModZip(temp.filePath("in"), zip);
        QVERIFY2(saved.ok, qPrintable(saved.error));
        const auto result = extractModArchive(zip, temp.filePath("out"));
        QVERIFY2(result.ok, qPrintable(result.error));
        QCOMPARE(get(temp.filePath("out/" + name)), binary);
        QVERIFY(QFileInfo(temp.filePath("out/empty")).isDir());
        QVERIFY(QFileInfo(temp.filePath("out/.hidden")).isFile());
        QVERIFY(!extractModArchive(zip, temp.filePath("out")).ok);
        QCOMPARE(get(temp.filePath("out/" + name)), binary);
    }

    void deflatedStreams()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QByteArray payload;
        for (int i = 0; i < 9000; ++i)
            payload += "mods/assets/" + QByteArray::number(i) + '\0';
        const QString zip = temp.filePath("stream.zip");
        QVERIFY(put(zip, streamingZip({
            {"fixed", "hello", 0, QByteArray::fromHex("cb48cdc9c90700")},
            {"stored", "hello", 0, QByteArray::fromHex("010500faff68656c6c6f")},
            {"nested/dynamic", payload},
        })));
        const auto result = extractModArchive(zip, temp.filePath("out"));
        QVERIFY2(result.ok, qPrintable(result.error));
        QCOMPARE(get(temp.filePath("out/fixed")), QByteArray("hello"));
        QCOMPARE(get(temp.filePath("out/stored")), QByteArray("hello"));
        QCOMPARE(get(temp.filePath("out/nested/dynamic")), payload);
    }

    void rejectsUnsafeEntries_data()
    {
        QTest::addColumn<QByteArray>("archive");
        for (const QByteArray& name : QList<QByteArray>{"../escape", "/absolute", "C:/drive",
                 "a\\..\\escape", "a/./b", "a//b", "a/b.", "aux.txt", "name:stream",
                 "name ", "file.lnk", QByteArray("nul\0byte", 8), QByteArray("\xff", 1)}) {
            QTest::newRow(name.toHex().constData()) << streamingZip({{name}});
        }
        QTest::newRow("symlink") << streamingZip({{"link", "../escape", 0120777u << 16}});
        QTest::newRow("reparse") << streamingZip({{"junction", "hello", 0x400}});
        QTest::newRow("duplicate") << streamingZip({{"a"}, {"a"}});
        QTest::newRow("case") << streamingZip({{"a/file"}, {"A/file"}});
        QTest::newRow("parent-file") << streamingZip({{"a/b"}, {"a"}});
        QTest::newRow("file-parent") << streamingZip({{"a"}, {"a/b"}});
        QTest::newRow("large") << streamingZip({{"big", "hello", 0, {}, 0x40000000}});
        QTest::newRow("overrun") << streamingZip({{"ok"}, {"small", "hello", 0, {}, 4}});
        QTest::newRow("truncated") << streamingZip({{"ok"}, {"bad", "hello", 0, "\x03"}});
        QTest::newRow("crc") << streamingZip({{"ok"}, {"bad", "wrong", 0, QByteArray::fromHex("cb48cdc9c90700")}});
        QByteArray different = streamingZip({{"valid"}});
        different.replace(30, 5, "../xx");
        QTest::newRow("local-name") << different;
    }

    void rejectsUnsafeEntries()
    {
        QFETCH(QByteArray, archive);
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QVERIFY(QDir().mkpath(temp.filePath("out")));
        QVERIFY(put(temp.filePath("a.zip"), archive));
        const auto result = extractModArchive(temp.filePath("a.zip"), temp.filePath("out"));
        QVERIFY(!result.ok);
        QVERIFY(!result.error.isEmpty());
        QVERIFY(QDir(temp.filePath("out")).isEmpty());
        QVERIFY(!QFileInfo::exists(temp.filePath("escape")));
    }

    void failedExportPreservesFile()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString source = temp.filePath("source");
        const QString zip = temp.filePath("saved.zip");
        QVERIFY(put(zip, "original"));
        QVERIFY(put(source + "/bad.lnk", "data"));
        QVERIFY(!writeModZip(source, zip).ok);
        QCOMPARE(get(zip), QByteArray("original"));
        QVERIFY(QFile::remove(source + "/bad.lnk"));
        QVERIFY(!writeModZip(source, source + "/self.zip").ok);
        QVERIFY(!QFileInfo::exists(source + "/self.zip"));
    }

    void sourceAndDestinationLinks()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QVERIFY(put(temp.filePath("src/file"), "abc"));
        QVERIFY(writeModZip(temp.filePath("src"), temp.filePath("a.zip")).ok);
        QVERIFY(QDir().mkpath(temp.filePath("empty")));
        std::error_code ec;
        std::filesystem::create_directory_symlink(QFileInfo(temp.filePath("empty")).filesystemFilePath(),
                                                  QFileInfo(temp.filePath("src/link")).filesystemFilePath(), ec);
        if (ec)
            QSKIP("Directory links unavailable");
        QVERIFY(!writeModZip(temp.filePath("src"), temp.filePath("b.zip")).ok);
        QVERIFY(!extractModArchive(temp.filePath("a.zip"), temp.filePath("src/link")).ok);
        QVERIFY(QDir(temp.filePath("empty")).isEmpty());
    }

    void sevenZipWhenInstalled()
    {
        QString program;
        for (const QString& name : QStringList{"7zz", "7z", "7za"}) {
            program = QStandardPaths::findExecutable(name);
            if (!program.isEmpty())
                break;
        }
#ifdef Q_OS_WIN
        if (program.isEmpty())
            program = qEnvironmentVariable("ProgramFiles") + "/7-Zip/7z.exe";
#endif
        if (!QFileInfo(program).isFile())
            QSKIP("7-Zip unavailable");
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QVERIFY(put(temp.filePath("tree/nested/file"), "content"));
        QVERIFY(put(temp.filePath("tree/other"), "different"));
        QProcess process;
        process.setWorkingDirectory(temp.path());
        process.start(program, {"a", "-t7z", "input.7z", "tree"});
        QVERIFY(process.waitForFinished());
        QCOMPARE(process.exitCode(), 0);
        const auto result = extractModArchive(temp.filePath("input.7z"), temp.filePath("out"));
        QVERIFY2(result.ok, qPrintable(result.error));
        QCOMPARE(get(temp.filePath("out/tree/nested/file")), QByteArray("content"));
        QCOMPARE(get(temp.filePath("out/tree/other")), QByteArray("different"));

        QVERIFY(put(temp.filePath("tree/unsafe.lnk"), "not a shortcut"));
        process.start(program, {"a", "-t7z", "invalid.7z", "tree"});
        QVERIFY(process.waitForFinished());
        QCOMPARE(process.exitCode(), 0);
        QVERIFY(!extractModArchive(temp.filePath("invalid.7z"), temp.filePath("rejected")).ok);
        QVERIFY(!QFileInfo::exists(temp.filePath("rejected")));
    }
};

QTEST_GUILESS_MAIN(ModArchiveTests)
#include "mod_archive_tests.moc"
