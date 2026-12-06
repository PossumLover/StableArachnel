#include "install_marker.h"
#include "install_session_service.h"
#include "library_controller.h"
#include "settings_store.h"
#include "vr_service.h"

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
    void detectVrGameMetadata();
    void detectVrGameFiles_data();
    void detectVrGameFiles();
    void removeGameProtectsSharedPaths_data();
    void removeGameProtectsSharedPaths();
    void commitInstallRecordsSelectedAddons();
    void commitInstallRefreshesExistingGame_data();
    void commitInstallRefreshesExistingGame();
};

void CoreFlowTests::detectVrGameMetadata()
{
    const auto detect = [](const QString& genres, const QString& title,
                           const QVector<GameLaunchOption>& options, const QString& exe = {},
                           const QString& selected = {}, const QStringList& args = {}) {
        return detectVrGame({}, exe, genres, title, options, selected, args);
    };
    QCOMPARE(detect({}, "Game VR", {}).vrMode, VrMode::NotVr);
    const auto explicitLaunch = detect({}, {}, {}, {}, {}, {" /VRMODE=foo "});
    // Asking for VR at launch gives the game a VR mode and a runtime.
    QCOMPARE(explicitLaunch.vrMode, VrMode::VrOptional);
    QCOMPARE(explicitLaunch.runtime, VrRuntimeKind::OpenVR);
    QVERIFY(explicitLaunch.isCurrentLaunchVr);
    QCOMPARE(explicitLaunch.suggestedArgs, QStringList{"-vr"});
    // A lowercase "vr" ending is part of a word, not a VR build.
    const auto dvr = detect({}, {}, {}, "Dvr.exe");
    QVERIFY(!dvr.isCurrentLaunchVr);
    QCOMPARE(dvr.vrMode, VrMode::NotVr);
    const auto vrBuild = detect({}, {}, {}, "GameVR.exe");
    QVERIFY(vrBuild.isCurrentLaunchVr);
    QCOMPARE(vrBuild.vrMode, VrMode::VrOptional);
    QVERIFY(detect({}, {}, {}, "Game_vr.exe").isCurrentLaunchVr);

    GameLaunchOption desktop;
    desktop.id = "desktop";
    GameLaunchOption vr = desktop;
    vr.id = "vr";
    vr.executable = "game_vr.exe";
    QCOMPARE(detect({}, {}, {desktop, vr}).vrMode, VrMode::VrOptional);
    const auto only = detect("VR-only", {}, {desktop, vr}, "game.exe", "vr");
    QCOMPARE(only.vrMode, VrMode::VrOnly);
    QVERIFY(!only.isCurrentLaunchVr);
    QVERIFY(detect("VR-only", {}, {desktop, vr}, "game.exe", "missing").isCurrentLaunchVr);
    QVERIFY(detect("VR-only", {}, {}, "game.exe").isCurrentLaunchVr);
    QVERIFY(detect("Virtual Reality", {}, {}).isCurrentLaunchVr);
    QCOMPARE(detect("VR supported", {}, {}).vrMode, VrMode::VrOptional);
    vr.type = "VR";
    QVERIFY(detect({}, {}, {desktop, vr}, "game.exe", "vr").isCurrentLaunchVr);
}

void CoreFlowTests::detectVrGameFiles_data()
{
    QTest::addColumn<QStringList>("files");
    QTest::addColumn<VrMode>("mode");
    QTest::addColumn<VrRuntimeKind>("runtime");
    QTest::addColumn<QString>("library");
    QTest::addColumn<bool>("hasLibraries");
    QTest::addColumn<QStringList>("args");
    // Every row launches with -vr, so even a game with no VR files gets a VR mode;
    // what this row checks is that neither file is picked up.
    QTest::newRow("ignored paths") << QStringList{"Saved/GameVR.exe", "a/b/c/d/e/f/g/openxr.dll"}
        << VrMode::VrOptional << VrRuntimeKind::OpenVR << QString() << false << QStringList{"-vr"};
    QTest::newRow("both executables") << QStringList{"Game.exe", "GameVR.exe"}
        << VrMode::VrOptional << VrRuntimeKind::OpenVR << QString() << false << QStringList{"-vr"};
    QTest::newRow("unadvertised OpenVR") << QStringList{"openvr_api.dll"}
        << VrMode::VrOptional << VrRuntimeKind::OpenVR << QString("openvr_api.dll") << true << QStringList{"-vr"};
    QTest::newRow("OpenXR wins over OpenVR") << QStringList{"openvr_api.dll", "OpenXR_Loader.dll"}
        << VrMode::VrOptional << VrRuntimeKind::OpenXR << QString("OpenXR_Loader.dll") << true << QStringList{"-vr"};
    QTest::newRow("Oculus directory") << QStringList{"OculusVR/placeholder"}
        << VrMode::VrOptional << VrRuntimeKind::Oculus << QString() << true << QStringList{"-vr"};
    QTest::newRow("Unity subsystem") << QStringList{"UnityEngine.XRModule.dll"}
        << VrMode::VrOptional << VrRuntimeKind::OpenVR << QString() << true << QStringList{"-vrmode", "openvr"};
    QTest::newRow("Unreal wins suggested args") << QStringList{"Engine/Binaries/placeholder", "Game_Data/placeholder", "GameVR.exe"}
        << VrMode::VrOnly << VrRuntimeKind::OpenVR << QString() << false << QStringList{"-vr"};
}

