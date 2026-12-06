#include <QtTest>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <QTemporaryDir>

#include "crash_log.h"
#include "library_store.h"
#include "plugin_host.h"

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

        // A busy source cannot be unloaded. A quit requests stop without
        // publishing a cancellation as an install failure to the job store.
        InstallContext ctx;
        ctx.jobId = QStringLiteral("paused-transfer");
        bool started = false, completed = false;
        host.runOwnedDownloadAsync(plugin, ctx, [&](const auto&) { started = true; },
                                   [&](const auto&) { completed = true; });
        QTRY_VERIFY(started);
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

private:
    QTemporaryDir m_appData;
};

QTEST_GUILESS_MAIN(PluginBoundaryTests)
#include "plugin_boundary_tests.moc"
