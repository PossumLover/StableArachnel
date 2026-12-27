#include <QtTest>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QProcess>
#include <QTcpServer>
#include <QTcpSocket>

#include "catalog_disk_cache.h"
#include "plugin_source_sync.h"
#include "crash_log.h"
#include "library_store.h"
#include "plugin_host.h"
#include "plugin_version.h"

namespace arachnel {
void logDiagnostic(const QString&) {}
}

using namespace arachnel::core;

// Plugins answer with string literals, whose characters live in the plugin's image.
// Reinstalling a plugin unloads it, and Sprout reinstalls every plugin after an app
// update; v0.2.12 then crashed saving library.json, because the library still held the
// plugin's name. Nothing the host keeps from a plugin may point into it.
class PluginBoundaryTests : public QObject
{
    Q_OBJECT
private slots:
    void officialPluginAutoUpdateDecision_data()
    {
        QTest::addColumn<QString>("catalog");
        QTest::addColumn<QString>("local");
        QTest::addColumn<bool>("loaded");
        QTest::addColumn<bool>("files");
        QTest::addColumn<bool>("appChanged");
        QTest::addColumn<bool>("update");
        QTest::newRow("not installed") << "1.0" << "" << false << false << true << false;
        QTest::newRow("same version") << "1.0" << "1.0" << true << true << false << false;
        QTest::newRow("newer in catalog") << "1.1" << "1.0" << true << true << false << true;
        QTest::newRow("newer locally") << "1.0" << "1.1" << true << true << false << false;
        QTest::newRow("app changed, same version") << "1.0" << "1.0" << true << true << true << true;
        QTest::newRow("app changed, newer locally") << "1.0" << "1.1" << true << true << true << false;
        QTest::newRow("files that never loaded") << "1.0" << "1.0" << false << true << false << true;
        QTest::newRow("never loaded, dev build newer") << "0.4.9" << "0.4.9.1" << false << true << false << false;
        QTest::newRow("loaded without files on disk") << "1.1" << "1.0" << true << false << false << true;
        QTest::newRow("catalog has no version") << "" << "1.0" << true << true << false << false;
        QTest::newRow("no version, app changed") << "" << "1.0" << true << true << true << true;
        QTest::newRow("local has no version") << "1.0" << "" << true << true << false << true;
        QTest::newRow("same version written differently") << "1.0.0" << "1.0" << true << true << false << false;
    }
    void officialPluginAutoUpdateDecision()
    {
        QFETCH(QString, catalog);
        QFETCH(QString, local);
        QFETCH(bool, loaded);
        QFETCH(bool, files);
        QFETCH(bool, appChanged);
        QFETCH(bool, update);
        QCOMPARE(officialPluginNeedsUpdate(catalog, local, loaded, files, appChanged), update);
    }
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(QStringLiteral("SproutTests"));
        QCoreApplication::setApplicationName(QStringLiteral("SproutPluginBoundaryTests"));
        // The host also reads %APPDATA%\Arachnel\plugins; keep a real install out of this.
        QVERIFY(m_appData.isValid());
        qputenv("APPDATA", QFile::encodeName(m_appData.path()));
        QCoreApplication::setApplicationVersion(QStringLiteral("2.0.0"));
    }

    void pluginDirectoryRejections_data()
    {
        QTest::addColumn<QByteArray>("manifestData");
        QTest::addColumn<bool>("invalidLibrary");
        QTest::addColumn<QString>("reason");
        QTest::newRow("invalid JSON") << QByteArray("{") << false << QString("is not valid JSON");
        QTest::newRow("not an object") << QByteArray("[]") << false << QString("must hold a JSON object");
        QTest::newRow("missing library field") << QByteArray(R"({"id":"fixture","apiVersion":4})")
            << false << QString("needs both \"id\" and \"library\"");
        QTest::newRow("default API") << QByteArray(R"({"id":"fixture","library":"fixture"})")
            << false << QString("plugin=1");
        QTest::newRow("API too new") << QByteArray(R"({"id":"fixture","library":"fixture","apiVersion":999})")
            << false << QString("plugin=999");
        QTest::newRow("declared entry size") << QByteArray(R"({"id":"fixture","library":"fixture","apiVersion":4,"abiToken":"api=4;entry=1"})")
            << false << QString("declares a CatalogEntry");
        QTest::newRow("app too old") << QByteArray(R"({"id":"fixture","library":"fixture","apiVersion":4,"minArachnel":"3.0.0"})")
            << false << QString("needs Sprout 3.0.0");
        QTest::newRow("app too new") << QByteArray(R"({"id":"fixture","library":"fixture","apiVersion":4,"maxArachnel":"1.0.0"})")
            << false << QString("only supports Sprout up to 1.0.0");
        QTest::newRow("library absent") << QByteArray(R"({"id":"fixture","library":"fixture","apiVersion":4})")
            << false << QString("has no fixture library");
        QTest::newRow("library cannot load") << QByteArray(R"({"id":"fixture","library":"fixture","apiVersion":4})")
            << true << QString("Could not load fixture:");
    }

    void pluginDirectoryRejections()
    {
        QFETCH(QByteArray, manifestData);
        QFETCH(bool, invalidLibrary);
        QFETCH(QString, reason);
        const QDir root(PluginHost::pluginSearchRoots().first());
        QVERIFY(QDir().mkpath(root.absolutePath()));
        QTemporaryDir fixture(root.filePath(QStringLiteral("fixture-XXXXXX")));
        QVERIFY(fixture.isValid());
        QFile manifest(QDir(fixture.path()).filePath(QStringLiteral("plugin.json")));
        QVERIFY(manifest.open(QIODevice::WriteOnly));
        QCOMPARE(manifest.write(manifestData), manifestData.size());
        manifest.close();
        if (invalidLibrary) {
            QString name = QFileInfo(QStringLiteral(BOUNDARY_TEST_PLUGIN)).fileName();
            name.replace(QStringLiteral("boundary_test_plugin"), QStringLiteral("fixture"));
            QFile library(QDir(fixture.path()).filePath(name));
            QVERIFY(library.open(QIODevice::WriteOnly));
            QCOMPARE(library.write("not a library"), 13);
        }
        PluginHost host;
        host.scan();
        QVERIFY(!host.hasPlugin(QStringLiteral("fixture")));
        if (reason.isEmpty())
            QVERIFY(host.lastLoadRejectReason().isEmpty());
        else
            QVERIFY2(host.lastLoadRejectReason().contains(reason), qPrintable(host.lastLoadRejectReason()));
    }

    void pluginDataOutlivesThePlugin()
    {
        const QString library = QStringLiteral(BOUNDARY_TEST_PLUGIN);
        const QString dir = PluginHost::pluginSearchRoots().value(0) + QStringLiteral("/boundary-test");
        QDir(dir).removeRecursively();
        QVERIFY(QDir().mkpath(dir));
        QVERIFY(QFile::copy(library, dir + QLatin1Char('/') + QFileInfo(library).fileName()));
        QFile manifest(dir + QStringLiteral("/plugin.json"));
        QVERIFY(manifest.open(QIODevice::WriteOnly));
        manifest.write(R"({"id":"boundary-test","name":"Boundary Test","library":"boundary_test_plugin","apiVersion":4,"version":" 7.0 "})");
        manifest.close();

        PluginHost host;
        qputenv("SPROUT_TEST_WRONG_OPTION_SIZE", "1");
        host.scan();
        qunsetenv("SPROUT_TEST_WRONG_OPTION_SIZE");
        QVERIFY(!host.hasPlugin(QStringLiteral("boundary-test")));
        QVERIFY(host.lastLoadRejectReason().contains(QStringLiteral("GameLaunchOption")));
        host.scan();
        QVERIFY2(host.hasPlugin(QStringLiteral("boundary-test")), qPrintable(host.lastLoadRejectReason()));
        ISourcePlugin* plugin = host.plugin(QStringLiteral("boundary-test"));
        QVERIFY(plugin);

        // What an install keeps: the source's name, its launch options and launch setup.
        const SourcePluginInfo info = host.pluginInfos().value(0);
        LibraryGame game;
        game.id = QStringLiteral("steam-480");
        game.title = QStringLiteral("Spacewar");
        game.sourceId = info.id;
        game.sourceName = info.name;
        game.launchOptions = plugin->launchOptions(game);
        const LaunchInfo launch = plugin->launchInfo(game);
        const std::optional<CatalogEntry> entry = plugin->entryById(game.id);
        QVERIFY(entry);
        const std::optional<QString> update = plugin->detectUpdate(game, *entry);
        const QVector<CatalogEntry> catalog = plugin->catalog();
        const InstallAnalysis analysis = plugin->analyzeFileNames({});
        OwnedDownloadProgress progress;
        const InstallResult result = plugin->startOwnedDownload(
            InstallContext{}, [&progress](const OwnedDownloadProgress& p) { progress = p; });

        LibraryStore store;
        store.setGames({game});

        // Hold the only slot while a batch arrives. Skipping a paused job and
        // cancelling another must leave the rest in submission order.
        host.setOwnedDownloadLimit(1);
        InstallContext blocker;
        blocker.jobId = QStringLiteral("paused-transfer");
        bool busy = false;
        host.runOwnedDownloadAsync(plugin, blocker, [&](const auto&) { busy = true; },
                                   [&](const auto&) { busy = false; });
        QTRY_VERIFY(busy);
        QSignalSpy queueChanges(&host, &PluginHost::ownedDownloadQueued);
        QStringList completedIds;
        for (int i = 0; i < 8; ++i) {
            InstallContext next;
            next.jobId = QString::number(i);
            host.runOwnedDownloadAsync(plugin, next, {}, [&, id = next.jobId](const auto&) {
                completedIds.append(id);
            });
        }
        QCOMPARE(queueChanges.size(), 8);
        host.setOwnedDownloadPaused(info.id, QStringLiteral("0"), true);
        host.cancelOwnedDownload(info.id, QStringLiteral("1"));
        QVERIFY(host.ownedDownloadPending(QStringLiteral("0")));
        QVERIFY(!host.ownedDownloadPending(QStringLiteral("1")));
        // A live limit increase opens a second slot without cancelling the first.
        host.setOwnedDownloadLimit(2);
        QVERIFY(host.ownedDownloadRunning(blocker.jobId));
        QTRY_COMPARE(completedIds.size(), 6);
        QCOMPARE(completedIds, QStringList({"2", "3", "4", "5", "6", "7"}));
        host.setOwnedDownloadPaused(info.id, QStringLiteral("0"), false);
        QTRY_COMPARE(completedIds.size(), 7);
        QCOMPARE(completedIds.last(), QStringLiteral("0"));
        host.cancelOwnedDownload(info.id, blocker.jobId);
        QTRY_VERIFY(!busy);
        host.setOwnedDownloadLimit(1);

        // A busy source cannot be unloaded. A quit requests stop without
        // publishing a cancellation as an install failure to the job store.
        InstallContext ctx;
        ctx.jobId = QStringLiteral("paused-transfer");
        bool started = false, completed = false;
        host.runOwnedDownloadAsync(plugin, ctx, [&](const auto&) { started = true; },
                                   [&](const auto&) { completed = true; });
        QTRY_VERIFY(started);
        InstallContext waiting;
        waiting.jobId = QStringLiteral("still-queued");
        host.runOwnedDownloadAsync(plugin, waiting, [&](const auto&) { completed = true; }, {});
        QVERIFY(!host.uninstallPlugin(info.id));
        QVERIFY(host.hasPlugin(info.id));
        host.requestOwnedDownloadStop();
        QTRY_VERIFY_WITH_TIMEOUT(!host.hasInFlightPluginWorkers(info.id), 3000);
        QVERIFY(!completed);
        host.shutdownPlugins();

        // The library save after a catalog refresh is what crashed.
        store.setGames(store.games());
        QCOMPARE(store.games().first().sourceName, QStringLiteral("Boundary Test Source"));
        QCOMPARE(store.games().first().launchOptions.first().title, QStringLiteral("DirectX 11"));
        QCOMPARE(info.id, QStringLiteral("boundary-test"));
        QCOMPARE(info.pluginVersion, QStringLiteral("7.0"));
        QCOMPARE(info.description, QStringLiteral("Answers with string literals"));
        QCOMPARE(info.capabilities,
                 QStringList({QStringLiteral("owns_download"), QStringLiteral("launch_options")}));
        QCOMPARE(launch.executable, QStringLiteral("/games/spacewar/spacewar.exe"));
        QCOMPARE(launch.arguments, QStringList{QStringLiteral("-windowed")});
        QCOMPARE(launch.wineDllOverrides, QStringLiteral("steam_api64=n,b"));
        QCOMPARE(launch.environmentExtras.value(QStringLiteral("SteamAppId")), QStringLiteral("480"));
        QCOMPARE(entry->title, QStringLiteral("Spacewar"));
        QCOMPARE(entry->magnetUris.first(),
                 QStringLiteral("magnet:?xt=urn:btih:ffffffffffffffffffffffffffffffffffffffff"));
        QCOMPARE(entry->addons.first().title, QStringLiteral("Soundtrack"));
        QCOMPARE(entry->addons.first().screenshotUrls.first(),
                 QStringLiteral("https://cdn.example/soundtrack-1.jpg"));
        QCOMPARE(catalog.first().genres, QStringLiteral("Action"));
        QCOMPARE(*update, QStringLiteral("build 42"));
        QCOMPARE(analysis.detail, QStringLiteral("Looks portable"));
        QCOMPARE(progress.status, QStringLiteral("downloading"));
        QCOMPARE(progress.detail, QStringLiteral("Downloading depots"));
        QCOMPARE(result.installPath, QStringLiteral("/games/spacewar"));

        const QJsonObject saved{{QStringLiteral("status"), progress.status},
                                {QStringLiteral("launch"), launch.executable},
                                {QStringLiteral("dll"), launch.wineDllOverrides},
                                {QStringLiteral("addon"), entry->addons.first().id},
                                {QStringLiteral("method"), analysis.methodId},
                                {QStringLiteral("error"), result.error},
                                {QStringLiteral("capabilities"), QJsonArray::fromStringList(info.capabilities)}};
        QVERIFY(QJsonDocument(saved).toJson().contains("steam-481"));
        QDir(dir).removeRecursively();
    }

    void installPackages();
    void catalogSync();