void CoreFlowTests::detectVrGameFiles()
{
    QFETCH(QStringList, files);
    QFETCH(VrMode, mode);
    QFETCH(VrRuntimeKind, runtime);
    QFETCH(QString, library);
    QFETCH(bool, hasLibraries);
    QFETCH(QStringList, args);
    QTemporaryDir install;
    QVERIFY(install.isValid());
    const QDir root(install.path());
    for (const QString& name : files) {
        QFile file(root.filePath(name));
        QVERIFY(QDir().mkpath(QFileInfo(file).absolutePath()));
        QVERIFY(file.open(QIODevice::WriteOnly));
    }
    const auto detection = detectVrGame(install.path(), {}, {}, {}, {}, {}, {"-vr"});
    QCOMPARE(detection.vrMode, mode);
    QCOMPARE(detection.runtime, runtime);
    QCOMPARE(detection.detectedLibrary, library);
    QCOMPARE(detection.hasVrLibraries, hasLibraries);
    QCOMPARE(detection.suggestedArgs, args);
}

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

    LibraryGame previous;
    previous.id = game.id;
    previous.components = {
        {unselected.id, QStringLiteral("Previously installed"), {}, true, false},
        {QStringLiteral("removed"), {}, {}, true, true},
        {QStringLiteral("pending"), QStringLiteral("Pending title"), {}, false, false}
    };
    store.upsertGame(previous);
    service.beginInstallSession(game.id, {}, QStringLiteral("test-source"),
                                {bundled.id, separate.id, QStringLiteral("pending"),
                                 QStringLiteral("new-unknown")});
    service.commitInstalledCatalogGame(game, QStringLiteral("test-source"), {}, {},
                                       install.path(), InstallKind::PortableArchive);

    const LibraryGame* installed = store.gameById(game.id);
    QVERIFY(installed);
    QCOMPARE(installed->installPath, install.path());
    QVERIFY(hasInstallMarker(install.path()));
    QCOMPARE(installed->components.size(), 5);
    QCOMPARE(installed->components.at(0).id, bundled.id);
    QVERIFY(installed->components.at(0).installed);
    QVERIFY(installed->components.at(0).enabled);
    QCOMPARE(installed->components.at(1).id, separate.id);
    QVERIFY(!installed->components.at(1).installed);
    QCOMPARE(installed->components.at(2).id, unselected.id);
    QVERIFY(installed->components.at(2).installed);
    QVERIFY(!installed->components.at(2).enabled);
    QCOMPARE(installed->components.at(3).title, QStringLiteral("Pending title"));
    QVERIFY(installed->components.at(3).installed);
    QVERIFY(!installed->components.at(3).enabled);
    QCOMPARE(installed->components.at(4).id, QStringLiteral("new-unknown"));
    QVERIFY(installed->components.at(4).installed);
    QVERIFY(installed->components.at(4).enabled);
}

void CoreFlowTests::commitInstallRefreshesExistingGame_data()
{
    QTest::addColumn<QString>("previousInstall");
    QTest::addColumn<QString>("overridePath");
    QTest::addColumn<QString>("installPath");
    QTest::addColumn<QString>("savePath");
    QTest::addColumn<QString>("discovered");
    QTest::addColumn<QString>("expectedOverride");
    QTest::addColumn<bool>("lookup");
    QTest::newRow("missing override is found again")
        << QString("game") << QString("game/missing.exe") << QString("game") << QString("game")
        << QString("game/found.exe") << QString("game/found.exe") << true;
    QTest::newRow("changed install reprobes override")
        << QString("old") << QString("game/missing.exe") << QString("game") << QString("outside.zip")
        << QString("game/found.exe") << QString("game/found.exe") << true;
    QTest::newRow("sibling is outside; excluded fallback")
        << QString("game") << QString("game-other/game.exe") << QString("game") << QString()
        << QString("game/unins000.exe") << QString() << true;
    QTest::newRow("no new install path")
        << QString("game") << QString("old/keep.exe") << QString() << QString("outside.zip")
        << QString() << QString("old/keep.exe") << false;
}

