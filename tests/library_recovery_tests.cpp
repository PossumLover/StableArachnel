#include "library_recovery.h"
#include "library_store.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>
#ifdef Q_OS_WIN
#include <windows.h>
#endif

using namespace arachnel::core;

namespace {

bool put(const QString& path, const QByteArray& bytes)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.flush();
}

QByteArray readBytes(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

LibraryGame game(const QString& id)
{
    LibraryGame result;
    result.id = id;
    return result;
}

struct Files {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("library.json"));
    const QString backup = path + QStringLiteral(".bak");

    QStringList archives() const
    {
        return QDir(dir.path()).entryList({QStringLiteral("library.json.corrupt-*")}, QDir::Files);
    }
};

} // namespace

class LibraryRecoveryTests : public QObject
{
    Q_OBJECT

private slots:
    void cleanup()
    {
        QVERIFY(!LibraryRecovery::instance().pending());
    }

    void migrateAndClearEosSecret()
    {
        Files files;
        const auto path = files.path + ".eos";
        QVERIFY(put(files.path, R"([{"id":"one","ucEosConfig":{"clientSecret":"legacy-value"}}])"));
        LibraryStore store(files.path);
        store.load();
        store.flush();
        QVERIFY(!readBytes(files.path).contains("legacy-value"));
        QVERIFY(!readBytes(files.backup).contains("legacy-value"));
        QVERIFY(!readBytes(path).isEmpty());
#ifdef Q_OS_WIN
        QVERIFY(!readBytes(path).contains("legacy-value"));
#else
        QVERIFY(!(QFile::permissions(path) & (QFile::ReadGroup | QFile::ReadOther)));
#endif
        LibraryStore reopened(files.path);
        reopened.load();
        QVERIFY(reopened.gameById("one"));
        auto entry = *reopened.gameById("one");
        QVERIFY(entry.ucEosConfig.clientSecret.isEmpty());
        QCOMPARE(reopened.eosConfig(entry).clientSecret, QStringLiteral("legacy-value"));
        reopened.setEosConfig(entry, {});
        reopened.flush();
        QVERIFY(!QFile::exists(path));
    }

    void firstRunAndPreviousGeneration()
    {
        Files files;
        QVERIFY(files.dir.isValid());
        LibraryStore store(files.path);
        store.load();
        QVERIFY(!LibraryRecovery::instance().pending());
        store.upsertGame(game(QStringLiteral("one")));
        store.flush();
        const auto first = readBytes(files.path);
        QCOMPARE(QJsonDocument::fromJson(first).array().size(), 1);
        store.upsertGame(game(QStringLiteral("two")));
        store.flush();
        QCOMPARE(readBytes(files.backup), first);
        const auto second = readBytes(files.path);
        QCOMPARE(QJsonDocument::fromJson(second).array().size(), 2);
        store.save();
        store.flush();
        QCOMPARE(readBytes(files.backup), first);
        store.setGames({});
        store.flush();
        QCOMPARE(readBytes(files.backup), second);
        LibraryStore reopened(files.path);
        reopened.load();
        QVERIFY(!LibraryRecovery::instance().pending());
        QVERIFY(reopened.games().isEmpty());
        reopened.upsertGame(game(QStringLiteral("three")));
        reopened.flush();
        const auto empty = QJsonDocument::fromJson(readBytes(files.backup));
        QVERIFY(empty.isArray() && empty.array().isEmpty());
    }

