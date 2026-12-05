#include "install_marker.h"
#include "install_session_service.h"
#include "library_controller.h"
#include "settings_store.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

using namespace arachnel::core;

class CoreFlowTests : public QObject
{
    Q_OBJECT

private slots:
    void removeGameProtectsSharedPaths_data();
    void removeGameProtectsSharedPaths();
    void commitInstallRecordsSelectedAddons();
};

void CoreFlowTests::removeGameProtectsSharedPaths_data()
{
    QTest::addColumn<QString>("protectedPath");
    QTest::addColumn<QString>("otherInstallPath");

    QTest::newRow("contains another game") << QStringLiteral("manual-installs")
                                          << QStringLiteral("manual-installs/other-game");
    QTest::newRow("library root") << QStringLiteral("drive/library") << QString();
    QTest::newRow("downloads root") << QStringLiteral("drive/library/downloads") << QString();
    QTest::newRow("contains a library root") << QStringLiteral("drive") << QString();
}

void CoreFlowTests::removeGameProtectsSharedPaths()
{
    QFETCH(QString, protectedPath);
    QFETCH(QString, otherInstallPath);

    QTemporaryDir files;
    QVERIFY(files.isValid());
    const QDir root(files.path());
    SettingsStore settings;
    settings.storageLibraries()->setLibraries(
        {{QStringLiteral("test-library"), QStringLiteral("Test library"),
          root.filePath(QStringLiteral("drive/library")), true}});

    LibraryGame game;
    game.id = QStringLiteral("removed-game");
    game.title = QStringLiteral("Removed game");
    game.installPath = root.filePath(protectedPath);
    game.downloadPath = root.filePath(QStringLiteral("private-download"));
    const QString managedPath = settings.gameDirFor(settings.defaultLibraryId(), game.id);
    QVERIFY(root.mkpath(managedPath));
    QVERIFY(root.mkpath(game.downloadPath));

    LibraryStore store;
    store.upsertGame(game);
    QString keptFile = QDir(game.installPath).filePath(QStringLiteral("keep.dat"));
    if (!otherInstallPath.isEmpty()) {
        LibraryGame other;
        other.id = QStringLiteral("other-game");
        other.installPath = root.filePath(otherInstallPath);
        QVERIFY(root.mkpath(other.installPath));
        keptFile = QDir(other.installPath).filePath(QStringLiteral("keep.dat"));
        store.upsertGame(other);
    }
    QVERIFY(root.mkpath(game.installPath));
    {
        QFile file(keptFile);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write("keep"), 4);
    }

    LibraryController controller(nullptr, nullptr, &store, nullptr, &settings, nullptr, nullptr,
                                 {});
    controller.removeGame(game.id, true);

    QVERIFY(!store.gameById(game.id));
    if (!otherInstallPath.isEmpty())
        QVERIFY(store.gameById(QStringLiteral("other-game")));
    QVERIFY(QFileInfo::exists(keptFile));
    QVERIFY(!QFileInfo::exists(managedPath));
    QVERIFY(!QFileInfo::exists(game.downloadPath));
}

void CoreFlowTests::commitInstallRecordsSelectedAddons()
{
    QTemporaryDir install;
    QVERIFY(install.isValid());

    SettingsStore settings;
    LibraryStore store;
    InstallSessionService::Hooks hooks;
    hooks.findCatalogEntry = [](const QString&) -> const CatalogEntry* { return nullptr; };
    hooks.sourceNameForId = [](const QString&) { return QStringLiteral("Test source"); };
    hooks.findGameExecutable = [](const QString&, const QString&) { return QString(); };
    hooks.syncLibrary = []() {};
    hooks.recalculateLibraryUpdates = []() {};
    hooks.gameCommitted = [](const LibraryGame&) {};
    InstallSessionService service(&settings, &store, nullptr, nullptr, nullptr, nullptr,
                                  nullptr, nullptr, nullptr, std::move(hooks));

    CatalogComponent bundled;
    bundled.id = QStringLiteral("bundled");
    CatalogComponent separate;
    separate.id = QStringLiteral("separate");
    separate.downloadUrl = QStringLiteral("https://example.invalid/addon.zip");
    CatalogComponent unselected;
    unselected.id = QStringLiteral("unselected");
    CatalogEntry game;
    game.id = QStringLiteral("test-game");
    game.title = QStringLiteral("Test game");
    game.steamAppId = QStringLiteral("123");
    game.addons = {bundled, separate, unselected};

    service.beginInstallSession(game.id, {}, QStringLiteral("test-source"),
                                {bundled.id, separate.id});
    service.commitInstalledCatalogGame(game, QStringLiteral("test-source"), {}, {},
                                       install.path(), InstallKind::PortableArchive);

    const LibraryGame* installed = store.gameById(game.id);
    QVERIFY(installed);
    QCOMPARE(installed->installPath, install.path());
    QVERIFY(hasInstallMarker(install.path()));
    QCOMPARE(installed->components.size(), 2);
    QCOMPARE(installed->components.at(0).id, bundled.id);
    QVERIFY(installed->components.at(0).installed);
    QVERIFY(installed->components.at(0).enabled);
    QCOMPARE(installed->components.at(1).id, separate.id);
    QVERIFY(!installed->components.at(1).installed);
}

int main(int argc, char* argv[])
{
    QCoreApplication app(argc, argv);
    QStandardPaths::setTestModeEnabled(true);

    // Give each run its own AppDataLocation for the real stores' JSON files.
    const QString appData = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (appData.isEmpty()) {
        qCritical("Qt did not provide an application data path in test mode");
        return 1;
    }
    const QDir testDataRoot = QFileInfo(appData).absoluteDir();
    if (!QDir().mkpath(testDataRoot.absolutePath())) {
        qCritical() << "Could not create test data root:" << testDataRoot.absolutePath();
        return 1;
    }
    QTemporaryDir testData(testDataRoot.filePath(QStringLiteral("sprout-core-flow-XXXXXX")));
    if (!testData.isValid()) {
        qCritical() << "Could not create temporary application data directory:" << testData.errorString();
        return 1;
    }
    app.setApplicationName(QFileInfo(testData.path()).fileName());

    CoreFlowTests tests;
    return QTest::qExec(&tests, argc, argv);
}

#include "core_flow_tests.moc"