void CoreFlowTests::commitInstallRefreshesExistingGame()
{
    QFETCH(QString, previousInstall);
    QFETCH(QString, overridePath);
    QFETCH(QString, installPath);
    QFETCH(QString, savePath);
    QFETCH(QString, discovered);
    QFETCH(QString, expectedOverride);
    QFETCH(bool, lookup);
    QTemporaryDir files;
    QVERIFY(files.isValid());
    const QDir root(files.path());
    const auto path = [&](const QString& name) { return name.isEmpty() ? QString() : root.filePath(name); };
    QVERIFY(root.mkpath(QStringLiteral("game")));
    QFile outside(path(QStringLiteral("outside.zip")));
    QVERIFY(outside.open(QIODevice::WriteOnly));
    outside.close();

    SettingsStore settings;
    settings.storageLibraries()->setLibraries(
        {{QStringLiteral("test-library"), QStringLiteral("Test library"), path("library"), true}});
    LibraryStore store;
    LibraryGame previous;
    previous.id = QStringLiteral("existing");
    previous.installPath = path(previousInstall);
    previous.executableOverride = path(overridePath);
    previous.version = QStringLiteral("3.0");
    previous.uploadDate = QStringLiteral("2025-01-01");
    previous.hasUpdate = true;
    store.upsertGame(previous);

    CatalogEntry hint;
    hint.id = previous.id;
    hint.title = QStringLiteral("Hint title");
    hint.version = QStringLiteral("2.0");
    hint.uploadDate = QStringLiteral("2026-01-01");
    hint.magnetUris = {QStringLiteral("magnet:?fixture")};
    CatalogEntry fresh = hint;
    fresh.title = QStringLiteral("Fresh title");
    fresh.version = QStringLiteral("1.0");
    fresh.uploadDate = QStringLiteral("2024-01-01");
    fresh.magnetUris.clear();

    QStringList calls;
    InstallSessionService::Hooks hooks;
    hooks.findCatalogEntry = [&](const QString&) { return &fresh; };
    hooks.sourceNameForId = [](const QString&) { return QStringLiteral("Test source"); };
    hooks.findGameExecutable = [&](const QString&, const QString&) {
        calls.append(QStringLiteral("find executable"));
        return path(discovered);
    };
    hooks.metadataSteamAppIdForTitle = [&](const QString& title) {
        calls.append(title);
        return QStringLiteral("42");
    };
    hooks.syncLibrary = [&] {
        calls.append(QStringLiteral("sync"));
        const auto* saved = store.gameById(previous.id);
        QVERIFY(saved);
        QCOMPARE(saved->title, fresh.title);
        QVERIFY(hasInstallMarker(saved->installPath));
    };
    hooks.recalculateLibraryUpdates = [&] { calls.append(QStringLiteral("updates")); };
    hooks.gameCommitted = [&](const LibraryGame&) { calls.append(QStringLiteral("committed")); };
    InstallSessionService service(&settings, &store, nullptr, nullptr, nullptr, nullptr,
                                  nullptr, nullptr, nullptr, std::move(hooks));
    service.commitInstalledCatalogGame(hint, QStringLiteral("source"), path(savePath), {},
                                       path(installPath), InstallKind::PortableArchive);

    const LibraryGame* saved = store.gameById(previous.id);
    QVERIFY(saved);
    QCOMPARE(saved->installPath, path(installPath.isEmpty() ? previousInstall : installPath));
    QCOMPARE(saved->executableOverride, path(expectedOverride));
    QCOMPARE(saved->downloadPath, savePath == QStringLiteral("game") ? path(savePath) : QString());
    QCOMPARE(saved->libraryId, settings.defaultLibraryId());
    QCOMPARE(saved->version, previous.version);
    QCOMPARE(saved->uploadDate, hint.uploadDate);
    QCOMPARE(saved->magnetUri, hint.magnetUris.first());
    QCOMPARE(saved->steamAppId, QStringLiteral("42"));
    QVERIFY(!saved->hasUpdate);
    QVERIFY(outside.exists());
    QStringList expectedCalls{fresh.title, QStringLiteral("sync"), QStringLiteral("updates"),
                              QStringLiteral("committed")};
    if (lookup)
        expectedCalls.prepend(QStringLiteral("find executable"));
    QCOMPARE(calls, expectedCalls);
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