    void failedRotationKeepsPreviousSecret()
    {
        Files files;
        LibraryStore store(files.path);
        auto entry = game("one");
        entry.ucEosConfig.clientSecret = "first-secret";
        store.upsertGame(entry);
        store.flush();
        QVERIFY(QDir().mkdir(files.backup));
        QSignalSpy errors(&store, &LibraryStore::saveFailed);
        entry.ucEosConfig.clientSecret = "second-secret";
        store.upsertGame(entry);
        store.flush();
        QCOMPARE(errors.size(), 1);
        LibraryStore old(files.path);
        old.load();
        QVERIFY(old.gameById("one"));
        QCOMPARE(old.eosConfig(*old.gameById("one")).clientSecret, QStringLiteral("first-secret"));
        QVERIFY(QDir().rmdir(files.backup));
#ifdef Q_OS_WIN
        // Allow backup rotation but deny replacement of the primary file.
        const auto path = QDir::toNativeSeparators(files.path);
        HANDLE lock = CreateFileW(path.toStdWString().c_str(), GENERIC_READ, FILE_SHARE_READ,
                                  nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        QVERIFY(lock != INVALID_HANDLE_VALUE);
        store.flush();
        CloseHandle(lock);
        QVERIFY(QFile::exists(files.backup));
        old.load();
        QVERIFY(old.gameById("one"));
        QCOMPARE(old.eosConfig(*old.gameById("one")).clientSecret, QStringLiteral("first-secret"));
#endif
        store.flush();
        LibraryStore reopened(files.path);
        reopened.load();
        QVERIFY(reopened.gameById("one"));
        QCOMPARE(reopened.eosConfig(*reopened.gameById("one")).clientSecret, QStringLiteral("second-secret"));
        QVERIFY(!readBytes(files.path).contains("second-secret"));
        QVERIFY(!readBytes(files.backup).contains("first-secret"));
        QVERIFY(put(files.path, "broken"));
        reopened.load();
        LibraryRecovery::instance().restore();
        QVERIFY(reopened.gameById("one"));
        QCOMPARE(reopened.eosConfig(*reopened.gameById("one")).clientSecret, QStringLiteral("first-secret"));
    }

    void removedGameSecretFollowsBackup()
    {
        Files files;
        LibraryStore store(files.path);
        auto entry = game("one");
        entry.ucEosConfig.clientSecret = "saved-secret";
        store.upsertGame(entry);
        store.flush();
        store.removeGame(entry.id);
        store.flush();
        QVERIFY(put(files.path, "broken"));
        store.load();
        LibraryRecovery::instance().restore();
        QVERIFY(store.gameById(entry.id));
        QCOMPARE(store.eosConfig(*store.gameById(entry.id)).clientSecret, QStringLiteral("saved-secret"));
        store.removeGame(entry.id);
        store.flush();
        store.upsertGame(game("two"));
        store.flush();
        QVERIFY(!QFile::exists(files.path + ".eos"));
    }

    void missingSecretWarnsOnLoad()
    {
        Files files;
        QVERIFY(put(files.path, R"([{"id":"one","ucEosConfig":{"hasClientSecret":true}}])"));
        LibraryStore store(files.path);
        QSignalSpy errors(&store, &LibraryStore::saveFailed);
        store.load();
        QCOMPARE(errors.size(), 1);
        QVERIFY(store.gameById("one"));
        QVERIFY(store.eosConfig(*store.gameById("one")).clientSecret.isEmpty());
    }

    void presenceOverrideSurvivesReload()
    {
        Files files;
        LibraryStore store(files.path);
        auto entry = game("one");
        entry.steamAppId = "3124540";
        QVERIFY(store.eosConfig(entry).noPresence);
        store.setEosConfig(entry, {});
        store.flush();
        store.load();
        QVERIFY(store.gameById(entry.id));
        QVERIFY(!store.eosConfig(*store.gameById(entry.id)).noPresence);
    }

    void eosBuiltInOverrideAndSteamAccountsSurviveReload()
    {
        Files files;
        LibraryStore store(files.path);
        auto entry = game("one");
        entry.steamAppId = "251570";
        QVERIFY(store.eosConfig(entry).steamAccounts);
        UcEosConfig config;
        config.productId = "prod";
        config.sandboxId = "sand";
        config.deploymentId = "dep";
        config.clientId = "client";
        config.clientSecret = "saved-secret";
        config.useCustomApp = false;
        config.anonAuth = true;
        store.setEosConfig(entry, config);
        store.flush();
        store.load();
        const auto* loaded = store.gameById(entry.id);
        QVERIFY(loaded);
        const auto persisted = store.eosConfig(*loaded);
        QVERIFY(!persisted.steamAccounts);
        QVERIFY(persisted.disableSteamAccounts);
        QVERIFY(persisted.anonAuth);
        QVERIFY(persisted.useCustomApp.has_value() && !*persisted.useCustomApp);
        QCOMPARE(persisted.clientSecret, QStringLiteral("saved-secret"));
        QVERIFY(ucEosConfigComplete(persisted));
        QVERIFY(!ucEosUsesCustomApp(persisted));

        auto enabled = persisted;
        enabled.useCustomApp = true;
        enabled.steamAccounts = true;
        store.setEosConfig(*loaded, enabled);
        store.flush();
        store.load();
        const auto updated = store.eosConfig(*store.gameById(entry.id));
        QVERIFY(updated.steamAccounts);
        QVERIFY(!updated.disableSteamAccounts);
        QVERIFY(ucEosUsesCustomApp(updated));
    }

    void damagedPrimary_data()
    {
        QTest::addColumn<QByteArray>("damage");
        QTest::newRow("zero bytes") << QByteArray("");
        QTest::newRow("whitespace") << QByteArray(" \n\t");
        QTest::newRow("truncated") << QByteArray("[{\"id\":");
        QTest::newRow("wrong root") << QByteArray("{}");
        QTest::newRow("partial array") << QByteArray(R"([{"id":"a"},null])");
        QTest::newRow("missing id") << QByteArray(R"([{"title":"orphan"}])");
        QTest::newRow("blank id") << QByteArray(R"([{"id":"  "}])");
        QTest::newRow("duplicate id") << QByteArray(R"([{"id":"a"},{"id":"a"}])");
        QTest::newRow("bad field") << QByteArray(R"([{"id":"a","installPath":42}])");
        QTest::newRow("bad child") << QByteArray(R"([{"id":"a","components":[false]}])");
        QTest::newRow("bad time") << QByteArray(R"([{"id":"a","playtimeMs":"12"}])");
    }

    void damagedPrimary()
    {
        QFETCH(QByteArray, damage);
        Files files;
        QVERIFY(files.dir.isValid());
        const QByteArray good = R"([{"id":"old","playtimeMs":123,"components":[{"id":"addon"}]},{"id":"b"}])";
        QVERIFY(put(files.path, damage));
        QVERIFY(put(files.backup, good));
        auto& recovery = LibraryRecovery::instance();
        {
            LibraryStore store(files.path);
            store.load();
            QVERIFY(recovery.pending());
            QCOMPARE(recovery.backupCount(), 2);
            QVERIFY(recovery.backupDate().isValid());
            store.upsertGame(game(QStringLiteral("scan")));
            store.setGames({});
            store.save();
            store.flush();
            QVERIFY(store.games().isEmpty());
        }
        QVERIFY(!recovery.pending());
        QVERIFY(QFile::exists(files.path));
        QCOMPARE(readBytes(files.path), damage);
        QCOMPARE(readBytes(files.backup), good);
        LibraryStore reopened(files.path);
        reopened.load();
        QSignalSpy recovered(&recovery, &LibraryRecovery::recovered);
        recovery.restore();
        QCOMPARE(recovered.size(), 1);
        QVERIFY(!recovery.pending());
        QCOMPARE(readBytes(files.path), good);
        QCOMPARE(readBytes(files.backup), good);
        QCOMPARE(files.archives().size(), 1);
        QCOMPARE(readBytes(files.dir.filePath(files.archives().first())), damage);
        const auto* restored = reopened.gameById(QStringLiteral("old"));
        QVERIFY(restored);
        QCOMPARE(restored->playtimeMs, 123);
        QCOMPARE(restored->components.size(), 1);
        QVERIFY(restored->components.first().enabled);
        reopened.removeGame(QStringLiteral("old"));
        reopened.flush();
        QCOMPARE(QJsonDocument::fromJson(readBytes(files.path)).array().size(), 1);
        QCOMPARE(readBytes(files.backup), good);
    }

    void noUsableBackupRequiresExplicitReset()
    {
        Files files;
        QVERIFY(files.dir.isValid());
        QVERIFY(put(files.path, "broken"));
        QVERIFY(put(files.backup, "[{}]"));
        LibraryStore store(files.path);
        store.load();
        auto& recovery = LibraryRecovery::instance();
        QCOMPARE(recovery.backupCount(), -1);
        recovery.restore();
        QVERIFY(recovery.pending());
        QCOMPARE(readBytes(files.path), "broken");
        recovery.startEmpty();
        QVERIFY(!recovery.pending());
        const auto reset = QJsonDocument::fromJson(readBytes(files.path));
        QVERIFY(reset.isArray() && reset.array().isEmpty());
        QCOMPARE(files.archives().size(), 1);
        QCOMPARE(readBytes(files.dir.filePath(files.archives().first())), "broken");
        QCOMPARE(readBytes(files.backup), "[{}]");
    }

    void missingPrimaryAndChangedBackup()
    {
        Files files;
        QVERIFY(files.dir.isValid());
        QVERIFY(put(files.backup, "[]"));
        LibraryStore store(files.path);
        store.load();
        auto& recovery = LibraryRecovery::instance();
        QVERIFY(recovery.pending());
        QCOMPARE(recovery.backupCount(), 0);
        QVERIFY(put(files.backup, R"([{"id":"changed"}])"));
        recovery.restore();
        QVERIFY(recovery.pending());
        QVERIFY(!QFile::exists(files.path));
        QCOMPARE(recovery.backupCount(), 1);
        QVERIFY(!recovery.error().isEmpty());
        recovery.restore();
        QVERIFY(store.gameById(QStringLiteral("changed")));
        QVERIFY(!recovery.pending());
        QVERIFY(files.archives().isEmpty());
    }

    void unverifiedArchiveBlocksReplacement()
    {
        Files files;
        QVERIFY(files.dir.isValid());
        QVERIFY(put(files.path, "damaged original"));
        QVERIFY(put(files.backup, "[]"));
        LibraryStore store(files.path);
        store.load();
        QCOMPARE(files.archives().size(), 1);
        const auto archive = files.dir.filePath(files.archives().first());
        QVERIFY(put(archive, "different contents"));
        auto& recovery = LibraryRecovery::instance();
        recovery.restore();
        QVERIFY(recovery.pending());
        QVERIFY(!recovery.error().isEmpty());
        recovery.startEmpty();
        QVERIFY(recovery.pending());
        QCOMPARE(readBytes(files.path), "damaged original");
        QCOMPARE(readBytes(archive), "different contents");
        QCOMPARE(readBytes(files.backup), "[]");
    }

    void invalidUpdateDoesNotRotate()
    {
        Files files;
        QVERIFY(files.dir.isValid());
        QVERIFY(put(files.path, "[]"));
        QVERIFY(put(files.backup, R"([{"id":"previous"}])"));
        LibraryStore store(files.path);
        store.load();
        store.setGames({LibraryGame{}});
        QSignalSpy failure(&store, &LibraryStore::saveFailed);
        store.flush();
        QCOMPARE(failure.size(), 1);
        QCOMPARE(readBytes(files.path), "[]");
        QCOMPARE(readBytes(files.backup), R"([{"id":"previous"}])");
    }

    void inaccessiblePrimaryThenManualRepair()
    {
        Files files;
        QVERIFY(files.dir.isValid());
        QVERIFY(QDir().mkdir(files.path));
        QVERIFY(put(files.backup, "[]"));
        LibraryStore store(files.path);
        store.load();
        auto& recovery = LibraryRecovery::instance();
        recovery.restore();
        QVERIFY(recovery.pending());
        QVERIFY(!recovery.error().isEmpty());
        QVERIFY(QDir().rmdir(files.path));
        const QByteArray repaired = R"([{"id":"repaired"}])";
        QVERIFY(put(files.path, repaired));
        recovery.startEmpty();
        QVERIFY(recovery.pending());
        QCOMPARE(readBytes(files.path), repaired);
        recovery.retry();
        QVERIFY(!recovery.pending());
        QVERIFY(store.gameById(QStringLiteral("repaired")));
    }

    void damageBetweenLoadAndFlush()
    {
        Files files;
        QVERIFY(files.dir.isValid());
        QVERIFY(put(files.path, R"([{"id":"current"}])"));
        QVERIFY(put(files.backup, R"([{"id":"older"}])"));
        {
            LibraryStore store(files.path);
            store.load();
            store.setGames({});
            QVERIFY(put(files.path, "  "));
            QSignalSpy failure(&store, &LibraryStore::saveFailed);
            store.flush();
            QCOMPARE(failure.size(), 1);
        }
        QCOMPARE(readBytes(files.path), "  ");
        QCOMPARE(readBytes(files.backup), R"([{"id":"older"}])");
    }

    void rotationFailureRetainsDirtyChanges()
    {
        Files files;
        QVERIFY(files.dir.isValid());
        QVERIFY(put(files.path, "[]"));
        QVERIFY(QDir().mkdir(files.backup));
        LibraryStore store(files.path);
        store.load();
        store.upsertGame(game(QStringLiteral("next")));
        QSignalSpy failure(&store, &LibraryStore::saveFailed);
        store.flush();
        QCOMPARE(failure.size(), 1);
        QCOMPARE(readBytes(files.path), "[]");
        QVERIFY(QDir().rmdir(files.backup));
        store.flush();
        QCOMPARE(readBytes(files.backup), "[]");
        QCOMPARE(QJsonDocument::fromJson(readBytes(files.path)).array().size(), 1);
    }

    void clearSuppressesQueuedAndShutdownWrites()
    {
        Files files;
        QVERIFY(files.dir.isValid());
        {
            LibraryStore store(files.path);
            store.upsertGame(game(QStringLiteral("queued")));
            store.stopForDataClear();
            store.save();
            store.flush();
        }
        QVERIFY(!QFile::exists(files.path));
        QVERIFY(!QFile::exists(files.backup));
    }
};

QTEST_GUILESS_MAIN(LibraryRecoveryTests)
#include "library_recovery_tests.moc"