private:
    QTemporaryDir m_appData;
};

void PluginBoundaryTests::installPackages()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString archive = temp.filePath("fixture.arach");
    QFile invalid(archive);
    QVERIFY(invalid.open(QIODevice::WriteOnly));
    invalid.write("not a zip");
    invalid.close();
    PluginHost host;
    QSignalSpy changed(&host, &PluginHost::pluginsChanged);
    for (const QString& id : {QStringLiteral("../x"), QString()}) {
        QVERIFY(!host.uninstallPlugin(id));
        QCOMPARE(host.lastError(), "Invalid plugin id");
        QCOMPARE(changed.count(), 0);
    }
    QVERIFY(!host.installFromArach(archive));
    QCOMPARE(host.lastError(), "Invalid plugin file. Choose a plugin package (.arach)");
    QCOMPARE(changed.count(), 0);

    const QString library = QStringLiteral(BOUNDARY_TEST_PLUGIN);
    const QString filename = QFileInfo(library).fileName();
    QVERIFY(QDir().mkpath(temp.filePath("bundle/assets")));
    QVERIFY(QDir().mkpath(temp.filePath("bundle/empty")));
    QVERIFY(QFile::copy(library, temp.filePath("bundle/" + filename)));
    const QString target = PluginHost::pluginSearchRoots().first() + "/boundary-test";
    for (const QByteArray version : {QByteArray("2"), QByteArray("1"), QByteArray("3")}) {
        QFile manifest(temp.filePath("bundle/plugin.json"));
        QVERIFY(manifest.open(QIODevice::WriteOnly));
        const QByteArray json = R"({"id":"boundary-test","library":"boundary_test_plugin","apiVersion":4,"version":")"
                                + version + "\"}";
        manifest.write(json);
        manifest.close();
        QFile asset(temp.filePath("bundle/assets/version"));
        QVERIFY(asset.open(QIODevice::WriteOnly));
        asset.write(version);
        asset.close();
        QProcess zip;
        zip.setWorkingDirectory(temp.path());
        zip.start("cmake", {"-E", "tar", "cf", archive, "--format=zip", "bundle"});
        QVERIFY(zip.waitForFinished());
        QCOMPARE(zip.exitCode(), 0);
        QVERIFY2(host.installFromArach(archive), qPrintable(host.lastError()));
        QCOMPARE(host.pluginInfos().first().pluginVersion, QString::fromLatin1(version));
        QCOMPARE(changed.count(), 1);
        changed.clear();
        QVERIFY(QFile::exists(target + '/' + filename));
        // ODD: empty bundle directories disappear because staging copies only files.
        QVERIFY(!QFileInfo::exists(target + "/empty"));
        QFile installed(target + "/assets/version");
        QVERIFY(installed.open(QIODevice::ReadOnly));
        QCOMPARE(installed.readAll(), version);
        QFile installedManifest(target + "/plugin.json");
        QVERIFY(installedManifest.open(QIODevice::ReadOnly));
        QCOMPARE(installedManifest.readAll(), json);
        QVERIFY(!QFileInfo::exists(target + ".bak"));
        QVERIFY(!QFileInfo::exists(target + ".staging"));
    }
    QVERIFY(host.uninstallPlugin(" boundary-test "));
    QVERIFY(!QFileInfo::exists(target));
    QCOMPARE(changed.count(), 1);
    QVERIFY(!host.uninstallPlugin("boundary-test"));
    QCOMPARE(host.lastError(), "Plugin is not installed");
    // ODD: a missing plugin still emits pluginsChanged although nothing was removed.
    QCOMPARE(changed.count(), 2);
}

