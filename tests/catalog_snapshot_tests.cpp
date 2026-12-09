// Pins the binary catalog snapshot: a round trip keeps every entry, and any damaged, foreign or
// stale file is refused (the catalog is then rebuilt from JSON instead of loading garbage).
#include "catalog_snapshot.h"
#include "catalog_types.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QStandardPaths>
#include <QtTest>

#include <cstring>
#include <functional>

using namespace arachnel::core;

namespace {

const QString kSource = QStringLiteral("snap/test:source");
const QByteArray kKey("payload-key");

QVector<CatalogEntry> sampleEntries(int count)
{
    QVector<CatalogEntry> entries;
    for (int i = 0; i < count; ++i) {
        CatalogEntry e;
        e.id = QStringLiteral("steam-%1").arg(i);
        e.title = QStringLiteral("Game №%1 – ünïcode").arg(i);
        e.sourceId = QStringLiteral("src");
        e.magnetUris = {QStringLiteral("magnet:?xt=%1").arg(i), QStringLiteral("magnet:?b")};
        e.genreBits = 0x80000001u + i;
        e.hypeScore = 1.5 * i;
        e.uploadDay = 2460000 + i;
        e.sizeBytes = qint64(i) << 33;
        e.hasDrm = i % 2;
        if (i % 3 == 0) {
            CatalogComponent addon;
            addon.id = QStringLiteral("dlc-%1").arg(i);
            addon.title = QStringLiteral("DLC");
            addon.screenshotUrls = {QStringLiteral("a"), QStringLiteral("b")};
            addon.optional = true;
            e.addons = {addon, addon};
        }
        entries << e;
    }
    return entries;
}

QString describe(const QVector<CatalogEntry>& entries)
{
    QStringList out;
    for (const auto& e : entries) {
        QStringList addons;
        for (const auto& a : e.addons)
            addons << a.id + QLatin1Char('/') + a.screenshotUrls.join(QLatin1Char('+')) + QLatin1Char('/')
                          + QString::number(a.optional);
        out << QStringLiteral("%1|%2|%3|%4|%5|%6|%7|%8|%9")
                   .arg(e.id, e.title, e.magnetUris.join(QLatin1Char(',')))
                   .arg(e.genreBits).arg(e.hypeScore).arg(e.uploadDay).arg(e.sizeBytes).arg(e.hasDrm)
                   .arg(addons.join(QLatin1Char(',')));
    }
    return out.join(QLatin1Char('\n'));
}

QString snapshotFile()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
        + QStringLiteral("/catalog-cache/snap_test_source.snapshot");
}

QByteArray readSnapshot()
{
    QFile f(snapshotFile());
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

void writeSnapshot(const QByteArray& bytes)
{
    QFile f(snapshotFile());
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    f.write(bytes);
}

template <typename T>
void poke(QByteArray& bytes, qsizetype at, T value)
{
    memcpy(bytes.data() + at, &value, sizeof(T));
}

template <typename T>
T peek(const QByteArray& bytes, qsizetype at)
{
    T value{};
    memcpy(&value, bytes.constData() + at, sizeof(T));
    return value;
}

// Offsets of the header fields that follow the variable-length build and key strings.
struct Layout {
    qsizetype buildLen = 16, build = 20, keyLen = 0, key = 0, count = 0, blockCount = 0, table = 0;
    explicit Layout(const QByteArray& b)
    {
        keyLen = build + peek<quint32>(b, buildLen);
        key = keyLen + 4;
        count = key + peek<quint32>(b, keyLen);
        blockCount = count + 4;
        table = blockCount + 4;
    }
};

using Damage = std::function<void(QByteArray&)>;

} // namespace

Q_DECLARE_METATYPE(Damage)

class CatalogSnapshotTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setApplicationName(QStringLiteral("sprout-catalog-snapshot-tests"));
    }

    void roundTrip_data()
    {
        QTest::addColumn<int>("count");
        QTest::newRow("one entry, one block") << 1;
        QTest::newRow("fewer entries than blocks") << 5;
        QTest::newRow("many entries, sixteen blocks") << 101;
    }

    void roundTrip()
    {
        QFETCH(int, count);
        const auto entries = sampleEntries(count);
        QVERIFY(CatalogSnapshot::save(kSource, kKey, entries));
        QVERIFY(CatalogSnapshot::exists(kSource));
        QVERIFY(QFileInfo::exists(snapshotFile()));
        QVector<CatalogEntry> loaded;
        QVERIFY(CatalogSnapshot::load(kSource, kKey, &loaded));
        QCOMPARE(describe(loaded), describe(entries));
        CatalogSnapshot::remove(kSource);
        QVERIFY(!CatalogSnapshot::exists(kSource));
    }

    void refusesBadInput()
    {
        QVERIFY(!CatalogSnapshot::save({}, kKey, sampleEntries(1)));
        QVERIFY(!CatalogSnapshot::save(kSource, {}, sampleEntries(1)));
        QVERIFY(!CatalogSnapshot::save(kSource, kKey, {}));
        QVERIFY(CatalogSnapshot::save(kSource, kKey, sampleEntries(3)));
        QVector<CatalogEntry> out;
        QVERIFY(!CatalogSnapshot::load({}, kKey, &out));
        QVERIFY(!CatalogSnapshot::load(kSource, {}, &out));
        QVERIFY(!CatalogSnapshot::load(kSource, kKey, nullptr));
        QVERIFY(!CatalogSnapshot::load(kSource, "other-key", &out));
        QVERIFY(out.isEmpty());
        CatalogSnapshot::remove(kSource);
        QVERIFY(!CatalogSnapshot::load(kSource, kKey, &out));
    }

    void refusesDamagedFiles_data()
    {
        QTest::addColumn<Damage>("damage");
        QTest::newRow("shorter than a header") << Damage([](QByteArray& b) { b.truncate(63); });
        QTest::newRow("wrong magic") << Damage([](QByteArray& b) { b[0] = b[0] ^ 1; });
        QTest::newRow("other format version") << Damage([](QByteArray& b) { poke<quint32>(b, 4, 2); });
        QTest::newRow("other struct size") << Damage([](QByteArray& b) { poke<quint64>(b, 8, 1); });
        QTest::newRow("build id too long") << Damage([](QByteArray& b) { poke<quint32>(b, 16, 257); });
        QTest::newRow("build id past the end") << Damage([](QByteArray& b) { b.truncate(Layout(b).build + 2); b.append(QByteArray(64, 0)); poke<quint32>(b, 16, 200); });
        QTest::newRow("other build") << Damage([](QByteArray& b) { b[Layout(b).build] = b[Layout(b).build] ^ 1; });
        QTest::newRow("key too long") << Damage([](QByteArray& b) { poke<quint32>(b, Layout(b).keyLen, 257); });
        QTest::newRow("other key") << Damage([](QByteArray& b) { b[Layout(b).key] = 'X'; });
        QTest::newRow("no entries") << Damage([](QByteArray& b) { poke<quint32>(b, Layout(b).count, 0); });
        QTest::newRow("too many entries") << Damage([](QByteArray& b) { poke<quint32>(b, Layout(b).count, 5000001); });
        QTest::newRow("count disagrees with blocks") << Damage([](QByteArray& b) { poke<quint32>(b, Layout(b).count, 102); });
        QTest::newRow("no blocks") << Damage([](QByteArray& b) { poke<quint32>(b, Layout(b).blockCount, 0); });
        QTest::newRow("too many blocks") << Damage([](QByteArray& b) { poke<quint32>(b, Layout(b).blockCount, 257); });
        QTest::newRow("block runs past the end") << Damage([](QByteArray& b) {
            poke<quint64>(b, Layout(b).table + 4, quint64(1) << 40);
        });
        QTest::newRow("end marker missing") << Damage([](QByteArray& b) { b.chop(4); });
        QTest::newRow("end marker wrong") << Damage([](QByteArray& b) { b[b.size() - 1] = b[b.size() - 1] ^ 1; });
        QTest::newRow("block sizes shifted") << Damage([](QByteArray& b) {
            const Layout l(b);
            poke<quint64>(b, l.table + 4, peek<quint64>(b, l.table + 4) + 2);
            poke<quint64>(b, l.table + 16, peek<quint64>(b, l.table + 16) - 2);
        });
        QTest::newRow("block with bytes left over") << Damage([](QByteArray& b) {
            const Layout l(b);
            const qsizetype data = l.table + 12 * peek<quint32>(b, l.blockCount);
            const quint64 first = peek<quint64>(b, l.table + 4);
            poke<quint64>(b, l.table + 4, first + 4);
            b.insert(data + qsizetype(first), QByteArray(4, 0));
        });
        QTest::newRow("entry string runs past its block") << Damage([](QByteArray& b) {
            const Layout l(b);
            const qsizetype data = l.table + 12 * peek<quint32>(b, l.blockCount);
            poke<quint32>(b, data, 0x30000000u);
        });
    }

    void refusesDamagedFiles()
    {
        QFETCH(Damage, damage);
        QVERIFY(CatalogSnapshot::save(kSource, kKey, sampleEntries(101)));
        QByteArray bytes = readSnapshot();
        QVERIFY(bytes.size() > 200);
        damage(bytes);
        writeSnapshot(bytes);
        QVector<CatalogEntry> out{CatalogEntry{}};
        QVERIFY(!CatalogSnapshot::load(kSource, kKey, &out));
        QCOMPARE(out.size(), 1); // left untouched
        CatalogSnapshot::remove(kSource);
    }

    void undamagedCopyStillLoads()
    {
        // Guards the damage table: rewriting the same bytes must still load.
        QVERIFY(CatalogSnapshot::save(kSource, kKey, sampleEntries(101)));
        writeSnapshot(readSnapshot());
        QVector<CatalogEntry> out;
        QVERIFY(CatalogSnapshot::load(kSource, kKey, &out));
        QCOMPARE(out.size(), 101);
        CatalogSnapshot::remove(kSource);
    }
};

QTEST_GUILESS_MAIN(CatalogSnapshotTests)
#include "catalog_snapshot_tests.moc"