void PluginBoundaryTests::catalogSync()
{
    const QString id = "boundary-test";
    const QString dir = PluginHost::pluginSearchRoots().first() + '/' + id;
    QDir(dir).removeRecursively();
    QVERIFY(QDir().mkpath(dir));
    const QString library = QStringLiteral(BOUNDARY_TEST_PLUGIN);
    QVERIFY(QFile::copy(library, dir + '/' + QFileInfo(library).fileName()));
    QFile manifest(dir + "/plugin.json");
    QVERIFY(manifest.open(QIODevice::WriteOnly));
    manifest.write(R"({"id":"boundary-test","library":"boundary_test_plugin","apiVersion":4})");
    manifest.close();
    CatalogDiskCache::remove(id);
    qputenv("SPROUT_TEST_DESCRIPTOR", "{}");
    PluginHost host;
    host.scan();
    using Status = PluginSourceSyncResult::Status;
    const auto invalid = syncPluginCatalogSource(host, id, {});
    QCOMPARE(invalid.status, Status::Failed);
    QCOMPARE(invalid.error, "invalid catalog source descriptor");
    qputenv("ARACHNEL_DISABLE_PLUGIN_SOURCE", "1");
    const auto disabled = syncPluginCatalogSource(host, id, {});
    qunsetenv("ARACHNEL_DISABLE_PLUGIN_SOURCE");
    QCOMPARE(disabled.status, Status::Failed);
    QCOMPARE(disabled.error, "catalog source not available");

    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    const QByteArray descriptor = "{\"url\":\"http://127.0.0.1:" + QByteArray::number(server.serverPort())
                                  + "/\",\"rowsKeys\":[\"games\"],\"ttlSeconds\":";
    QByteArray body = R"({"games":[{"id":"old"},{"id":"first"}]})" + QByteArray(610000, ' ');
    QByteArray tag = "\"one\"";
    QList<QByteArray> requests;
    connect(&server, &QTcpServer::newConnection, this, [&] {
        auto* socket = server.nextPendingConnection();
        connect(socket, &QTcpSocket::readyRead, socket, [&, socket] {
            if (!socket->peek(socket->bytesAvailable()).contains("\r\n\r\n"))
                return;
            requests.append(socket->readAll().toLower());
            const bool unchanged = requests.last().contains("if-none-match: " + tag);
            const QByteArray payload = unchanged ? QByteArray() : body;
            socket->write(QByteArray("HTTP/1.1 ") + (unchanged ? "304 Not Modified" : "200 OK")
                          + "\r\nConnection: close\r\nETag: " + tag + "\r\nContent-Length: "
                          + QByteArray::number(payload.size()) + "\r\n\r\n" + payload);
            socket->disconnectFromHost();
        });
    });
    QList<QVector<CatalogEntry>> previews;
    const auto sync = [&](const QByteArray& key) {
        return syncPluginCatalogSource(host, id, key, false, [&](auto rows) { previews.append(rows); });
    };
    qputenv("SPROUT_TEST_DESCRIPTOR", descriptor + "3600}");
    auto first = sync({});
    QCOMPARE(first.status, Status::Loaded);
    QCOMPARE(first.entries.size(), 1);
    QCOMPARE(first.entries.first().id, "first");
    QCOMPARE(previews.size(), 1);
    QCOMPARE(previews.first().size(), 1);
    QCOMPARE(previews.first().first().id, "first");
    QCOMPARE(sync(first.payloadKey).status, Status::Unchanged);
    QCOMPARE(requests.size(), 1);
    QVERIFY(!requests.first().contains("if-none-match"));
    qputenv("SPROUT_TEST_DESCRIPTOR", descriptor + "0}");
    const auto revalidated = sync(first.payloadKey);
    QCOMPARE(revalidated.status, Status::Unchanged);
    QCOMPARE(revalidated.payloadKey, first.payloadKey);
    QVERIFY(revalidated.entries.isEmpty());
    QCOMPARE(requests.size(), 2);
    QVERIFY(requests.last().contains("if-none-match: \"one\""));
    tag = "\"two\"";
    body.replace("first", "next");
    const auto updated = sync(first.payloadKey);
    QCOMPARE(updated.status, Status::Loaded);
    QCOMPARE(updated.entries.size(), 1);
    QCOMPARE(updated.entries.first().id, "next");
    QVERIFY(updated.payloadKey != first.payloadKey);
    QCOMPARE(CatalogDiskCache::storedPayloadKey(id), updated.payloadKey);
    QFile raw(CatalogDiskCache::sidecarPath(id, ".src"));
    QVERIFY(raw.open(QIODevice::ReadOnly));
    QCOMPARE(raw.readAll(), body);
    raw.close();
    QCOMPARE(previews.size(), 1);
    // Normalizing again would reject this one-row feed.
    qputenv("SPROUT_TEST_DESCRIPTOR", descriptor + "3600,\"minRows\":2}");
    const auto snapshot = syncPluginCatalogSource(host, id, first.payloadKey, true);
    QCOMPARE(requests.size(), 4);
    QCOMPARE(snapshot.status, Status::Loaded);
    QCOMPARE(snapshot.payloadKey, updated.payloadKey);
    QCOMPARE(snapshot.entries.size(), 1);
    QCOMPARE(snapshot.entries.first().id, "next");

    qputenv("SPROUT_TEST_DESCRIPTOR", descriptor + "0,\"minRows\":2}");
    tag = "\"three\"";
    body.replace("next", "last");
    const auto shortFeed = sync(updated.payloadKey);
    QCOMPARE(shortFeed.status, Status::Failed);
    QCOMPARE(shortFeed.error, "catalog has too few rows (1)");
    QVERIFY(shortFeed.entries.isEmpty());

    qputenv("SPROUT_TEST_DESCRIPTOR", descriptor + "0}");
    const auto cached = sync({});
    QCOMPARE(cached.status, Status::Loaded);
    qint64 savedAt = 0;
    CatalogDiskCache::loadPayload(id, nullptr, nullptr, &savedAt);
    QVERIFY(savedAt > 0);
    QTRY_VERIFY(QDateTime::currentMSecsSinceEpoch() > savedAt);
    server.close();
    const auto offline = sync({});
    QCOMPARE(offline.status, Status::Loaded);
    QCOMPARE(offline.payloadKey, cached.payloadKey);
    QCOMPARE(offline.entries.size(), 1);
    QCOMPARE(offline.entries.first().id, "last");
    qint64 offlineSavedAt = 0;
    CatalogDiskCache::loadPayload(id, nullptr, nullptr, &offlineSavedAt);
    QCOMPARE(offlineSavedAt, savedAt);

    CatalogDiskCache::remove(id);
    const auto unavailable = sync({});
    QCOMPARE(unavailable.status, Status::Failed);
    QCOMPARE(unavailable.error, "Connection refused");
    qunsetenv("SPROUT_TEST_DESCRIPTOR");
    QVERIFY(host.uninstallPlugin(id));
    CatalogDiskCache::remove(id);
}

QTEST_GUILESS_MAIN(PluginBoundaryTests)
#include "plugin_boundary_tests.moc"
