#include "catalog_controller.h"
#include "catalog_cover_coordinator.h"
#include "achievement_service.h"
#include "catalog_disk_cache.h"
#include "catalog_feed_loader.h"
#include "hydra_library_directory.h"
#include "catalog_genre_normalize.h"
#include "catalog_model.h"
#include "catalog_snapshot.h"
#include "core_controller.h"
#include "library_facade.h"
#include "install_facade.h"
#include "catalog_facade.h"
#include "cli_install.h"
#include "cli_launch.h"
#include "torbox_cache_service.h"
#include "install_heuristics.h"
#include "install_marker.h"
#include "install_session_service.h"
#include "job_orchestrator.h"
#include "launch_controller.h"
#include "launch_resolver.h"
#include "library_controller.h"
#include "plugin_catalog_json.h"
#include "plugin_host.h"
#include "proton_manager.h"
#include "settings_store.h"
#include "source_plugin_model.h"
#include "vr_service.h"
#include "wine_error_probe.h"
#include "trailer_cache.h"

#include <optional>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QtTest>
#include <limits>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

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
    void removeGameAfterForcedLibraryRemoval_data();
    void removeGameAfterForcedLibraryRemoval();
    void rescanInstallIdentity_data();
    void rescanInstallIdentity();
    void rescanInstallVersion_data();
    void rescanInstallVersion();
    void installCleanupWithLibraryAlias_data();
    void installCleanupWithLibraryAlias();
    void relatedProcessMatching_data();
    void relatedProcessMatching();
    void commitInstallRecordsSelectedAddons();
    void commitInstallRefreshesExistingGame_data();
    void commitInstallRefreshesExistingGame();
    void excludedExecutables_data();
    void excludedExecutables();
    void gameExecutableScoring_data();
    void gameExecutableScoring();
    void gameExecutableEntryLimit();
    void splitLaunchArguments_data();
    void splitLaunchArguments();
    void resolveNativeLaunch();
    void resolveProtonLaunch();
#ifdef Q_OS_WIN
    void steamShimBypassesWrapper();
#endif
    void refuseDifferentGameWhileRunning();
    void launchLogTextBeforeLaunch();
    void launchLogTextWithCapture();
    void launchLogTextWithGameDiagnostics();
    void normaliseExecutableOverride_data();
    void normaliseExecutableOverride();
    void detailsUseStoredLaunchOption_data();
    void detailsUseStoredLaunchOption();
    void detailsUsePluginLaunchOption_data();
    void detailsUsePluginLaunchOption();
    void detailsUseMarkerLaunchOption_data();
    void detailsUseMarkerLaunchOption();
    void detailsEnrichMedia();
    void detailsCountCatalogAddons_data();
    void detailsCountCatalogAddons();
    void detailsReportInstallState_data();
    void detailsReportInstallState();
    void detailsWithOptionalServicesAbsent();
    void clearRunning_data();
    void clearRunning();
    void pollRunningGame();
    void downloadCompletion();
    void cancelledInstallDoesNotCommit();
    void artifactInstall_data();
    void artifactInstall();
    void pluginProgress_data();
    void pluginProgress();
    void retryInstall_data();
    void retryInstall();
    void restartOwnedDownload_data();
    void restartOwnedDownload();
    void resolveEntryFillsGaps();
    void reconcileJobs();
    void ownedCompletionWithoutCatalog_data();
    void ownedCompletionWithoutCatalog();
    void completionUsesJobMarkers_data();
    void completionUsesJobMarkers();
    void mergedCatalogPublication_data();
    void mergedCatalogPublication();
    void catalogSourceDiskLoad_data();
    void catalogSourceDiskLoad();
    void steamidraDlcLookupSettles_data();
    void steamidraDlcLookupSettles();
    void cachedAddonSelection();
    void missingInstallLink();
    void reusedInstallJob_data();
    void reusedInstallJob();
    void ownedInstallGuards();
    void cliLaunchUsesLibraryStore();
    void cliInstallUsesActiveJob();
    void facadeServiceSignals();
    void catalogSourceResults();
    void facadeHooks();
    void moveJobResult_data();
    void moveJobResult();
    void shutdownIsIdempotent();
    void shutdownAfterDataClear();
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
    QVERIFY(QFileInfo::exists(managedPath));
    QVERIFY(!QFileInfo::exists(game.downloadPath));
}

static bool createDirectorySymlink(const QString& target, const QString& link)
{
#ifdef Q_OS_WIN
    const std::wstring nativeLink = QDir::toNativeSeparators(link).toStdWString();
    const std::wstring nativeTarget = QDir::toNativeSeparators(target).toStdWString();
    return CreateSymbolicLinkW(nativeLink.c_str(), nativeTarget.c_str(),
                               SYMBOLIC_LINK_FLAG_DIRECTORY | SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE);
#else
    return QFile::link(target, link);
#endif
}

void CoreFlowTests::removeGameAfterForcedLibraryRemoval_data()
{
    QTest::addColumn<bool>("sharedViaAlias");
    QTest::addColumn<bool>("caseVariantDownload");
    QTest::newRow("detached install") << false << false;
    QTest::newRow("other entry uses an alias") << true << false;
#ifndef Q_OS_WIN
    QTest::newRow("case-distinct download") << false << true;
#endif
}

void CoreFlowTests::removeGameAfterForcedLibraryRemoval()
{
    QFETCH(bool, sharedViaAlias);
    QFETCH(bool, caseVariantDownload);
    QTemporaryDir files;
    QVERIFY(files.isValid());
    const QDir root(files.path());
    SettingsStore settings;
    settings.storageLibraries()->setLibraries(
        {{"a", "Library A", root.filePath("a"), false},
         {"b", "Library B", root.filePath("b"), true}});

    LibraryGame game;
    game.id = "test-game";
    game.title = "Test game";
    game.libraryId = "a";
    game.installPath = settings.gameDirFor("a", game.id);
    const QString unrelatedPath = settings.gameDirFor("b", game.id);
    QVERIFY(root.mkpath(game.installPath));
    QVERIFY(root.mkpath(unrelatedPath));
    if (caseVariantDownload) {
        const QFileInfo install(game.installPath);
        game.downloadPath = QDir(install.absolutePath()).filePath(install.fileName().toUpper());
        if (QFileInfo::exists(game.downloadPath))
            QSKIP("Temporary filesystem is case-insensitive");
        QVERIFY(root.mkpath(game.downloadPath));
    }
    const QString keptFile = QDir(unrelatedPath).filePath("keep.dat");
    {
        QFile file(keptFile);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write("keep"), 4);
    }

    LibraryStore store;
    store.upsertGame(game);
    LibraryGame other;
    if (sharedViaAlias) {
        const QFileInfo install(game.installPath);
        const QString alias = root.filePath("alias");
        if (!createDirectorySymlink(install.absolutePath(), alias))
            QSKIP("Could not create a directory symlink");
        other.id = "shared-install";
        other.libraryId = "b";
        other.installPath = QDir(alias).filePath(install.fileName());
        QVERIFY(QFileInfo::exists(other.installPath));
        QCOMPARE(QFileInfo(other.installPath).canonicalFilePath(), install.canonicalFilePath());
        QFile file(QDir(game.installPath).filePath("shared.dat"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        store.upsertGame(other);
    }
    LibraryController controller(nullptr, nullptr, &store, nullptr, &settings, nullptr, nullptr, {});
    QVERIFY(controller.removeStorageLibrary("a", true));
    const LibraryGame* detached = store.gameById(game.id);
    QVERIFY(detached);
    QCOMPARE(detached->libraryId, QStringLiteral("b"));
    QCOMPARE(detached->installPath, game.installPath);

    controller.removeGame(game.id, true);
    QVERIFY(!store.gameById(game.id));
    QCOMPARE(QFileInfo::exists(game.installPath), sharedViaAlias);
    if (sharedViaAlias) {
        QVERIFY(store.gameById(other.id));
        QVERIFY(QFileInfo::exists(QDir(other.installPath).filePath("shared.dat")));
    }
    if (caseVariantDownload)
        QVERIFY(!QFileInfo::exists(game.downloadPath));
    QVERIFY(QFileInfo::exists(keptFile));

    // With no recorded install path, the managed directory is still used.
    game.id = "unrecorded-install";
    game.libraryId = "b";
    game.installPath.clear();
    game.downloadPath.clear();
    const QString inferredPath = settings.gameDirFor("b", game.id);
    QVERIFY(root.mkpath(inferredPath));
    store.upsertGame(game);
    controller.removeGame(game.id, true);
    QVERIFY(!QFileInfo::exists(inferredPath));
}

void CoreFlowTests::rescanInstallIdentity_data()
{
    QTest::addColumn<QByteArray>("marker");
    QTest::addColumn<QString>("expectedId");
    QTest::addColumn<QString>("expectedSourceId");
    QTest::addColumn<bool>("alreadyKnown");

    const QByteArray identified = R"({"schemaVersion":1,"id":" abc123 ","sourceId":"original-source"})";
    QTest::newRow("marker identity") << identified << QString("abc123")
                                     << QString("original-source") << false;
    QTest::newRow("no marker id") << QByteArray(R"({"schemaVersion":1})") << QString("prefix-My Game")
                                  << QString("prefix") << false;
    // Older markers have no source: the catalog's wins over the folder guess.
    QTest::newRow("marker id without source") << QByteArray(R"({"schemaVersion":1,"id":"abc123"})")
                                              << QString("abc123") << QString("catalog-source") << false;
    // Ids name folders, so one that is not a plain folder name falls back to the folder.
    QTest::newRow("marker id with a path") << QByteArray(R"({"schemaVersion":1,"id":"../escaped"})")
                                           << QString("prefix-My Game") << QString("prefix") << false;
    QTest::newRow("known marker id") << identified << QString("abc123")
                                      << QString("original-source") << true;
}

void CoreFlowTests::rescanInstallIdentity()
{
    QFETCH(QByteArray, marker);
    QFETCH(QString, expectedId);
    QFETCH(QString, expectedSourceId);
    QFETCH(bool, alreadyKnown);

    QTemporaryDir library;
    QVERIFY(library.isValid());
    const QString installPath = library.filePath("prefix-My Game");
    QVERIFY(QDir().mkpath(installPath));
    QFile exe(QDir(installPath).filePath("Game.exe"));
    QVERIFY(exe.open(QIODevice::WriteOnly));
    exe.close();
    QFile markerFile(installMarkerPath(installPath));
    QVERIFY(markerFile.open(QIODevice::WriteOnly));
    QCOMPARE(markerFile.write(marker), marker.size());
    markerFile.close();

    CoreController core;
    core.m_libraryStore.setGames({});
    core.m_settings.storageLibraries()->setLibraries({{"test-library", "Test", library.path(), true}});
    CatalogEntry entry;
    entry.id = expectedId;
    entry.title = "Catalog Title";
    if (entry.id == "abc123")
        entry.sourceId = "catalog-source";
    core.m_catalogCache = {entry};
    core.m_catalogIdToCacheIndex.insert(entry.id, 0);

    if (alreadyKnown) {
        LibraryGame known;
        known.id = expectedId;
        core.m_libraryStore.upsertGame(known);
    }
    auto* scanner = core.m_libraryController;
    const auto candidates = LibraryController::discoverInstallCandidates(scanner->scanInput());
    QCOMPARE(candidates.size(), alreadyKnown ? 0 : 1);
    QCOMPARE(scanner->commitScanCandidates(candidates), alreadyKnown ? 0 : 1);

    const auto* game = core.m_libraryStore.gameById(expectedId);
    QVERIFY(game);
    QCOMPARE(game->installPath, alreadyKnown ? QString() : installPath);
    if (!alreadyKnown) {
        QCOMPARE(game->title, entry.title);
        QCOMPARE(game->sourceId, expectedSourceId);
    }
}

void CoreFlowTests::rescanInstallVersion_data()
{
    QTest::addColumn<QString>("installedVersion");
    QTest::addColumn<QString>("installedUploadDate");
    QTest::addColumn<bool>("legacyMarkerFirst");
    QTest::addColumn<QString>("expectedVersion");
    QTest::addColumn<QString>("expectedUploadDate");

    QTest::newRow("stamped installed version")
        << QString("1.0") << QString("2025-01-01") << false << QString("1.0") << QString("2025-01-01");
    // An older marker gains the version while the library still knows it.
    QTest::newRow("legacy marker backfilled")
        << QString("1.0") << QString("2025-01-01") << true << QString("1.0") << QString("2025-01-01");
    // Nothing recorded the installed version: assume the catalog's, as rescans always did.
    QTest::newRow("legacy marker without version")
        << QString() << QString() << true << QString("2.0") << QString("2026-01-01");
}

void CoreFlowTests::rescanInstallVersion()
{
    QFETCH(QString, installedVersion);
    QFETCH(QString, installedUploadDate);
    QFETCH(bool, legacyMarkerFirst);
    QFETCH(QString, expectedVersion);
    QFETCH(QString, expectedUploadDate);

    QTemporaryDir library;
    QVERIFY(library.isValid());
    const QString id = "versioned-game";
    const QString installPath = library.filePath(id);
    QVERIFY(QDir().mkpath(installPath));
    QFile exe(QDir(installPath).filePath("Game.exe"));
    QVERIFY(exe.open(QIODevice::WriteOnly));
    exe.close();

    CoreController core;
    core.m_libraryStore.setGames({});
    core.m_settings.storageLibraries()->setLibraries({{"test-library", "Test", library.path(), true}});
    CatalogEntry entry;
    entry.id = id;
    entry.title = "Catalog Title";
    entry.version = "2.0";
    entry.uploadDate = "2026-01-01";
    core.m_catalogCache = {entry};
    core.m_catalogIdToCacheIndex.insert(entry.id, 0);

    auto* scanner = core.m_libraryController;
    if (legacyMarkerFirst)
        QVERIFY(writeInstallMarker(installPath, id));
    if (!installedVersion.isEmpty()) {
        LibraryGame installed;
        installed.id = id;
        installed.installPath = installPath;
        installed.version = installedVersion;
        installed.uploadDate = installedUploadDate;
        core.m_libraryStore.upsertGame(installed);
        QCOMPARE(scanner->scanInstalledGames(), 0);
        QVERIFY(hasInstallMarker(installPath));
        core.m_libraryStore.removeGame(id);
    }

    QCOMPARE(scanner->scanInstalledGames(), 1);
    const auto* game = core.m_libraryStore.gameById(id);
    QVERIFY(game);
    QCOMPARE(game->title, entry.title);
    QCOMPARE(game->version, expectedVersion);
    QCOMPARE(game->uploadDate, expectedUploadDate);
}

void CoreFlowTests::installCleanupWithLibraryAlias_data()
{
    QTest::addColumn<bool>("overlapsInstall");
    QTest::newRow("live install under an alias") << true;
    QTest::newRow("disposable artifact under canonical downloads root") << false;
}

void CoreFlowTests::installCleanupWithLibraryAlias()
{
    QFETCH(bool, overlapsInstall);
    QTemporaryDir files;
    QVERIFY(files.isValid());
    const QDir root(files.path());
    const QString realLibrary = root.filePath("library");
    const QString aliasLibrary = root.filePath("alias");
    QVERIFY(root.mkpath(realLibrary));
    if (!createDirectorySymlink(realLibrary, aliasLibrary))
        QSKIP("Could not create a directory symlink");
    SettingsStore settings;
    settings.storageLibraries()->setLibraries({{"test-library", "Test library", aliasLibrary, true}});
    const QString downloads = settings.resolvedDownloadsRoot("test-library");
    QVERIFY(downloads.startsWith(aliasLibrary + '/'));
    const QString realDownloads = realLibrary + downloads.mid(aliasLibrary.size());
    const QString installPath = realDownloads + "/game";
    const QString artifact = overlapsInstall ? downloads + "/game" : realDownloads + "/payload";
    QVERIFY(root.mkpath(installPath));
    QVERIFY(root.mkpath(artifact));
    {
        QFile file(installPath + "/keep.dat");
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write("keep"), 4);
    }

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
    CatalogEntry game;
    game.id = "test-game";
    game.steamAppId = "123";
    service.commitInstalledCatalogGame(game, "test-source", artifact, "test-library",
                                       installPath, InstallKind::PortableArchive);
    QThreadPool::globalInstance()->waitForDone();
    QVERIFY(QFileInfo::exists(installPath + "/keep.dat"));
    QCOMPARE(QFileInfo::exists(artifact), overlapsInstall);
}

void CoreFlowTests::relatedProcessMatching_data()
{
    QTest::addColumn<bool>("windows");
    QTest::addColumn<QStringList>("installRoots");
    QTest::addColumn<QString>("exe");
    QTest::addColumn<QString>("cwd");
    QTest::addColumn<QByteArray>("cmdline");
    QTest::addColumn<bool>("expected");

    const QStringList winRoots{"C:/Games/Test Game"};
    QTest::newRow("Windows same basename elsewhere")
        << true << winRoots << QString("C:/Tools/game.exe") << QString() << QByteArray() << false;
    QTest::newRow("Windows sibling with same prefix")
        << true << winRoots << QString("C:/Games/Test Game 2/game.exe") << QString()
        << QByteArray() << false;
    QTest::newRow("Windows normalized executable in install")
        << true << winRoots << QString("c:\\GAMES\\Test Game\\bin\\helper.exe") << QString()
        << QByteArray() << true;

    const QString linuxInstall = "/games/Test Game";
    const QStringList linuxRoots{linuxInstall};
    QTest::newRow("Linux unrelated executable with game cwd")
        << false << linuxRoots << QString("/usr/bin/bash") << linuxInstall
        << QByteArray("bash") << false;
    QTest::newRow("Linux same basename elsewhere")
        << false << linuxRoots << QString("/opt/other/game.exe") << QString("/opt/other")
        << QByteArray("/opt/other/game.exe") << false;
    QTest::newRow("Linux sibling with same prefix")
        << false << linuxRoots << QString("/usr/bin/bash") << QString("/games/Test Game 2")
        << QByteArray("/games/Test Game 2/game.exe") << false;
    QTest::newRow("Linux native executable in install")
        << false << linuxRoots << linuxInstall + "/bin/helper" << linuxInstall
        << QByteArray("helper") << true;
    QTest::newRow("Linux script argument in install with game cwd")
        << false << linuxRoots << QString("/usr/bin/bash") << linuxInstall
        << QByteArrayLiteral("bash\0/games/Test Game/launch.sh") << true;
    QTest::newRow("Linux reparented Wine game named by argv0")
        << false << linuxRoots << QString("/opt/proton/files/bin/wine64-preloader") << QString("/tmp")
        << QByteArrayLiteral("Z:\\games\\Test Game\\game.exe\0-windowed") << true;
    QTest::newRow("Linux Wine with game cwd alone")
        << false << linuxRoots << QString("/usr/bin/wine64") << linuxInstall
        << QByteArray("wine64") << false;
    QTest::newRow("Linux Wine absolute executable outside install with game cwd")
        << false << linuxRoots << QString("/usr/bin/wine") << linuxInstall
        << QByteArrayLiteral("wine\0/other-game/game.exe") << false;
    QTest::newRow("Linux Wine C drive executable with game cwd")
        << false << linuxRoots << QString("/usr/bin/wine") << linuxInstall
        << QByteArrayLiteral("wine\0C:\\Games\\tool.EXE") << false;
    QTest::newRow("Linux Wine relative executable in install")
        << false << linuxRoots << QString("/usr/bin/wine64") << linuxInstall + "/bin"
        << QByteArrayLiteral("wine64\0../game.EXE") << true;
    QTest::newRow("Linux Wine relative executable outside install")
        << false << linuxRoots << QString("/usr/bin/wine64") << linuxInstall
        << QByteArrayLiteral("wine64\0../other-game/game.exe") << false;
    QTest::newRow("Linux Wine Unix path in install with external cwd")
        << false << linuxRoots << QString("/usr/bin/wine") << QString("/tmp")
        << QByteArrayLiteral("wine\0/games/Test Game/game.exe") << true;
    QTest::newRow("Linux Wine path in install with external cwd")
        << false << linuxRoots << QString("/usr/bin/wine") << QString("/tmp")
        << QByteArrayLiteral("wine\0Z:\\games\\Test Game\\game.exe") << true;
    QTest::newRow("Linux Wine Z drive executable outside install with game cwd")
        << false << linuxRoots << QString("/usr/bin/wine") << linuxInstall
        << QByteArrayLiteral("wine\0Z:\\other-game\\game.exe") << false;
    QTest::newRow("Linux detached script with versioned interpreter")
        << false << linuxRoots << QString("/usr/bin/python3.11") << QString("/tmp")
        << QByteArrayLiteral("python3.11\0/games/Test Game/launch.py") << true;
    QTest::newRow("Linux detached script with unversioned interpreter")
        << false << linuxRoots << QString("/usr/bin/node") << QString("/tmp")
        << QByteArrayLiteral("node\0/games/Test Game/launch.js") << true;
    QTest::newRow("Linux interpreter name must match")
        << false << linuxRoots << QString("/usr/bin/node-helper") << QString("/tmp")
        << QByteArrayLiteral("node-helper\0/games/Test Game/launch.js") << false;
    QTest::newRow("Linux interpreter script must be first argument")
        << false << linuxRoots << QString("/usr/bin/bash") << QString("/tmp")
        << QByteArrayLiteral("bash\0/tmp/other.sh\0/games/Test Game/launch.sh") << false;

    const QStringList aliasRoots{linuxInstall, "/real/Test Game"};
    QTest::newRow("Linux executable under canonical install")
        << false << aliasRoots << QString("/real/Test Game/bin/helper") << QString("/tmp")
        << QByteArray("helper") << true;
    QTest::newRow("Linux relative Wine executable under canonical cwd")
        << false << aliasRoots << QString("/usr/bin/wine") << QString("/real/Test Game/bin")
        << QByteArrayLiteral("wine\0../game.exe") << true;
    QTest::newRow("Linux Wine argument under canonical install")
        << false << aliasRoots << QString("/usr/bin/wine") << QString("/tmp")
        << QByteArrayLiteral("wine\0Z:\\real\\Test Game\\game.exe") << true;
    QTest::newRow("Linux detached script under recorded install alias")
        << false << aliasRoots << QString("/usr/bin/love") << QString("/tmp")
        << QByteArrayLiteral("love\0/games/Test Game/launch.love") << true;
}

void CoreFlowTests::relatedProcessMatching()
{
    QFETCH(bool, windows);
    QFETCH(QStringList, installRoots);
    QFETCH(QString, exe);
    QFETCH(QString, cwd);
    QFETCH(QByteArray, cmdline);
    QFETCH(bool, expected);
    QCOMPARE(processMatchesLaunch(windows, installRoots, exe, cwd, cmdline), expected);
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

void CoreFlowTests::excludedExecutables_data()
{
    QTest::addColumn<QString>("name");
    QTest::addColumn<bool>("excluded");
    const QStringList excluded{
        "cmd.exe", "PowerShell.exe", "cmd_stub.exe", "conhost.exe",
        "unins000.exe", "Uninstall.exe", "unins001.exe", "GameSetup.exe", "redist.exe",
        "vcredist_x64.exe", "DXSETUP.exe", "dxwebsetup.exe", "oalinst.exe",
        "UnityCrashHandler64.exe", "crashpad_handler.exe", "CrashReportClient.exe",
        "CrashHandler.exe", "prereqs.exe",
        "ffmpeg.exe", "ffprobe.exe", "ffplay.exe", "yt-dlp.exe", "youtube-dl.exe", "texconv.exe",
        "EasyHook64.exe", "myeasyhookthing.exe", "7z.exe", "7za.exe", "7zr.exe", "rar.exe",
        "unrar.exe", "curl.exe", "wget.exe", "quickhash.exe", "openvr_api.exe", "steam.exe",
        "Steamless.CLI.exe", "steamstub.exe", "gdb.exe", "gdbserver.exe", "lldb.exe",
        "elevate.exe", "launcher_helper.exe", "register.exe", "dowser.exe", "dotnet.exe",
        "windowsdesktop-runtime-8.0.exe",
        "editor.exe", "Craft The World Editor.exe", "dedicated.exe", "GameDedicatedServer.exe",
        "server.exe", "GameServer.exe", "UnrealVersionSelector.exe", "GameConfig.exe",
        "GameConfiguration.exe", "GameSettings.exe", "editor", "server"};
    for (const QString& name : excluded)
        QTest::newRow(qPrintable(QStringLiteral("excluded ") + name)) << name << true;
    const QStringList kept{
        "Game.exe", "TheForest.exe", "Game-Win64-Shipping.exe", "Launcher.exe", "steam_api64.exe",
        "7zip.exe", "curling.exe", "dedicatedgame.exe", "servers.exe", "editorial.exe",
        "configure.exe", "settingsmenu.exe", "Dvr.exe", "ffmpegx.exe", "GameVR.exe"};
    for (const QString& name : kept)
        QTest::newRow(qPrintable(QStringLiteral("kept ") + name)) << name << false;
}

void CoreFlowTests::excludedExecutables()
{
    QFETCH(QString, name);
    QFETCH(bool, excluded);
    QCOMPARE(isExcludedGameExecutable(name), excluded);
}

void CoreFlowTests::gameExecutableScoring_data()
{
    // Each file is "path:sizeInMiB"; the expected winner is a path.
    QTest::addColumn<QStringList>("files");
    QTest::addColumn<QString>("title");
    QTest::addColumn<QString>("winner");
    QTest::newRow("bigger wins without hints") << QStringList{"a.exe:5", "b.exe:9"} << QString() << QString("b.exe");
    QTest::newRow("size is capped at 200 MiB") << QStringList{"x/huge.exe:300", "top.exe:185"} << QString() << QString("top.exe");
    QTest::newRow("one level costs 20 MiB") << QStringList{"x/deep.exe:30", "top.exe:9"} << QString() << QString("x/deep.exe");
    QTest::newRow("one level outweighs a 10 MiB lead") << QStringList{"x/deep.exe:30", "top.exe:11"} << QString() << QString("top.exe");
    QTest::newRow("two levels lose") << QStringList{"x/y/deep.exe:30", "top.exe:5"} << QString() << QString("top.exe");
    QTest::newRow("excluded never wins") << QStringList{"unins000.exe:100", "game.exe:1"} << QString() << QString("game.exe");
    QTest::newRow("exact title") << QStringList{"Hollow.exe:1", "Other.exe:190"} << QString("Hollow!") << QString("Hollow.exe");
    QTest::newRow("stem is a title prefix") << QStringList{"Hollow.exe:1", "Other.exe:190"} << QString("Hollow Knight") << QString("Hollow.exe");
    QTest::newRow("short prefix gets nothing") << QStringList{"Hol.exe:1", "Other.exe:5"} << QString("Hollow Knight") << QString("Other.exe");
    QTest::newRow("title is a stem prefix") << QStringList{"HollowKnightGame.exe:1", "Other.exe:190"} << QString("Hollow Knight") << QString("HollowKnightGame.exe");
    QTest::newRow("exact beats prefix") << QStringList{"HollowKnight.exe:1", "HollowKnightGame.exe:50"} << QString("Hollow Knight") << QString("HollowKnight.exe");
    QTest::newRow("stem inside title") << QStringList{"Knight.exe:1", "Other.exe:190"} << QString("Hollow Knight") << QString("Knight.exe");
    QTest::newRow("shipping build") << QStringList{"Game-Win64-Shipping.exe:1", "Other.exe:190"} << QString() << QString("Game-Win64-Shipping.exe");
    QTest::newRow("unity data folder") << QStringList{"Game.exe:1", "Game_Data/x:0", "Other.exe:190"} << QString() << QString("Game.exe");
    QTest::newRow("steam api beside") << QStringList{"a/Game.exe:30", "a/steam_api64.dll:0", "Other.exe:20"} << QString() << QString("a/Game.exe");
    QTest::newRow("fix dll beside") << QStringList{"a/Game.exe:1", "a/winmm.dll:0", "Other.exe:250"} << QString() << QString("a/Game.exe");
    QTest::newRow("vr build when title says vr") << QStringList{"GameVR.exe:1", "Game.exe:200"} << QString("Game VR") << QString("GameVR.exe");
    QTest::newRow("vr build ignored otherwise") << QStringList{"GameVR.exe:1", "Other.exe:20"} << QString() << QString("Other.exe");
    QTest::newRow("launcher penalty") << QStringList{"GameLauncher.exe:60", "Game.exe:20"} << QString() << QString("Game.exe");
    QTest::newRow("first of a tie stays") << QStringList{"a.exe:5", "b.exe:5"} << QString() << QString("a.exe");
}

void CoreFlowTests::gameExecutableScoring()
{
    QFETCH(QStringList, files);
    QFETCH(QString, title);
    QFETCH(QString, winner);
    QTemporaryDir root;
    QVERIFY(root.isValid());
    for (const QString& spec : files) {
        const QString path = root.filePath(spec.section(QLatin1Char(':'), 0, 0));
        QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QVERIFY(file.resize(spec.section(QLatin1Char(':'), 1).toLongLong() * 1024 * 1024));
    }
    const QString found = findGameExecutableInTree(root.path(), title);
    if (QTest::currentDataTag() == QByteArray("first of a tie stays")) {
        // Directory order decides a tie, so only check that one of them won.
        QVERIFY(found.endsWith(QStringLiteral("a.exe")) || found.endsWith(QStringLiteral("b.exe")));
        return;
    }
    QCOMPARE(QDir(root.path()).relativeFilePath(found), winner);
}

void CoreFlowTests::gameExecutableEntryLimit()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    for (const QString& name : {QStringLiteral("a/x.txt"), QStringLiteral("b/y.txt"), QStringLiteral("Game.exe")}) {
        QVERIFY(QDir().mkpath(QFileInfo(root.filePath(name)).absolutePath()));
        QFile file(root.filePath(name));
        QVERIFY(file.open(QIODevice::WriteOnly));
    }
    QCOMPARE(findGameExecutableInTree(root.path(), {}, 0), QString());
    QCOMPARE(QFileInfo(findGameExecutableInTree(root.path(), {}, 100)).fileName(), QStringLiteral("Game.exe"));
    QCOMPARE(QFileInfo(findGameExecutableInTree(root.path(), {})).fileName(), QStringLiteral("Game.exe"));
}

void CoreFlowTests::splitLaunchArguments_data()
{
    QTest::addColumn<QString>("text");
    QTest::addColumn<QStringList>("arguments");
    QTest::newRow("empty double quotes") << QString("--profile \"\" --fullscreen")
        << QStringList{"--profile", "", "--fullscreen"};
    QTest::newRow("empty single quotes") << QString("--profile ''")
        << QStringList{"--profile", ""};
    QTest::newRow("spaces and tabs") << QString("  one \t two \"  three  \"  ")
        << QStringList{"one", "two", "  three  "};
    QTest::newRow("quotes inside words") << QString("pre\"with space\"post tail\"\" \"''\"")
        << QStringList{"prewith spacepost", "tail", "''"};
    QTest::newRow("literal apostrophes") << QString("it's 'two words' a''")
        << QStringList{"it's", "'two", "words'", "a''"};
    // The splitter treats backslashes literally; they do not escape quotes.
    QTest::newRow("backslash before quote") << QString(R"(one\"two three")")
        << QStringList{"one\\two three"};
    QTest::newRow("unmatched quote") << QString("\"") << QStringList{};
}

void CoreFlowTests::splitLaunchArguments()
{
    QFETCH(QString, text);
    QFETCH(QStringList, arguments);
    QCOMPARE(arachnel::core::splitLaunchArguments(text), arguments);
}

void CoreFlowTests::resolveNativeLaunch()
{
    QTemporaryDir files;
    QVERIFY(files.isValid());
    SettingsStore settings;
    LibraryGame game;
    LaunchInfo info;
    info.environmentExtras.insert("SteamAppId", QString());
    const auto empty = resolveLaunch(info, game, settings);
    QVERIFY(empty.program.isEmpty());
    QVERIFY(!empty.unsetSteamAppId);

    info.executable = files.filePath("plugin-game");
    info.workingDirectory = files.filePath("plugin-data");
    info.argumentsPrefix = {"prefix"};
    info.arguments = {"plugin"};
    info.environmentExtras.insert("LD_PRELOAD", "::plugin.so ");
    info.environmentExtras.insert("LD_LIBRARY_PATH", "plugin/lib");
    info.environmentExtras.insert("ARACHNEL_USE_STEAM_RUNTIME", "legacy");
    info.environmentExtras.insert("WINEDLLOVERRIDES", "plugin=n");
    info.wineDllOverrides = "wine=n";
    game.executableOverride = files.filePath("unins000.exe");
    const auto plugin = resolveLaunch(info, game, settings);
    // The plugin's executable is taken as given, existing or not: starting it reports any failure.
    QVERIFY(!QFileInfo::exists(info.executable));
    QCOMPARE(plugin.program, info.executable);
    QCOMPARE(plugin.workingDirectory, info.workingDirectory);

    settings.setGlobalLaunchArgs(
        "SteamAppId=100 LD_PRELOAD=global.so WINEDLLOVERRIDES=global=n "
        "SPROUT_TEST_VAR=global /global-wrapper %command% global");
    game.executableOverride = QStringLiteral(" %1 ").arg(files.filePath("bin/override-game"));
    game.launchArgs = "SteamAppId=200 LD_PRELOAD=game.so SPROUT_TEST_VAR=game "
                      "/game-wrapper --flag %command% \"game arg\"";
    const auto resolved = resolveLaunch(info, game, settings);
    QVERIFY(!resolved.viaProton);
    QCOMPARE(resolved.program, QStringLiteral("/game-wrapper"));
    QCOMPARE(resolved.workingDirectory, files.filePath("bin"));
    QCOMPARE(resolved.arguments, (QStringList{"--flag", game.executableOverride.trimmed(),
                                              "prefix", "plugin", "global", "game arg"}));
    QCOMPARE(resolved.environment.value("SPROUT_TEST_VAR"), QStringLiteral("game"));
    QCOMPARE(resolved.environment.value("LD_PRELOAD"), QStringLiteral("plugin.so:global.so:game.so"));
    QCOMPARE(resolved.environment.value("LD_LIBRARY_PATH"), QStringLiteral("plugin/lib"));
#ifdef Q_OS_LINUX
    QCOMPARE(resolved.environment.value("WINEDLLOVERRIDES"), QStringLiteral("plugin=n;wine=n;global=n"));
#else
    QCOMPARE(resolved.environment.value("WINEDLLOVERRIDES"), QStringLiteral("plugin=n;global=n"));
#endif
    QVERIFY(!resolved.environment.contains("ARACHNEL_USE_STEAM_RUNTIME"));
    QVERIFY(resolved.unsetSteamAppId);
    QVERIFY(!resolved.environment.contains("SteamAppId"));
}

void CoreFlowTests::resolveProtonLaunch()
{
#ifndef Q_OS_LINUX
    QSKIP("Proton resolution is Linux-only");
#else
    ProtonManager manager;
    const QString installDir = manager.protonInstallRoot() + QStringLiteral("/flow-test-proton");
    QVERIFY(QDir().mkpath(installDir));
    QFile proton(installDir + QStringLiteral("/proton"));
    QVERIFY(proton.open(QIODevice::WriteOnly));
    proton.close();
    SettingsStore settings;
    LibraryGame game;
    game.id = "flow-test-game";
    game.protonId = manager.idForInstallDir(installDir);
    QVERIFY(!game.protonId.isEmpty());
    LaunchInfo info;
    info.executable = installDir + QStringLiteral("/Game.exe");
    info.argumentsPrefix = {"prefix"};
    info.arguments = {"plugin"};
    info.wineDllOverrides = "wine=n";
    info.environmentExtras.insert("WINEDLLOVERRIDES", "plugin=n");
    info.environmentExtras.insert("LD_PRELOAD", "::overlay.so");
    info.environmentExtras.insert("LD_LIBRARY_PATH", "ignore-me");
    game.launchArgs = "WINEDLLOVERRIDES=game=n %command% game";

    const auto resolved = resolveLaunch(info, game, settings, &manager);
    QVERIFY(resolved.viaProton);
    QCOMPARE(resolved.program, proton.fileName());
    QCOMPARE(resolved.workingDirectory, installDir);
    QCOMPARE(resolved.arguments, (QStringList{"prefix", "waitforexitandrun", info.executable,
                                              "plugin", "game"}));
    QCOMPARE(resolved.environment.value("LD_PRELOAD"), QStringLiteral("overlay.so"));
    QVERIFY(!resolved.environment.contains("LD_LIBRARY_PATH"));
    // Plugin extras, the launch's overrides, then the user's, as on native Linux.
    QCOMPARE(resolved.environment.value("WINEDLLOVERRIDES"), QStringLiteral("plugin=n;wine=n;game=n"));
    QCOMPARE(resolved.environment.value("WINEDEBUG"), QStringLiteral("-all,+msgbox"));

    game.launchArgs = "/usr/bin/mangohud %command% game";
    const auto wrapped = resolveLaunch(info, game, settings, &manager);
    QVERIFY(wrapped.viaProton);
    QCOMPARE(wrapped.program, QStringLiteral("/usr/bin/mangohud"));
    QCOMPARE(wrapped.arguments, QStringList{proton.fileName()} + resolved.arguments);
    QCOMPARE(wrapped.protonProgram, proton.fileName());
#endif
}

#ifdef Q_OS_WIN
void CoreFlowTests::steamShimBypassesWrapper()
{
    // Use a test child in place of Proton. On Linux the real shim startup also
    // cleans up stray Wine shims, so resolveProtonLaunch covers wrapping there.
    QTemporaryDir prefix;
    QVERIFY(prefix.isValid());
    QVERIFY(QDir(prefix.path()).mkpath("pfx/drive_c"));
    const QDir appData(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation));
    QVERIFY(appData.mkpath("steam-shim"));
    QFile stub(appData.filePath("steam-shim/steam.exe"));
    QVERIFY(stub.open(QIODevice::WriteOnly));
    stub.close();

    const QString proton = QCoreApplication::applicationFilePath();
    ResolvedLaunch resolved;
    resolved.viaProton = true;
    resolved.program = prefix.filePath("missing-wrapper.exe");
    resolved.protonProgram = proton;
    resolved.arguments = {proton, "waitforexitandrun", "Game.exe"};
    resolved.environment = QProcessEnvironment::systemEnvironment();

    LaunchController controller(nullptr, nullptr, nullptr, nullptr, nullptr, {});
    controller.startSteamShim(prefix.path(), resolved);
    QVERIFY2(controller.m_steamShim, "The shim did not start through the unwrapped Proton command");
    QCOMPARE(controller.m_steamShim->program(), proton);
    QCOMPARE(controller.m_steamShim->arguments(), (QStringList{"run", "C:\\arachnel\\steam.exe"}));
    QTRY_COMPARE(controller.m_steamShim->state(), QProcess::NotRunning);
}
#endif

void CoreFlowTests::refuseDifferentGameWhileRunning()
{
    QTemporaryDir install;
    QVERIFY(install.isValid());
    LibraryGame running;
    running.id = "running-game";
    running.title = "Running Game";
    running.installPath = install.path();
    LibraryGame other = running;
    other.id = "other-game";
    LibraryModel library;
    library.setGames({running, other});

    QStringList notices;
    QString checkpointId;
    LaunchController::Hooks hooks;
    hooks.notice = [&](const QString& notice) { notices.append(notice); };
    hooks.playtimeProgress = [&](const QString& id, qint64, qint64, bool ended) {
        if (ended)
            checkpointId = id;
    };
    LaunchController controller(&library, nullptr, nullptr, nullptr, nullptr, std::move(hooks));
    QSignalSpy ended(&controller, &LaunchController::launchSessionEnded);
    controller.markRunning(running, 0, false, {});

    const QString blocked = QStringLiteral("Stop Running Game before starting another game");
    controller.launchGame(running.id);
    QVERIFY(!controller.m_launchPending);
    QVERIFY(!notices.contains(blocked));

    controller.launchGame(other.id);
    QVERIFY(!controller.m_launchPending);
    QVERIFY(notices.contains(blocked));
    QCOMPARE(controller.runningGameId(), running.id);
    QVERIFY(ended.isEmpty());

    controller.stopRunningGame();
    QCOMPARE(checkpointId, running.id);
    QCOMPARE(ended.size(), 1);
    QCOMPARE(ended.first().first().toString(), running.id);
}

void CoreFlowTests::launchLogTextBeforeLaunch()
{
    LaunchController controller(nullptr, nullptr, nullptr, nullptr, nullptr, {});
    const QStringList lines = controller.launchLogText(QString()).split('\n');
    QCOMPARE(lines.size(), 5);
    QCOMPARE(lines.at(0), QStringLiteral("--- Diagnostics ---"));
    QVERIFY(lines.at(1).startsWith("Arachnel "));
    QVERIFY(lines.at(2).startsWith("Qt "));
    QVERIFY(lines.at(3).startsWith("OS: "));
    QVERIFY(lines.at(4).startsWith("Time: "));
}

void CoreFlowTests::launchLogTextWithCapture()
{
    LibraryGame game;
    game.id = "capture-game";
    LibraryModel library;
    library.setGames({game});
    LaunchController controller(&library, nullptr, nullptr, nullptr, nullptr, {});
    controller.m_logGameId = game.id;
    controller.m_launchLogLines = {"Starting game", "Game started"};

    QFile capture(controller.launchLogFilePath(game.id));
    QVERIFY(!capture.fileName().isEmpty());
    QVERIFY(QDir().mkpath(QFileInfo(capture).absolutePath()));
    QVERIFY(capture.open(QIODevice::WriteOnly));
    const QByteArray output = "  \nstdout line\nstderr line\n  ";
    QCOMPARE(capture.write(output), output.size());
    capture.close();

    const QString text = controller.launchLogText(game.id);
    QVERIFY(text.startsWith(QStringLiteral(
        "Starting game\nGame started\n\n"
        "--- Game output (launch-capture-game.log) ---\n"
        "stdout line\nstderr line\n\n--- Diagnostics ---\n")));
}

void CoreFlowTests::launchLogTextWithGameDiagnostics()
{
    QTemporaryDir install;
    QVERIFY(install.isValid());
    QFile appId(install.filePath("steam_appid.txt"));
    QVERIFY(appId.open(QIODevice::WriteOnly));
    QCOMPARE(appId.write("  480\n"), 6);
    appId.close();
    QFile playerLog(install.filePath("Player.log"));
    QVERIFY(playerLog.open(QIODevice::WriteOnly));
    const QByteArray output = "  \nUnity started\nUnity stopped\n  ";
    QCOMPARE(playerLog.write(output), output.size());
    playerLog.close();

    LibraryGame game;
    game.id = "diagnostics-game";
    game.title = "Diagnostics Game";
    game.sourceId = "test-source";
    game.installPath = install.path();
    game.executableOverride = install.filePath("Game.exe");
    LibraryModel library;
    library.setGames({game});
    LaunchController controller(&library, nullptr, nullptr, nullptr, nullptr, {});

    QString expected = QStringLiteral(
                           "\nGame: Diagnostics Game (diagnostics-game)\nSource: test-source\n"
                           "Install path: %1\nExecutable override: %2\n"
                           "Online Fix: not installed\nsteam_appid.txt: 480")
                           .arg(game.installPath, game.executableOverride);
#ifndef Q_OS_LINUX
    expected += QStringLiteral("\n--- Player.log (%1) ---\nUnity started\nUnity stopped")
                    .arg(QFileInfo(playerLog).absoluteFilePath());
#endif
    const QString text = controller.launchLogText(game.id);
    QVERIFY(text.startsWith("--- Diagnostics ---\n"));
    QVERIFY(text.endsWith(expected));
}

void CoreFlowTests::normaliseExecutableOverride_data()
{
    QTest::addColumn<bool>("executableExists");
    QTest::newRow("existing path") << true;
    QTest::newRow("missing path") << false;
}

void CoreFlowTests::normaliseExecutableOverride()
{
    QFETCH(bool, executableExists);
    QTemporaryDir install;
    QVERIFY(install.isValid());
    QVERIFY(QDir(install.path()).mkpath("bin"));
    const QString executablePath = install.filePath("bin/Game.exe");
    if (executableExists) {
        QFile executable(executablePath);
        QVERIFY(executable.open(QIODevice::WriteOnly));
    }

    LibraryGame game;
    game.id = "override-game";
    game.installPath = install.path();
    game.executableOverride = executablePath;
    game.executableOverride.replace('/', '\\');
    LaunchController controller(nullptr, nullptr, nullptr, nullptr, nullptr, {});
    controller.prepareInstallForLaunch(game);
    QCOMPARE(game.executableOverride, executableExists ? executablePath : QString());
}

void CoreFlowTests::detailsUseStoredLaunchOption_data()
{
    QTest::addColumn<QString>("selectedName");
    QTest::addColumn<bool>("selectedExists");
    QTest::addColumn<bool>("expectSelected");
    QTest::newRow("selected executable exists") << "Alternative.bin" << true << true;
    QTest::newRow("selected executable missing") << "Alternative.bin" << false << false;
    // Play never runs excluded helpers such as dowser.exe, so details must not name one.
    QTest::newRow("selected executable excluded") << "dowser.exe" << true << false;
}

void CoreFlowTests::detailsUseStoredLaunchOption()
{
    QFETCH(QString, selectedName);
    QFETCH(bool, selectedExists);
    QFETCH(bool, expectSelected);
    QTemporaryDir install;
    QVERIFY(install.isValid());
    QFile scanned(install.filePath("Game.exe"));
    QVERIFY(scanned.open(QIODevice::WriteOnly));
    scanned.close();
    QFile selected(install.filePath(selectedName));
    if (selectedExists) {
        QVERIFY(selected.open(QIODevice::WriteOnly));
        selected.close();
    }
    LibraryGame game;
    game.id = "stored-launch-option-game";
    game.title = "Game";
    game.installPath = install.path();
    GameLaunchOption option;
    option.id = "alternate";
    option.executable = selected.fileName();
    game.launchOptions = {option};
    game.selectedLaunchOptionId = option.id;

    CoreController core;
    core.m_libraryStore.upsertGame(game);
    core.m_library.setGames({game});
    const QString expected = expectSelected ? selected.fileName() : scanned.fileName();
    if (selectedExists == expectSelected) {
        const auto launch = core.m_launchController->buildLaunchInfo(game);
        QVERIFY(launch);
        QCOMPARE(launch->executable, expected);
    }
    const QVariantMap details = core.catalogFacade()->entryDetails(game.id);
    QCOMPARE(details.value("defaultExecutable").toString(), expected);
    QCOMPARE(details.value("defaultExecutableName").toString(), QFileInfo(expected).fileName());
}

void CoreFlowTests::detailsUsePluginLaunchOption_data()
{
    QTest::addColumn<QString>("fixture");
    QTest::addColumn<QString>("selectedId");
    QTest::addColumn<QStringList>("files");
    QTest::addColumn<QString>("expectedName");
    QTest::newRow("selected beats default even for an excluded name")
        << "options" << "selected" << QStringList{"dowser.exe", "PluginDefault.bin", "PluginInfo.bin"}
        << "dowser.exe";
    QTest::newRow("default beats first")
        << "options" << "selected" << QStringList{"PluginFirst.bin", "PluginDefault.bin", "PluginInfo.bin"}
        << "PluginDefault.bin";
    QTest::newRow("selected first beats default")
        << "options" << "first" << QStringList{"PluginFirst.bin", "PluginDefault.bin"} << "PluginFirst.bin";
    QTest::newRow("first when default is missing")
        << "options" << "" << QStringList{"PluginFirst.bin", "PluginInfo.bin"} << "PluginFirst.bin";
    QTest::newRow("launch info when neither default nor first exists")
        << "options" << "" << QStringList{"dowser.exe", "PluginInfo.bin"} << "PluginInfo.bin";
    QTest::newRow("launch info beats persisted even with no plugin options")
        << "empty" << "stored" << QStringList{"PluginInfo.bin"} << "PluginInfo.bin";
    QTest::newRow("no options permits persisted selection")
        << "empty" << "stored" << QStringList{} << "Stored.bin";
    QTest::newRow("unusable options suppress persisted selection but allow marker")
        << "options" << "stored" << QStringList{} << "Marker.bin";
    QTest::newRow("excluded launch info falls through")
        << "excluded" << "stored" << QStringList{"dowser.exe"} << "Marker.bin";
}

void CoreFlowTests::detailsUsePluginLaunchOption()
{
    QFETCH(QString, fixture);
    QFETCH(QString, selectedId);
    QFETCH(QStringList, files);
    QFETCH(QString, expectedName);
    QTemporaryDir install;
    QVERIFY(install.isValid());
    for (const QString& name : files + QStringList{"Stored.bin", "Marker.bin"}) {
        QFile file(install.filePath(name));
        QVERIFY(file.open(QIODevice::WriteOnly));
    }
    QFile marker(install.filePath(".arachnel-steamidra"));
    QVERIFY(marker.open(QIODevice::WriteOnly));
    const QJsonArray options{QJsonObject{{"id", "marker"}, {"path", install.filePath("Marker.bin")}}};
    QVERIFY(marker.write(QJsonDocument(QJsonObject{{"launchOptions", options}}).toJson()) > 0);
    marker.close();

    const QString pluginsRoot = PluginHost::writablePluginsDir();
    QVERIFY(QDir().mkpath(pluginsRoot));
    QTemporaryDir pluginDir(QDir(pluginsRoot).filePath("launch-options-test-XXXXXX"));
    QVERIFY(pluginDir.isValid());
    CoreController core;
    const QString pluginPath = QStringLiteral(CORE_FLOW_TEST_PLUGIN);
    QVERIFY(QFile::copy(pluginPath, pluginDir.filePath(QFileInfo(pluginPath).fileName())));
    QFile manifest(pluginDir.filePath("plugin.json"));
    QVERIFY(manifest.open(QIODevice::WriteOnly));
    const QByteArray manifestJson =
        R"({"id":"boundary-test","name":"Boundary Test","library":"core_flow_test_plugin","apiVersion":4})";
    QCOMPARE(manifest.write(manifestJson), manifestJson.size());
    manifest.close();
    core.m_pluginHost->scan();
    QVERIFY2(core.m_pluginHost->hasPlugin("boundary-test"),
             qPrintable(core.m_pluginHost->lastLoadRejectReason()));

    LibraryGame game;
    game.id = "plugin-launch-option-" + fixture;
    game.title = "Plugin launch fixture";
    game.sourceId = "boundary-test";
    game.installPath = install.path();
    game.selectedLaunchOptionId = selectedId;
    GameLaunchOption stored;
    stored.id = "stored";
    stored.executable = install.filePath("Stored.bin");
    game.launchOptions = {stored};
    core.m_libraryStore.upsertGame(game);
    core.m_library.setGames({game});

    const QVariantMap details = core.catalogFacade()->entryDetails(game.id);
    QCOMPARE(details.value("defaultExecutable").toString(), install.filePath(expectedName));
    QCOMPARE(details.value("defaultExecutableName").toString(), expectedName);
}

void CoreFlowTests::detailsUseMarkerLaunchOption_data()
{
    QTest::addColumn<QString>("markerKind");
    QTest::addColumn<QString>("selectedId");
    QTest::addColumn<QString>("expectedName");
    QTest::newRow("persisted beats marker") << "defaults" << "stored" << "Stored.bin";
    QTest::newRow("selected wins before later defaults") << "defaults" << "first" << "First.bin";
    QTest::newRow("selected wins after defaults") << "defaults" << "legacy" << "Legacy.bin";
    QTest::newRow("last valid default wins") << "defaults" << "" << "LastDefault.bin";
    QTest::newRow("first valid option without a default") << "options" << "missing" << "First.bin";
    QTest::newRow("invalid or excluded options fall back to tree") << "invalid-options" << "excluded" << "Game.exe";
    QTest::newRow("malformed marker falls back to tree") << "malformed" << "" << "Game.exe";
    QTest::newRow("marker path is a directory") << "directory" << "" << "Game.exe";
    QTest::newRow("no marker falls back to tree") << "absent" << "" << "Game.exe";
}

void CoreFlowTests::detailsUseMarkerLaunchOption()
{
    QFETCH(QString, markerKind);
    QFETCH(QString, selectedId);
    QFETCH(QString, expectedName);
    QTemporaryDir install;
    QVERIFY(install.isValid());
    for (const QString& name : {"Game.exe", "Stored.bin", "First.bin", "Default.bin",
                                "LastDefault.bin", "Legacy.bin", "dowser.exe"}) {
        QFile file(install.filePath(name));
        QVERIFY(file.open(QIODevice::WriteOnly));
    }
    const QString markerPath = install.filePath(".arachnel-steamidra");
    if (markerKind == "directory") {
        QVERIFY(QDir().mkdir(markerPath));
    } else if (markerKind != "absent") {
        QFile marker(markerPath);
        QVERIFY(marker.open(QIODevice::WriteOnly));
        if (markerKind == "malformed") {
            QVERIFY(marker.write("{") > 0);
        } else {
            QJsonArray options{
                42,
                QJsonObject{{"id", "empty"}},
                QJsonObject{{"id", "missing"}, {"path", install.filePath("Missing.bin")}, {"isDefault", true}},
                QJsonObject{{"id", "excluded"}, {"path", install.filePath("dowser.exe")}, {"isDefault", true}},
            };
            if (markerKind != "invalid-options") {
                const bool defaults = markerKind == "defaults";
                options.append(QJsonObject{{"id", "first"}, {"path", install.filePath("First.bin")},
                                           {"executable", install.filePath("Legacy.bin")}});
                options.append(QJsonObject{{"id", "default"}, {"path", install.filePath("Default.bin")},
                                           {"isDefault", defaults}});
                options.append(QJsonObject{{"id", "last"}, {"path", install.filePath("LastDefault.bin")},
                                           {"isDefault", defaults}});
                options.append(QJsonObject{{"id", "legacy"}, {"executable", install.filePath("Legacy.bin")}});
            }
            QVERIFY(marker.write(QJsonDocument(QJsonObject{{"launchOptions", options}}).toJson()) > 0);
        }
    }

    LibraryGame game;
    game.id = "marker-launch-option-game";
    game.title = "Game";
    game.installPath = install.path();
    game.selectedLaunchOptionId = selectedId;
    GameLaunchOption stored;
    stored.id = "stored";
    stored.executable = install.filePath("Stored.bin");
    game.launchOptions = {stored};
    CoreController core;
    core.m_libraryStore.upsertGame(game);
    core.m_library.setGames({game});

    const QVariantMap details = core.catalogFacade()->entryDetails(game.id);
    QCOMPARE(details.value("defaultExecutable").toString(), install.filePath(expectedName));
    QCOMPARE(details.value("defaultExecutableName").toString(), expectedName);
}

void CoreFlowTests::detailsEnrichMedia()
{
    const QDir appData(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation));
    QVERIFY(QDir().mkpath(appData.absolutePath()));
    QFile cache(appData.filePath("metadata-cache.json"));
    QVERIFY(cache.open(QIODevice::WriteOnly | QIODevice::NewOnly));
    const QByteArray metadataJson = R"({
        "_version": 2,
        "Details fixture": {
            "description": "Cached description",
            "screenshotUrls": ["https://cache.example/shot.jpg"],
            "trailerUrl": "https://cache.example/trailer.mp4",
            "trailerThumbnailUrl": "https://cache.example/trailer.jpg"
        }
    })";
    QCOMPARE(cache.write(metadataJson), metadataJson.size());
    cache.close();
    CoreController core;
    QVERIFY(cache.remove());

    CatalogEntry entry;
    entry.id = "details-media-game";
    entry.title = "Catalog title";
    entry.sourceId = "freetp";
    entry.description = "Catalog description";
    entry.coverUrl = "https://catalog.example/cover.jpg";
    entry.sizeLabel = "5 GB";
    entry.sourcePageUrl = "https://catalog.example/game";
    entry.steamAppId = "12345";
    entry.version = "Catalog version";
    entry.uploadDate = "2026-01-02";
    entry.installKind = InstallKind::BundledFix;
    entry.genreBits = genreBitsFromTokens({"Action"});
    entry.screenshotUrls = {"https://catalog.example/shot.jpg"};
    entry.trailerUrl = "https://catalog.example/trailer.mp4";
    entry.trailerThumbnailUrl = "https://catalog.example/trailer.jpg";
    core.m_catalogCache = {entry};
    core.m_catalogIdToCacheIndex.insert(entry.id, 0);

    const QVariantMap catalog = core.catalogFacade()->entryDetails(entry.id);
    QCOMPARE(catalog.value("title").toString(), entry.title);
    QCOMPARE(catalog.value("sourceWebsiteUrl").toString(), QString("https://freetp.org/"));
    QCOMPARE(catalog.value("steamStoreUrl").toString(), QString("https://store.steampowered.com/app/12345/"));

    LibraryGame game;
    game.id = entry.id;
    game.title = "Details fixture";
    game.sourceId = "freetp";
    game.version = "Installed version";
    game.installKind = InstallKind::PortableArchive;
    game.description = "Library description";
    game.genres = "Library genres";
    core.m_library.setGames({game});
    const QVariantMap merged = core.catalogFacade()->entryDetails(game.id);
    QCOMPARE(merged.value("title").toString(), game.title);
    QCOMPARE(merged.value("version").toString(), game.version);
    QCOMPARE(merged.value("description").toString(), game.description);
    QCOMPARE(merged.value("genres").toString(), game.genres);
    QCOMPARE(merged.value("installKind").toInt(), static_cast<int>(game.installKind));
    QCOMPARE(merged.value("installKindLabel").toString(), installKindLabel(game.installKind));
    for (const QString& key : {"coverUrl", "sizeLabel", "uploadDate", "sourcePageUrl", "steamAppId",
                               "screenshotUrls", "trailerUrl", "trailerThumbnailUrl"}) {
        QVERIFY2(catalog.contains(key), qPrintable(key));
        QCOMPARE(merged.value(key), catalog.value(key));
    }

    game.description.clear();
    game.genres.clear();
    core.m_library.setGames({game});
    const QVariantMap catalogFallback = core.catalogFacade()->entryDetails(game.id);
    QCOMPARE(catalogFallback.value("description").toString(), entry.description);
    QCOMPARE(catalogFallback.value("genres").toString(), QString("Action"));

    game.id = "details-metadata-only-game";
    core.m_library.setGames({game});
    const QVariantMap metadata = core.catalogFacade()->entryDetails(game.id);
    QCOMPARE(metadata.value("description").toString(), QString("Cached description"));
    QCOMPARE(metadata.value("screenshotUrls").toStringList(), QStringList{"https://cache.example/shot.jpg"});
    QCOMPARE(metadata.value("trailerUrl").toString(), QString("https://cache.example/trailer.mp4"));
    QCOMPARE(metadata.value("trailerThumbnailUrl").toString(), QString("https://cache.example/trailer.jpg"));
    QVERIFY(!metadata.contains("steamStoreUrl"));
    QVERIFY(!metadata.contains("addonCount"));

    const QVariantMap unknown = core.catalogFacade()->entryDetails("details-unknown-game");
    QVERIFY(!unknown.contains("title"));
    QVERIFY(!unknown.contains("description"));
    QVERIFY(!unknown.contains("screenshotUrls"));
    QVERIFY(!unknown.contains("downloadPath"));
    QVERIFY(unknown.contains("sourceWebsiteUrl"));
    QCOMPARE(unknown.value("installed"), QVariant(false));
}

void CoreFlowTests::detailsCountCatalogAddons_data()
{
    QTest::addColumn<QString>("sourceId");
    QTest::addColumn<bool>("hasValidSteamAddons");
    QTest::addColumn<int>("relayCount");
    QTest::addColumn<int>("expectedCount");
    QTest::newRow("other sources count all addons") << "freetp" << true << 9 << 4;
    QTest::newRow("steamidra counts only store DLC and addons") << "steamidra" << true << 9 << 2;
    QTest::newRow("steamidra falls back to relay count") << "steamidra" << false << 9 << 9;
    QTest::newRow("steamidra with no selectable addons") << "steamidra" << false << 0 << 0;
}

void CoreFlowTests::detailsCountCatalogAddons()
{
    QFETCH(QString, sourceId);
    QFETCH(bool, hasValidSteamAddons);
    QFETCH(int, relayCount);
    QFETCH(int, expectedCount);
    CatalogEntry entry;
    entry.id = "details-addons-game";
    entry.sourceId = sourceId;
    entry.dlcCount = relayCount;
    entry.hasWorkshop = true;
    entry.hasDrm = true;
    entry.genreBits = genreBitsFromTokens({"Action"});
    CatalogComponent nonStore;
    nonStore.id = "steam-123-fix.zip";
    CatalogComponent wrongKind;
    wrongKind.id = "steam-124";
    wrongKind.kind = CatalogItemKind::Game;
    entry.addons = {nonStore, wrongKind};
    if (hasValidSteamAddons) {
        CatalogComponent dlc;
        dlc.id = "steam-125";
        CatalogComponent addon;
        addon.id = "steam-126";
        addon.kind = CatalogItemKind::Addon;
        entry.addons.append(dlc);
        entry.addons.append(addon);
    }

    CoreController core;
    core.m_catalogCache = {entry};
    core.m_catalogIdToCacheIndex.insert(entry.id, 0);
    // Exercise the catalog hook independently of the catalog model's map.
    core.m_catalog.bindSource(nullptr);
    core.m_catalog.setExtraEntryLookup({});
    LibraryGame game;
    game.id = entry.id;
    game.title = "Add-on fixture";
    core.m_library.setGames({game});
    const QVariantMap details = core.catalogFacade()->entryDetails(game.id);
    QCOMPARE(details.value("addonCount").toInt(), expectedCount);
    QCOMPARE(details.value("hasAddons"), QVariant(expectedCount > 0));
    QCOMPARE(details.value("hasWorkshop"), QVariant(true));
    QCOMPARE(details.value("hasDrm"), QVariant(true));
    QCOMPARE(details.value("genres").toString(), QString("Action"));
}

void CoreFlowTests::detailsReportInstallState_data()
{
    QTest::addColumn<QString>("state");
    QTest::addColumn<int>("installKind");
    QTest::addColumn<bool>("hasFix");
    QTest::addColumn<bool>("fixRelevant");
    QTest::newRow("playable and plain") << "playable" << int(InstallKind::PortableArchive) << false << false;
    QTest::newRow("playable with on-disk fix") << "playable" << int(InstallKind::PortableArchive) << true << true;
    QTest::newRow("missing install with bundled fix") << "missing" << int(InstallKind::BundledFix) << false << true;
    QTest::newRow("empty install path with downloadable fix") << "unset" << int(InstallKind::FixDownload) << false << true;
}

void CoreFlowTests::detailsReportInstallState()
{
    QFETCH(QString, state);
    QFETCH(int, installKind);
    QFETCH(bool, hasFix);
    QFETCH(bool, fixRelevant);
    QTemporaryDir files;
    QVERIFY(files.isValid());
    LibraryGame game;
    game.id = "details-install-state-game";
    game.title = "Game";
    game.installKind = static_cast<InstallKind>(installKind);
    if (state != "unset")
        game.installPath = files.filePath("game");
    const bool playable = state == "playable";
    const QString executableName = "Game.exe";
    const QString executablePath = QDir(game.installPath).filePath(executableName);
    if (playable) {
        QVERIFY(QDir().mkpath(game.installPath));
        for (const QString& name : {"Game.exe", "Game.exe.steamstub-bak"}) {
            QFile file(QDir(game.installPath).filePath(name));
            QVERIFY(file.open(QIODevice::WriteOnly));
        }
        game.downloadPath = files.filePath("library-download");
    }
    if (hasFix) {
        QFile fix(QDir(game.installPath).filePath("OnlineFix.ini"));
        QVERIFY(fix.open(QIODevice::WriteOnly));
    }
    CoreController core;
    core.m_libraryStore.upsertGame(game);
    core.m_library.setGames({game});
    JobEntry job;
    job.id = "details-install-state-job";
    job.entryId = game.id;
    job.status = "completed";
    job.savePath = files.filePath("job-download");
    core.m_jobStore.upsertJob(job);

    const QVariantMap details = core.catalogFacade()->entryDetails(game.id);
    QCOMPARE(details.value("downloadPath").toString(), playable ? game.downloadPath : job.savePath);
    QCOMPARE(details.value("installed"), QVariant(playable));
    QCOMPARE(details.value("installUnavailable"), QVariant(state == "missing"));
    QCOMPARE(details.value("onlineFixPresent"), QVariant(hasFix));
    QCOMPARE(details.value("onlineFixRelevant"), QVariant(fixRelevant));
    QCOMPARE(details.value("onlineFixPackageBackup"), QVariant(false));
    QCOMPARE(details.value("unsteamPresent"), QVariant(false));
    QCOMPARE(details.value("steamlessApplied"), QVariant(playable));
    if (playable) {
        QCOMPARE(details.value("defaultExecutable").toString(), executablePath);
        QCOMPARE(details.value("defaultExecutableName").toString(), executableName);
    } else {
        QVERIFY(!details.contains("defaultExecutable"));
        QVERIFY(!details.contains("defaultExecutableName"));
    }
}

void CoreFlowTests::detailsWithOptionalServicesAbsent()
{
    QTemporaryDir install;
    QVERIFY(install.isValid());
    LibraryGame game;
    game.id = "details-no-services-game";
    game.title = "Bare install";
    game.installPath = install.path();
    LibraryModel library;
    library.setGames({game});
    CatalogModel catalog;
    LibraryStore store;
    store.upsertGame(game);
    JobStore jobs;
    LibraryController controller(&library, &catalog, &store, &jobs, nullptr, nullptr, nullptr, {});

    const QVariantMap details = controller.entryDetails(game.id);
    QCOMPARE(details.value("title").toString(), game.title);
    QCOMPARE(details.value("installed"), QVariant(false));
    QCOMPARE(details.value("installUnavailable"), QVariant(false));
    QVERIFY(details.value("downloadPath").toString().isEmpty());
    QVERIFY(!details.contains("sourceWebsiteUrl"));
    QVERIFY(!details.contains("screenshotUrls"));
    QVERIFY(!details.contains("defaultExecutable"));
    QVERIFY(!details.contains("defaultExecutableName"));
}

void CoreFlowTests::clearRunning_data()
{
    QTest::addColumn<int>("exitCode");
    QTest::addColumn<bool>("sawGame");
    QTest::addColumn<bool>("userStopped");
    QTest::addColumn<bool>("suppress");
    QTest::addColumn<bool>("captureCrash");
    QTest::addColumn<bool>("fallback");
    QTest::addColumn<bool>("cleanQuit");
    QTest::newRow("clean exit") << 0 << true << false << false << false << false << true;
    QTest::newRow("exit before game seen") << 0 << false << false << false << false << false << false;
    QTest::newRow("user stop") << -1 << true << true << true << false << false << true;
    QTest::newRow("crash in capture") << 0 << true << true << false << true << false << false;
    QTest::newRow("early Online Fix exit") << 1 << true << false << false << false << true << false;
    // A Windows crash status arrives negative and is logged in hex. During a user stop it
    // still counts as a clean quit: stopping a game can end it with any code.
    QTest::newRow("signed Windows crash code") << static_cast<int>(0xC0000005u)
        << true << true << false << false << false << true;
    // Suppression hides the session-end prompt only; the launch log keeps the quick-exit line.
    QTest::newRow("suppressed prompt") << 1 << true << false << true << false << false << false;
}

void CoreFlowTests::clearRunning()
{
    QFETCH(int, exitCode);
    QFETCH(bool, sawGame);
    QFETCH(bool, userStopped);
    QFETCH(bool, suppress);
    QFETCH(bool, captureCrash);
    QFETCH(bool, fallback);
    QFETCH(bool, cleanQuit);
    QStringList events;
    LibraryGame game;
    game.id = QStringLiteral("clear-running-%1").arg(QString::fromLatin1(QTest::currentDataTag()));
    qint64 credited = -1;
    LaunchController::Hooks hooks;
    hooks.playtimeProgress = [&](const QString& id, qint64 delta, qint64 total, bool ended) {
        QCOMPARE(id, game.id);
        QVERIFY(ended);
        QCOMPARE(delta, total);
        credited = total;
        events.append("playtime");
    };
    hooks.setOnlineFixEnabled = [&](const QString& id, bool enabled) {
        QCOMPARE(id, game.id);
        QVERIFY(!enabled);
        events.append("fallback");
    };
    LaunchController controller(nullptr, nullptr, nullptr, nullptr, nullptr, std::move(hooks));
    QSignalSpy ended(&controller, &LaunchController::launchSessionEnded);
    controller.markRunning(game, 0, fallback, {});
    controller.m_sawGameExecutable = sawGame;
    controller.m_userStopped = userStopped;
    if (captureCrash) {
        QFile capture(controller.launchLogFilePath());
        QVERIFY(QDir().mkpath(QFileInfo(capture).absolutePath()));
        QVERIFY(capture.open(QIODevice::WriteOnly));
        QCOMPARE(capture.write("Fatal error"), 11);
    }
    connect(&controller, &LaunchController::runningGameChanged, this, [&] {
        QVERIFY(!controller.gameRunning());
        QVERIFY(!controller.m_timer->isActive());
        events.append("changed");
    });
    connect(&controller, &LaunchController::launchSessionEnded, this, [&] { events.append("ended"); });

    QTest::qSleep(10); // Make credited playtime distinguishable from discarded playtime.
    controller.clearRunning(true, suppress, exitCode);
    controller.clearRunning(true, suppress, exitCode);
    QCOMPARE(events, (QStringList{"playtime", "changed", "ended"}));
    QCOMPARE(ended.size(), 1);
    const auto result = ended.first();
    QCOMPARE(result.at(0).toString(), game.id);
    QVERIFY(result.at(1).toLongLong() > 0);
    QCOMPARE(credited, cleanQuit ? result.at(1).toLongLong() : 0);
    QCOMPARE(result.at(2).toBool(), suppress || fallback || cleanQuit);
    QCOMPARE(controller.m_launchLogLines.contains("Stopped by the user"), cleanQuit);
    QCOMPARE(controller.m_launchLogLines.join('\n').contains("Exited quickly."), !cleanQuit);
    if (exitCode == -1)
        QVERIFY(controller.m_launchLogLines.contains("Game process exited (code n/a)"));
    else if (exitCode < 0)
        QVERIFY(controller.m_launchLogLines.contains("Game process exited (code 0xC0000005)"));
    if (fallback)
        QTRY_COMPARE(events.last(), QStringLiteral("fallback"));
}

void CoreFlowTests::pollRunningGame()
{
    LibraryGame game;
    game.id = "poll-running-test";
    LaunchController controller(nullptr, nullptr, nullptr, nullptr, nullptr, {});
    QSignalSpy ended(&controller, &LaunchController::launchSessionEnded);
    controller.pollRunningGame();
    QCOMPARE(ended.size(), 0);

    WineErrorWatchHints hints;
    const QFileInfo image(QCoreApplication::applicationFilePath());
    hints.installPath = image.absolutePath();
    hints.executableName = image.fileName();
    controller.markRunning(game, QCoreApplication::applicationPid(), true, hints);
    controller.m_timer->stop();
    const int fastInterval = controller.m_timer->interval();
    QFile capture(controller.launchLogFilePath());
    QVERIFY(QDir().mkpath(QFileInfo(capture).absolutePath()));
    QVERIFY(capture.open(QIODevice::WriteOnly));
    QCOMPARE(capture.write("prefix Self-protection "), 23);
    capture.close();
    controller.pollRunningGame();
    QVERIFY(controller.m_sawGameExecutable);
    QVERIFY(!controller.m_selfProtectionHandled);
    QCOMPARE(controller.m_selfProtectionScanOffset, 23);
    QVERIFY(capture.open(QIODevice::Append));
    QCOMPARE(capture.write("failed"), 6);
    capture.close();
    controller.pollRunningGame();
    QVERIFY(controller.m_selfProtectionHandled);
    QCOMPARE(controller.m_selfProtectionScanOffset, 29);
    QVERIFY(controller.gameRunning());
    QCOMPARE(ended.size(), 0);

    controller.m_onlineFixWatchUntil = QDateTime::currentDateTime().addSecs(-1);
    controller.pollRunningGame();
    QVERIFY(!controller.m_watchingOnlineFix);
    QVERIFY(controller.m_timer->interval() > fastInterval);
    QVERIFY(controller.gameRunning());

    constexpr int missingPid = std::numeric_limits<int>::max();
    controller.markRunning(game, missingPid, false, hints);
    controller.m_timer->stop();
    controller.pollRunningGame();
    QCoreApplication::processEvents();
    QCOMPARE(ended.size(), 0); // The matching game image outlives its wrapper.

    controller.markRunning(game, missingPid, false, {});
    controller.m_timer->stop();
    controller.pollRunningGame();
    QVERIFY(controller.gameRunning()); // Exit cleanup is queued, never inline.
    QTRY_COMPARE(ended.size(), 1);
    QVERIFY(!controller.gameRunning());
}

void CoreFlowTests::downloadCompletion()
{
    QTemporaryDir files;
    QVERIFY(files.isValid());
    CoreController controller;
    const QString sourceId = "completion-test-source";
    const QString installPath = files.filePath("game");
    const QString libraryPath = files.filePath("library");
    QVERIFY(QDir().mkpath(installPath));
    QVERIFY(QDir().mkpath(files.filePath("game-other")));
    QFile outsideArtifact(files.filePath("game-other/payload"));
    QVERIFY(outsideArtifact.open(QIODevice::WriteOnly));
    outsideArtifact.close();
    QFile insideArtifact(files.filePath("game/payload"));
    QVERIFY(insideArtifact.open(QIODevice::WriteOnly));
    insideArtifact.close();
    controller.m_settings.storageLibraries()->setLibraries({{"test-library", "Test", libraryPath, true}});

    const auto finish = [&](const JobEntry& job, const QString& artifact) {
        emit controller.m_jobOrchestrator->downloadCompleted(
            job.id, job.entryId, job.sourceId, artifact, job.kind, job.libraryId);
    };
    JobEntry job;
    job.id = "completion-test-job";
    job.entryId = "completion-test-game";
    job.sourceId = sourceId;
    job.libraryId = "test-library";
    job.title = "Downloading Fixture";
    job.status = "completed";
    const auto seed = [&] {
        controller.m_jobStore.upsertJob(job);
        controller.m_jobs.setJobs({job});
    };
    finish(job, {});
    QCOMPARE(controller.userNotice(), QStringLiteral("Could not find game to install: completion-test-game"));

    job.parentEntryId = "completion-test-parent";
    seed();
    finish(job, {});
    QCOMPARE(controller.userNotice(), QStringLiteral("Game not found for add-on"));
    CatalogEntry parent;
    parent.id = job.parentEntryId;
    controller.m_catalogCache = {parent};
    controller.m_catalogIdToCacheIndex.insert(parent.id, 0);
    finish(job, {});
    QCOMPARE(controller.userNotice(), QStringLiteral("Add-on not found in catalog"));
    controller.m_catalogCache[0].addons.append(CatalogComponent{});
    controller.m_catalogCache[0].addons[0].id = job.entryId;
    const int noticeSerial = controller.userNoticeSerial();
    finish(job, {});
    QCOMPARE(controller.userNoticeSerial(), noticeSerial);
    QVERIFY(!controller.m_libraryStore.gameById(job.entryId));

    job.parentEntryId.clear();
    seed();
    finish(job, outsideArtifact.fileName());
    const auto* game = controller.m_libraryStore.gameById(job.entryId);
    QVERIFY(game);
    QCOMPARE(game->title, QStringLiteral("Fixture"));
    QVERIFY(game->installPath.isEmpty());
    QCOMPARE(controller.m_jobStore.jobById(job.id)->detail,
             QStringLiteral("Download complete - install manually"));

    LibraryGame installed = *game;
    installed.installPath = installPath;
    installed.version = "1";
    controller.m_libraryStore.upsertGame(installed);
    job.expectedVersion = "2";
    seed();
    finish(job, outsideArtifact.fileName());
    QCOMPARE(controller.m_libraryStore.gameById(job.entryId)->version, QStringLiteral("1"));
    QVERIFY(outsideArtifact.exists());
    finish(job, insideArtifact.fileName());
    QCOMPARE(controller.m_libraryStore.gameById(job.entryId)->version, QStringLiteral("2"));
    QVERIFY(hasInstallMarker(installPath));

    job.pluginDownload = true;
    job.parentEntryId = "missing-parent"; // Plugin-owned completion takes precedence.
    job.kind = JobKind::Update;
    job.savePath = files.filePath("plugin-download");
    job.expectedVersion = "3";
    job.expectedUploadDate = "2026-01-01";
    job.expectedSteamAppId = "123";
    seed();
    QStringList pluginNotices;
    const auto watchNotices = connect(&controller, &CoreController::userNoticeChanged, this,
                                      [&] { pluginNotices.append(controller.userNotice()); });
    finish(job, installPath);
    disconnect(watchNotices);
    game = controller.m_libraryStore.gameById(job.entryId);
    QVERIFY(game);
    QCOMPARE(game->version, job.expectedVersion);
    QCOMPARE(game->uploadDate, job.expectedUploadDate);
    QCOMPARE(game->steamAppId, job.expectedSteamAppId);
    QCOMPARE(controller.m_jobStore.jobById(job.id)->detail, QStringLiteral("Installed"));
    // The missing parent is never looked up. (Linux posts its own platform notices
    // after an install, so the notice count is not compared here.)
    for (const QString& notice : pluginNotices)
        QVERIFY2(!notice.contains(QStringLiteral("not found")), qPrintable(notice));

    job.kind = JobKind::Verify;
    seed();
    finish(job, installPath);
    QCOMPARE(controller.userNotice(), QStringLiteral("Files verified: Fixture"));
    QCOMPARE(controller.m_jobStore.jobById(job.id)->detail, QStringLiteral("Files verified"));

    job.entryId = "completion-test-weak-markers";
    job.kind = JobKind::Update;
    job.expectedVersion.clear();
    job.expectedUploadDate.clear();
    seed();
    QStringList notices;
    connect(&controller, &CoreController::userNoticeChanged, this,
            [&] { notices.append(controller.userNotice()); });
    finish(job, installPath);
    // The catalog refresh posts a notice only when it fails, and then that error replaces
    // the incomplete-version notice; the update still commits.
    // Linux adds platform notices of its own, so check order rather than the whole list.
    const int incomplete = notices.indexOf(
        "Update finished, but version info is incomplete. "
        "Refresh the catalog and update again if the chip stays.");
    const int refresh = notices.indexOf("No catalog URL configured for source completion-test-source");
    QVERIFY2(incomplete >= 0 && refresh > incomplete, qPrintable(notices.join(" | ")));
    QVERIFY(controller.m_libraryStore.gameById(job.entryId));
    QCOMPARE(controller.m_jobStore.jobById(job.id)->detail, QStringLiteral("Installed"));
}

static void loadInstallPlugin(PluginHost* host, const QTemporaryDir& pluginDir)
{
    QVERIFY(pluginDir.isValid());
    const QString pluginLibrary = QStringLiteral(CORE_FLOW_TEST_PLUGIN);
    QVERIFY(QFile::copy(pluginLibrary, pluginDir.filePath(QFileInfo(pluginLibrary).fileName())));
    QFile manifest(pluginDir.filePath("plugin.json"));
    QVERIFY(manifest.open(QIODevice::WriteOnly));
    QVERIFY(manifest.write(R"({"id":"boundary-test","name":"Boundary Test","library":"core_flow_test_plugin","apiVersion":4})") > 0);
    manifest.close();
    host->scan();
    QVERIFY2(host->hasPlugin("boundary-test"), qPrintable(host->lastLoadRejectReason()));
}

void CoreFlowTests::artifactInstall_data()
{
    QTest::addColumn<bool>("session");
    QTest::addColumn<QString>("gameFile");
    QTest::addColumn<QString>("addonFile");
    QTest::newRow("standalone success") << false << QString("payload") << QString("addon");
    QTest::newRow("session waits then succeeds") << true << QString("payload") << QString("addon");
    QTest::newRow("terminal download without artifact") << true << QString("payload") << QString("missing");
    QTest::newRow("addon without its own job") << false << QString("payload") << QString("untracked");
    QTest::newRow("game failure") << true << QString("bad-game") << QString("addon");
    QTest::newRow("session addon failure") << true << QString("payload") << QString("bad-addon");
    QTest::newRow("standalone addon failure") << false << QString("payload") << QString("bad-addon");
}

void CoreFlowTests::artifactInstall()
{
    QFETCH(bool, session);
    QFETCH(QString, gameFile);
    QFETCH(QString, addonFile);
    QTemporaryDir files;
    QVERIFY(files.isValid());
    const QString source = "boundary-test";
    const QString pluginsRoot = PluginHost::writablePluginsDir();
    QVERIFY(QDir().mkpath(pluginsRoot));
    QTemporaryDir pluginDir(QDir(pluginsRoot).filePath("install-test-XXXXXX"));
    CoreController core;
    loadInstallPlugin(core.m_pluginHost, pluginDir);
    core.m_settings.storageLibraries()->setLibraries({{"lib", "Test", files.path(), true}});
    CatalogComponent addon;
    addon.id = "extra";
    addon.title = "Extra";
    addon.downloadUrl = "https://example.invalid/addon.zip";
    CatalogEntry entry;
    entry.id = "artifact-game";
    entry.title = "Game";
    entry.version = "2";
    entry.addons = {addon};
    JobEntry base;
    base.id = "base-job";
    base.entryId = entry.id;
    base.status = "completed";
    base.expectedVersion = "1";
    JobEntry child;
    child.id = "addon-job";
    child.entryId = addon.id;
    child.parentEntryId = entry.id;
    child.status = addonFile == "missing" ? "cancelled" : "paused";
    if (addonFile == "untracked")
        child.parentEntryId = "other-game";
    core.m_jobStore.upsertJob(base);
    core.m_jobStore.upsertJob(child);
    core.m_jobs.setJobs({base, child});
    core.m_libraryStore.setGames({});
    const auto drain = [&] {
        core.m_pluginHost->waitForInFlightPluginWorkers();
        QCoreApplication::sendPostedEvents(QCoreApplication::instance(), QEvent::MetaCall);
    };
    QStringList notices, manual, installed;
    bool available = !session;
    InstallSessionService::Hooks hooks;
    hooks.showNotice = [&](const QString& text, bool visible) { QVERIFY(visible); notices << text; };
    hooks.findCatalogEntry = [&](const QString&) { return &entry; };
    hooks.findCatalogAddon = [&](const CatalogEntry&, const QString& id) {
        return id == addon.id ? &addon : nullptr;
    };
    hooks.offerManualInstall = [&](const JobEntry& job) { manual << job.id; };
    hooks.isAddonInstalled = [&](const QString&, const QString& id) { return installed.contains(id); };
    hooks.addonArtifactPath = [&](const QString&, const QString&) {
        return available ? files.filePath(addonFile) : QString();
    };
    hooks.markAddonInstalled = [&](const QString&, const QString& id, const QString&) { installed << id; };
    hooks.sourceNameForId = [&](const QString&) { return source; };
    hooks.metadataSteamAppIdForTitle = [](const QString&) { return QString("42"); };
    hooks.findGameExecutable = [](const QString&, const QString&) { return QString(); };
    hooks.fillProtonInstallFields = [](auto&&...) {};
    hooks.syncCatalogInstallKind = [](auto&&...) {};
    hooks.syncLibrary = hooks.recalculateLibraryUpdates = hooks.reconcileJobInstallState = [] {};
    hooks.gameCommitted = [](const LibraryGame&) {};
    auto makeService = [&](InstallAnalyzer* analyzer) {
        return InstallSessionService(&core.m_settings, &core.m_libraryStore, &core.m_jobStore,
            &core.m_jobs, core.m_jobOrchestrator, core.m_pluginHost, analyzer, core.m_protonManager,
            nullptr, hooks);
    };
    auto unavailable = makeService(nullptr);
    unavailable.startPluginInstall(entry, source, {}, JobKind::Download);
    unavailable.startPluginInstall(entry, source, {}, JobKind::Download, {}, base.id);
    unavailable.startPluginInstall(entry, source, {}, JobKind::Download, {}, "absent");
    unavailable.startPluginAddonInstall(entry, addon, source, {});
    QCOMPARE(manual, QStringList{base.id});
    QCOMPARE(notices, (QStringList{"Can't install Game - install a plugin for this source", "Install the game first"}));
    auto service = makeService(core.m_installAnalyzer);
    if (session)
        service.beginInstallSession(entry.id, base.id, source, {"bundled", addon.id});
    service.advanceInstallSession(entry.id);
    QVERIFY(installed.isEmpty());
    const QString target = core.m_settings.gameDirFor("lib", entry.id);
    QVERIFY(QDir().mkpath(target));
    QFile payload(files.filePath(gameFile));
    QVERIFY(payload.open(QIODevice::WriteOnly));
    payload.close();
    const auto start = [&] {
        service.startPluginInstall(entry, source, payload.fileName(), session ? JobKind::Update : JobKind::Download, {}, base.id);
    };
    start();
    QCOMPARE(core.m_jobStore.jobById(base.id)->detail, session ? "Installing (1/3) - Game" : "Installing…");
    start();
    QCOMPARE(notices.last(), "Installation of Game is already in progress");
    drain();
    if (gameFile == "bad-game") {
        QCOMPARE(core.m_jobStore.jobById(base.id)->status, "failed");
        QCOMPARE(core.m_jobStore.jobById(base.id)->detail, "Install failed: broken game");
        QCOMPARE(notices.last(), "Install failed for Game: broken game");
        QCOMPARE(manual, (QStringList{base.id, base.id}));
        QVERIFY(!core.m_libraryStore.gameById(entry.id));
        return;
    }
    const auto* game = core.m_libraryStore.gameById(entry.id);
    QVERIFY(game);
    QCOMPARE(game->version, "1");
    QCOMPARE(game->steamAppId, "42");
    QVERIFY(hasInstallMarker(target));
    QCOMPARE(notices.last(), session ? "Update installed: Game" : "Installed: Game");
    if (addonFile == "missing") {
        QCOMPARE(installed, QStringList{"bundled"});
        QCOMPARE(core.m_jobStore.jobById(base.id)->detail, "Installed");
        QCOMPARE(core.m_jobStore.jobById(child.id)->status, "cancelled");
        return;
    }
    if (session) {
        QCOMPARE(installed, QStringList{"bundled"});
        QCOMPARE(core.m_jobStore.jobById(base.id)->detail, "Installing (3/3) - Extra");
        available = true;
        service.advanceInstallSession(entry.id);
    }
    if (addonFile == "untracked")
        QCOMPARE(core.m_jobStore.jobById(base.id)->detail, "Installed");
    else
        QCOMPARE(core.m_jobStore.jobById(child.id)->detail, "Installing add-on…");
    service.startPluginAddonInstall(entry, addon, source, {});
    QCOMPARE(notices.last(), "Add-on installation is already in progress");
    drain();
    const bool success = addonFile != "bad-addon";
    QCOMPARE(installed.contains(addon.id), success);
    QCOMPARE(notices.last(), success ? "Add-on installed: Extra" : "Add-on install failed for Extra: ");
    // A failed add-on shows on its own job; the game's job still says the game installed.
    for (const QString& id : {child.id, base.id}) {
        if (id == child.id && addonFile == "untracked") {
            QCOMPARE(core.m_jobStore.jobById(id)->status, "paused");
            continue;
        }
        QCOMPARE(core.m_jobStore.jobById(id)->status, "completed");
        QCOMPARE(core.m_jobStore.jobById(id)->detail, success || id == base.id ? "Installed" : "Install failed");
    }
    std::optional<bool> reported;
    service.startPluginAddonInstall(entry, addon, source, files.filePath(addonFile), base.id,
                                    [&](bool ok) { reported = ok; });
    if (addonFile == "untracked")
        QCOMPARE(core.m_jobStore.jobById(base.id)->detail, "Installing add-on…");
    drain();
    QCOMPARE(reported, std::optional<bool>(success));
    if (addonFile == "untracked") {
        // With no job of its own, the add-on's failure shows on the game's job.
        service.startPluginAddonInstall(entry, addon, source, files.filePath("bad-addon"), base.id);
        drain();
        QCOMPARE(core.m_jobStore.jobById(base.id)->detail, "Install failed");
    }
    service.startPluginAddonInstall(entry, addon, "absent", {});
    QCOMPARE(notices.last(), "Plugin not found for absent - install it in Settings → Plugins");
}

void CoreFlowTests::pluginProgress_data()
{
    constexpr qint64 MB = 1024 * 1024;
    // before: status, progress, bytes, cached estimate (-1 none), speed sample bytes (-1 none), sample rate
    // tick:   percent, bytes, total, rate, status, detail
    // after:  status, progress, bytes, total, detail, cached estimate (-1 none), speed sample kept
    QTest::addColumn<QString>("status");
    QTest::addColumn<int>("progress");
    QTest::addColumn<qint64>("bytes");
    QTest::addColumn<qint64>("estimate");
    QTest::addColumn<qint64>("sampleBytes");
    QTest::addColumn<int>("sampleRate");
    QTest::addColumn<int>("inPercent");
    QTest::addColumn<qint64>("inBytes");
    QTest::addColumn<qint64>("inTotal");
    QTest::addColumn<int>("inRate");
    QTest::addColumn<QString>("inStatus");
    QTest::addColumn<QString>("inDetail");
    QTest::addColumn<QString>("outStatus");
    QTest::addColumn<int>("outProgress");
    QTest::addColumn<qint64>("outBytes");
    QTest::addColumn<qint64>("outTotal");
    QTest::addColumn<QString>("outDetail");
    QTest::addColumn<qint64>("outEstimate");
    QTest::addColumn<bool>("outSample");

    QTest::newRow("finished job ignored") << "completed" << 0 << 0ll << -1ll << -1ll << 0
        << 50 << MB << 4 * MB << 0 << "" << ""
        << "completed" << 0 << 0ll << 0ll << "before" << -1ll << false;
    QTest::newRow("starting becomes downloading") << "starting" << 0 << 0ll << -1ll << -1ll << 0
        << 10 << 0ll << 0ll << 0 << "" << ""
        << "downloading" << 10 << 0ll << 0ll << "before" << -1ll << false;
    QTest::newRow("plugin status and detail") << "downloading" << 0 << 0ll << -1ll << -1ll << 0
        << 0 << 0ll << 0ll << 0 << "installing" << "Unpacking"
        << "installing" << 0 << 0ll << 0ll << "Unpacking" << -1ll << false;
    QTest::newRow("paused ignores late downloading tick") << "paused" << 0 << 0ll << -1ll << MB << 0
        << 0 << MB << 4 * MB << 100000 << "downloading" << ""
        << "paused" << 25 << MB << 4 * MB << "1.0 MB / 4.0 MB" << 4 * MB << false;
    QTest::newRow("paused without bytes") << "paused" << 0 << 0ll << -1ll << -1ll << 0
        << 0 << 0ll << 0ll << 0 << "" << ""
        << "paused" << 0 << 0ll << 0ll << "Paused" << -1ll << false;
    QTest::newRow("explicit total keeps plugin percent") << "downloading" << 0 << 0ll << -1ll << -1ll << 0
        << 40 << MB << 4 * MB << 0 << "" << ""
        << "downloading" << 40 << MB << 4 * MB << "1.0 MB / 4.0 MB" << 4 * MB << true;
    QTest::newRow("plugin rate and eta") << "downloading" << 0 << 0ll << -1ll << -1ll << 0
        << 50 << 2 * MB << 4 * MB << int(MB) << "" << ""
        << "downloading" << 50 << 2 * MB << 4 * MB << "2.0 MB / 4.0 MB · 1.0 MB/s · ETA 2 s" << 4 * MB << true;
    QTest::newRow("cached estimate fills missing total") << "downloading" << 0 << 0ll << 10 * MB << -1ll << 0
        << 60 << 0ll << 0ll << 0 << "" << ""
        << "downloading" << 60 << 6 * MB << 10 * MB << "6.0 MB / 10.0 MB" << 10 * MB << true;
    QTest::newRow("cached estimate kept below half") << "downloading" << 0 << 0ll << 10 * MB << -1ll << 0
        << 30 << 0ll << 0ll << 0 << "" << ""
        << "downloading" << 30 << 3145728ll << 10 * MB << "3.0 MB / 10.0 MB" << 10 * MB << true;
    QTest::newRow("bytes without total clear estimate") << "downloading" << 0 << 0ll << 10 * MB << -1ll << 0
        << 0 << MB << 0ll << 0 << "" << ""
        << "downloading" << 0 << MB << 0ll << "1.0 MB" << -1ll << true;
    QTest::newRow("status-only tick keeps bar and bytes") << "downloading" << 70 << 5 * MB << -1ll << -1ll << 0
        << 0 << 0ll << 0ll << 0 << "downloading" << ""
        << "downloading" << 70 << 5 * MB << 8 * MB << "before" << -1ll << false;
    QTest::newRow("status-only tick picks up cached total") << "downloading" << 70 << 5 * MB << 9 * MB << -1ll << 0
        << 0 << 0ll << 0ll << 0 << "installing" << "Unpacking"
        << "installing" << 70 << 5 * MB << 9 * MB << "Unpacking" << 9 * MB << false;
    QTest::newRow("paused status-only tick shows kept bytes") << "downloading" << 70 << 5 * MB << -1ll << 5 * MB << 0
        << 0 << 0ll << 0ll << 0 << "paused" << ""
        << "paused" << 70 << 5 * MB << 8 * MB << "5.0 MB / 8.0 MB" << -1ll << false;
    QTest::newRow("lower real percent trusted") << "downloading" << 99 << 5 * MB << -1ll << -1ll << 0
        << 6 << 6 * MB << 100 * MB << 0 << "" << ""
        << "downloading" << 6 << 6 * MB << 100 * MB << "6.0 MB / 100.0 MB" << 100 * MB << true;
    QTest::newRow("byte percent capped at 99") << "downloading" << 0 << 0ll << -1ll << -1ll << 0
        << 0 << 4 * MB << 4 * MB << 0 << "" << ""
        << "downloading" << 99 << 4 * MB << 4 * MB << "4.0 MB / 4.0 MB" << 4 * MB << true;
    QTest::newRow("rate from byte growth") << "downloading" << 0 << 0ll << -1ll << MB << 0
        << 0 << 3 * MB << 0ll << 0 << "" << ""
        << "downloading" << 0 << 3 * MB << 0ll << "3.0 MB · 2.0 MB/s" << -1ll << true;
    QTest::newRow("rate held while bytes stall") << "downloading" << 0 << 0ll << -1ll << 3 * MB << int(2 * MB)
        << 0 << 3 * MB << 0ll << 0 << "" << ""
        << "downloading" << 0 << 3 * MB << 0ll << "3.0 MB · 2.0 MB/s" << -1ll << true;
    QTest::newRow("trickle rate hidden") << "downloading" << 0 << 0ll << -1ll << MB << 0
        << 0 << MB + 1000 << 0ll << 4000 << "" << ""
        << "downloading" << 0 << MB + 1000 << 0ll << "1.0 MB" << -1ll << true;
}

void CoreFlowTests::pluginProgress()
{
    QFETCH(QString, status);
    QFETCH(int, progress);
    QFETCH(qint64, bytes);
    QFETCH(qint64, estimate);
    QFETCH(qint64, sampleBytes);
    QFETCH(int, sampleRate);
    QFETCH(int, inPercent);
    QFETCH(qint64, inBytes);
    QFETCH(qint64, inTotal);
    QFETCH(int, inRate);
    QFETCH(QString, inStatus);
    QFETCH(QString, inDetail);
    CoreController core;
    JobOrchestrator* orchestrator = core.m_jobOrchestrator;
    JobEntry job;
    job.id = "progress-job";
    job.entryId = "game";
    job.status = status;
    job.progress = progress;
    job.bytesDownloaded = bytes;
    job.totalBytes = bytes > 0 ? 8 * 1024 * 1024 : 0;
    job.detail = "before";
    core.m_jobStore.upsertJob(job);
    core.m_jobs.setJobs({job});
    if (estimate >= 0)
        orchestrator->m_pluginEstimatedTotal.insert(job.id, estimate);
    if (sampleBytes >= 0) {
        JobOrchestrator::SpeedSample sample;
        sample.bytes = sampleBytes;
        sample.ms = QDateTime::currentMSecsSinceEpoch() - 1000;
        sample.rate = sampleRate;
        orchestrator->m_pluginSpeed.insert(job.id, sample);
    }
    OwnedDownloadProgress tick;
    tick.percent = inPercent;
    tick.bytesDownloaded = inBytes;
    tick.totalBytes = inTotal;
    tick.downloadRateBps = inRate;
    tick.status = inStatus;
    tick.detail = inDetail;
    orchestrator->reportPluginProgress("missing-job", tick);
    orchestrator->reportPluginProgress(job.id, tick);

    const JobEntry* after = core.m_jobStore.jobById(job.id);
    QVERIFY(after);
    QTEST(after->status, "outStatus");
    QTEST(after->progress, "outProgress");
    QTEST(after->bytesDownloaded, "outBytes");
    QTEST(after->totalBytes, "outTotal");
    QTEST(after->detail, "outDetail");
    QTEST(orchestrator->m_pluginEstimatedTotal.value(job.id, -1), "outEstimate");
    QTEST(orchestrator->m_pluginSpeed.contains(job.id), "outSample");
    // The speed remembered for the next tick: a trickle counts as no speed at all.
    if (QByteArray(QTest::currentDataTag()) == "trickle rate hidden")
        QCOMPARE(orchestrator->m_pluginSpeed.value(job.id).rate, 0);
    QCOMPARE(core.m_jobStore.jobById("missing-job"), nullptr);
}

void CoreFlowTests::retryInstall_data()
{
    QTest::addColumn<QString>("scenario");
    QTest::addColumn<QString>("notice");
    QTest::newRow("unknown job") << "unknown" << "Download not found";
    QTest::newRow("download still running") << "running" << "Installation is only available for completed downloads";
    QTest::newRow("failed download refused") << "failed-download" << "Installation is only available for completed downloads";
    QTest::newRow("add-on job") << "addon-job" << "Add-on not found";
    QTest::newRow("installed game, downloaded add-on") << "installed-addon-ready" << "Add-on not found";
    QTest::newRow("installed game, add-on file missing") << "installed-addon-missing" << "Add-on file not found";
    QTest::newRow("installed and playable") << "installed-playable" << "";
    QTest::newRow("installed but not playable") << "installed-broken" << "Download files not found";
    QTest::newRow("update skips add-on checks") << "update" << "Download files not found";
    QTest::newRow("failed install retried") << "failed-install" << "Download files not found";
}

void CoreFlowTests::retryInstall()
{
    QFETCH(QString, scenario);
    QFETCH(QString, notice);
    QTemporaryDir files;
    QVERIFY(files.isValid());
    CoreController core;
    CatalogEntry entry;
    entry.id = "retry-game";
    entry.title = "Retry Game";
    entry.sourceId = "no-such-source";
    entry.addons = {{.id = "dlc", .title = "Expansion"}};
    core.m_catalogCache = {entry};
    core.catalogFacade()->rebuildCatalogIdIndex();

    const bool installed = scenario.startsWith("installed") || scenario == "update";
    if (installed) {
        LibraryGame game;
        game.id = entry.id;
        game.title = entry.title;
        game.sourceId = entry.sourceId;
        game.installPath = files.filePath("game");
        QVERIFY(QDir().mkpath(game.installPath));
        if (scenario == "installed-playable" || scenario == "installed-broken")
            game.components = {{.id = "dlc", .installed = true}};
        if (scenario == "installed-playable") {
            QFile exe(QDir(game.installPath).filePath("RetryGame.exe"));
            QVERIFY(exe.open(QIODevice::WriteOnly));
            exe.write("MZ");
            exe.close();
            game.executableOverride = exe.fileName();
        }
        core.m_libraryStore.setGames({game});
    }

    JobEntry job;
    job.id = "retry-job";
    job.entryId = entry.id;
    job.sourceId = entry.sourceId;
    job.status = "completed";
    job.kind = scenario == "update" ? JobKind::Update : JobKind::Download;
    if (scenario == "running")
        job.status = "downloading";
    if (scenario == "failed-download" || scenario == "failed-install") {
        job.status = "failed";
        job.detail = scenario == "failed-install" ? "Install failed: bad archive" : "Network error";
    }
    if (scenario == "addon-job") {
        job.parentEntryId = entry.id;
        job.entryId = "ghost-dlc";
    }
    QList<JobEntry> jobs{job};
    if (scenario == "installed-addon-ready") {
        JobEntry addonJob;
        addonJob.id = "ghost-dlc-job";
        addonJob.entryId = "ghost-dlc";
        addonJob.parentEntryId = entry.id;
        addonJob.status = "completed";
        addonJob.savePath = files.filePath("ghost-dlc.zip");
        QFile artifact(addonJob.savePath);
        QVERIFY(artifact.open(QIODevice::WriteOnly));
        artifact.close();
        jobs << addonJob;
    }
    if (scenario != "unknown") {
        for (const JobEntry& each : jobs)
            core.m_jobStore.upsertJob(each);
        core.m_jobs.setJobs(jobs);
    }

    QStringList notices;
    connect(core.installFacade(), &InstallFacade::noticeRequested, this,
            [&](const QString& text) { notices << text; });
    core.installFacade()->retryInstall({});
    QVERIFY(notices.isEmpty());
    core.installFacade()->retryInstall(job.id);
    QCOMPARE(notices.isEmpty() ? QString() : notices.last(), notice);
    QVERIFY(notices.size() <= 1);
}

void CoreFlowTests::restartOwnedDownload_data()
{
    // Expected uses {game} {lib} {downloads} {install} placeholders; empty = the restart refuses.
    QTest::addColumn<QString>("scenario");
    QTest::addColumn<bool>("started");
    QTest::addColumn<QString>("expected");
    QTest::newRow("not a plugin job") << "torrent" << false << "";
    QTest::newRow("plugin not loaded") << "no-plugin" << false << "Plugin not loaded: missing-plugin";
    QTest::newRow("verify without install") << "verify-missing" << false << "Install the game first";
    QTest::newRow("fresh download") << "download" << true << "{lib}|{downloads}/install/{game}|480||dlc";
    QTest::newRow("update into install") << "update" << true << "{install}|{downloads}/update/{game}|480|update|dlc";
    QTest::newRow("verify keeps installed DLC") << "verify" << true << "{install}|{downloads}/verify/{game}|480|update|owned";
    QTest::newRow("saved path and job magnet") << "saved" << true << "{lib}|{downloads}/kept|123||dlc";
}

void CoreFlowTests::restartOwnedDownload()
{
    QFETCH(QString, scenario);
    QFETCH(bool, started);
    QFETCH(QString, expected);
    QTemporaryDir files;
    QVERIFY(files.isValid());
    const QString pluginsRoot = PluginHost::writablePluginsDir();
    QVERIFY(QDir().mkpath(pluginsRoot));
    QTemporaryDir pluginDir(QDir(pluginsRoot).filePath("restart-test-XXXXXX"));
    CoreController core;
    loadInstallPlugin(core.m_pluginHost, pluginDir);
    CatalogEntry entry;
    entry.id = "restart-game";
    entry.title = "Restart Game";
    entry.sourceId = "boundary-test";
    entry.steamAppId = scenario == "saved" ? QString() : QString("480");
    entry.addons = {{.id = "dlc", .title = "Expansion"}};
    core.m_catalogCache = {entry};
    core.catalogFacade()->rebuildCatalogIdIndex();
    const QString installPath = files.filePath("installed");
    if (scenario == "update" || scenario == "verify") {
        LibraryGame game;
        game.id = entry.id;
        game.title = entry.title;
        game.sourceId = entry.sourceId;
        game.installPath = installPath;
        game.components = {{.id = "owned", .installed = true}};
        QVERIFY(QDir().mkpath(installPath));
        core.m_libraryStore.setGames({game});
    }
    JobEntry job;
    job.id = "echo-" + scenario;
    job.entryId = entry.id;
    job.title = entry.title;
    job.sourceId = scenario == "no-plugin" ? QString("missing-plugin") : entry.sourceId;
    job.status = "downloading";
    job.pluginDownload = scenario != "torrent";
    job.kind = scenario == "update" ? JobKind::Update
               : scenario.startsWith("verify") ? JobKind::Verify : JobKind::Download;
    job.addonIdsRecorded = true;
    job.addonIds = {"dlc"};
    const QString downloads = core.m_settings.resolvedDownloadsRoot(core.m_settings.defaultLibraryId());
    if (scenario == "saved") {
        job.savePath = downloads + "/kept";
        job.magnetUri = "steam://app/123";
    }
    core.m_jobStore.upsertJob(job);
    core.m_jobs.setJobs({job});
    QStringList notices;
    connect(core.installFacade(), &InstallFacade::noticeRequested, this,
            [&](const QString& text) { notices << text; });

    QCOMPARE(core.installFacade()->restartPluginOwnedDownload(job.id), started);
    core.m_pluginHost->waitForInFlightPluginWorkers();
    QCoreApplication::sendPostedEvents(QCoreApplication::instance(), QEvent::MetaCall);
    QCoreApplication::processEvents();

    const JobEntry* after = core.m_jobStore.jobById(job.id);
    QVERIFY(after);
    if (expected.isEmpty()) {
        QCOMPARE(after->status, QString("downloading"));
        QVERIFY(notices.isEmpty());
        return;
    }
    expected.replace("{game}", entry.id)
        .replace("{lib}", core.m_settings.gameDirFor(core.m_settings.defaultLibraryId(), entry.id))
        .replace("{downloads}", downloads)
        .replace("{install}", installPath);
    QCOMPARE(after->status, QString("failed"));
    QCOMPARE(after->detail, expected);
    QCOMPARE(notices, QStringList{"Download error: " + expected});
}

void CoreFlowTests::resolveEntryFillsGaps()
{
    CoreController core;
    InstallFacade* install = core.installFacade();
    JobEntry job;
    job.title = "Updating Foo";
    job.magnetUri = "m1";
    job.coverUrl = "c1";
    job.expectedSteamAppId = "7";
    job.sourceId = "js";
    auto entry = install->resolveCatalogEntry("synthetic", {}, &job);
    QVERIFY(entry);
    QCOMPARE(entry->title, QString("Foo"));
    QCOMPARE(entry->version, QString());
    QCOMPARE(entry->steamAppId, QString("7"));
    QCOMPARE(entry->coverUrl, QString("c1"));
    QCOMPARE(entry->sourceId, QString("js"));
    QCOMPARE(entry->magnetUris, QStringList{"m1"});
    QVERIFY(!install->resolveCatalogEntry("synthetic", {}, nullptr));

    LibraryGame game;
    game.id = "from-library";
    game.version = "g1";
    game.uploadDate = "gu";
    game.steamAppId = "g7";
    game.sourceId = "gs";
    game.title = "GT";
    game.coverUrl = "gc";
    game.magnetUri = "gm";
    game.sizeLabel = "9 GB";
    LibraryGame cachedGame = game;
    cachedGame.id = "cached";
    core.m_libraryStore.setGames({game, cachedGame});
    JobEntry bare;
    bare.sourceId = "js";
    entry = install->resolveCatalogEntry(game.id, {}, &bare);
    QVERIFY(entry);
    QCOMPARE(entry->version, QString("g1"));
    QCOMPARE(entry->uploadDate, QString("gu"));
    QCOMPARE(entry->steamAppId, QString("g7"));
    QCOMPARE(entry->sourceId, QString("gs"));
    QCOMPARE(entry->title, QString("GT"));
    QCOMPARE(entry->coverUrl, QString("gc"));
    QCOMPARE(entry->magnetUris, QStringList{"gm"});
    QCOMPARE(entry->sizeLabel, QString("9 GB"));

    CatalogEntry cached;
    cached.id = "cached";
    cached.title = "CT";
    CatalogEntry bareCached;
    bareCached.id = "bare-cached";
    core.m_catalogCache = {cached, bareCached};
    core.catalogFacade()->rebuildCatalogIdIndex();
    JobEntry hint;
    hint.expectedVersion = "jv";
    hint.coverUrl = "jc";
    hint.sourceId = "js";
    entry = install->resolveCatalogEntry("cached", "ps", &hint);
    QVERIFY(entry);
    QCOMPARE(entry->title, QString("CT"));
    QCOMPARE(entry->version, QString("jv"));
    QCOMPARE(entry->coverUrl, QString("gc"));
    QCOMPARE(entry->sourceId, QString("gs"));
    entry = install->resolveCatalogEntry("bare-cached", "ps", &hint);
    QVERIFY(entry);
    QCOMPARE(entry->coverUrl, QString("jc"));
    QCOMPARE(entry->sourceId, QString("ps"));
    entry = install->resolveCatalogEntry("bare-cached", {}, &hint);
    QCOMPARE(entry->sourceId, QString("js"));
}

void CoreFlowTests::reconcileJobs()
{
    QTemporaryDir files;
    QVERIFY(files.isValid());
    CoreController core;
    const QString installPath = files.filePath("game");
    QVERIFY(QDir().mkpath(installPath));
    const QString artifact = files.filePath("addon.zip");
    QFile file(artifact);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.close();
    // id -> {entry, parent, status, detail, expected status, expected detail}
    struct Row { QString id, entry, parent, status, detail, outStatus, outDetail; };
    const QVector<Row> rows{
        {"addon-installed", "dlc-a", "game", "installing", "", "completed", "Installed"},
        {"addon-artifact", "dlc-b", "game", "installing", "", "completed", "Download complete"},
        {"addon-waiting", "dlc-c", "game", "installing", "", "installing", ""},
        {"addon-not-installing", "dlc-a", "game", "downloading", "", "downloading", ""},
        {"artifact-source", "dlc-b", "game", "completed", "", "completed", ""},
        {"game-stuck", "calm", "", "installing", "", "completed", "Installed"},
        {"game-with-addon-work", "game", "", "installing", "", "installing", ""},
        {"busy-stuck", "busy", "", "installing", "", "installing", ""},
        {"busy-child", "dlc-x", "busy", "downloading", "", "downloading", ""},
        {"missing-installing", "missing", "", "installing", "", "installing", ""},
        {"needs-install-cleared", "game", "", "completed", "Installation required", "completed", "Installed"},
        {"needs-install-cleared-ru", "game", "", "completed", "Требуется установка", "completed", "Installed"},
        {"installed-other", "game", "", "completed", "Done", "completed", "Done"},
        {"gone-installed", "missing", "", "completed", "Installed", "completed", "Installation required"},
        {"gone-installed-ru", "missing", "", "completed", "Установлено", "completed", "Installation required"},
        {"gone-other", "missing", "", "completed", "Done", "completed", "Done"},
        {"gone-needs-install", "missing", "", "completed", "Installation required", "completed", "Installation required"},
        {"failed", "missing", "", "failed", "Installed", "failed", "Installed"},
    };
    QList<JobEntry> jobs;
    for (const Row& row : rows) {
        JobEntry job;
        job.id = row.id;
        job.entryId = row.entry;
        job.parentEntryId = row.parent;
        job.status = row.status;
        job.detail = row.detail;
        if (row.id == "artifact-source")
            job.savePath = artifact;
        jobs << job;
        core.m_jobStore.upsertJob(job);
    }
    core.m_jobs.setJobs(jobs);
    LibraryGame game;
    game.id = "game";
    game.installPath = installPath;
    game.components = {{.id = "dlc-a", .installed = true}};
    LibraryGame busy = game;
    busy.id = "busy";
    LibraryGame calm = game;
    calm.id = "calm";
    core.m_libraryStore.setGames({game, busy, calm});

    core.installFacade()->reconcileJobInstallState();
    for (const Row& row : rows) {
        const JobEntry* job = core.m_jobStore.jobById(row.id);
        QVERIFY2(job, qPrintable(row.id));
        QVERIFY2(job->status == row.outStatus, qPrintable(row.id + ": " + job->status));
        QVERIFY2(job->detail == row.outDetail, qPrintable(row.id + ": " + job->detail));
    }
}

void CoreFlowTests::cancelledInstallDoesNotCommit()
{
    QTemporaryDir files;
    QVERIFY(files.isValid());
    const QString sourceId = "boundary-test";
    const QString pluginsRoot = PluginHost::writablePluginsDir();
    QVERIFY(QDir().mkpath(pluginsRoot));
    QTemporaryDir pluginDir(QDir(pluginsRoot).filePath("install-test-XXXXXX"));
    CoreController controller;
    loadInstallPlugin(controller.m_pluginHost, pluginDir);

    JobEntry job;
    job.id = "cancelled-install";
    job.entryId = "cancel-install-game";
    job.sourceId = sourceId;
    job.title = "Cancelled install fixture";
    job.libraryId = "test-library";
    job.status = "completed";
    controller.m_settings.storageLibraries()->setLibraries(
        {{job.libraryId, "Test", files.filePath("library"), true}});
    const QString installPath = controller.m_settings.gameDirFor(job.libraryId, job.entryId);
    QVERIFY(QDir().mkpath(installPath));
    const QDir downloads(controller.m_settings.resolvedDownloadsRoot(job.libraryId));
    QVERIFY(QDir().mkpath(downloads.absolutePath()));
    QFile cancelledPayload(downloads.filePath("cancelled.zip"));
    QVERIFY(cancelledPayload.open(QIODevice::WriteOnly));
    cancelledPayload.close();
    const QString retryPath = downloads.filePath("retry.zip");
    QFile retryPayload(retryPath);
    QVERIFY(retryPayload.open(QIODevice::WriteOnly));
    retryPayload.close();

    const auto start = [&](const QString& path) {
        job.savePath = path;
        controller.m_jobStore.upsertJob(job);
        controller.m_jobs.setJobs({job});
        controller.installFacade()->m_services.installSessionService->beginInstallSession(job.entryId, job.id, sourceId, {});
        emit controller.m_jobOrchestrator->downloadCompleted(
            job.id, job.entryId, sourceId, path, job.kind, job.libraryId);
    };
    start(cancelledPayload.fileName());
    QCOMPARE(controller.m_jobStore.jobById(job.id)->status, QStringLiteral("installing"));
    // The worker finishes, but its callback stays queued while cancellation and retry run.
    controller.m_pluginHost->waitForInFlightPluginWorkers();
    controller.installFacade()->cancelJob(job.id);
    QVERIFY(!controller.m_jobStore.jobById(job.id));
    job.id = "retry-install";
    start(retryPath);
    QCOMPARE(controller.m_jobStore.jobById(job.id)->status, QStringLiteral("installing"));
    controller.m_pluginHost->waitForInFlightPluginWorkers();
    QCoreApplication::sendPostedEvents(QCoreApplication::instance(), QEvent::MetaCall);
    QThreadPool::globalInstance()->waitForDone();

    QVERIFY2(cancelledPayload.exists(), "The cancelled callback cleaned up its payload");
    QVERIFY(!retryPayload.exists());
    const LibraryGame* game = controller.m_libraryStore.gameById(job.entryId);
    QVERIFY(game);
    QCOMPARE(game->installPath, installPath);
    QVERIFY(hasInstallMarker(installPath));
    QCOMPARE(controller.m_jobStore.jobById(job.id)->status, QStringLiteral("completed"));
}

void CoreFlowTests::ownedCompletionWithoutCatalog_data()
{
    QTest::addColumn<QStringList>("selectedAddons");
    QTest::newRow("base game only") << QStringList{};
    QTest::newRow("add-on pending") << QStringList{"missing-addon"};
}

void CoreFlowTests::ownedCompletionWithoutCatalog()
{
    QFETCH(QStringList, selectedAddons);
    QTemporaryDir install;
    QVERIFY(install.isValid());
    QStringList notices;
    CoreController controller;
    JobEntry job;
    job.id = "missing-catalog-job";
    job.entryId = "missing-catalog-game";
    job.sourceId = "missing-catalog-source";
    job.title = "Missing catalog fixture";
    job.status = "completed";
    job.pluginDownload = true;
    controller.m_jobStore.upsertJob(job);
    controller.m_jobs.setJobs({job});
    controller.installFacade()->m_services.installSessionService->beginInstallSession(
        job.entryId, job.id, job.sourceId, selectedAddons);
    connect(&controller, &CoreController::userNoticeChanged, this,
            [&] { notices.append(controller.userNotice()); });
    const auto finish = [&] {
        emit controller.m_jobOrchestrator->downloadCompleted(
            job.id, job.entryId, job.sourceId, install.path(), job.kind, job.libraryId);
    };
    finish();

    const LibraryGame* game = controller.m_libraryStore.gameById(job.entryId);
    QVERIFY(game);
    QCOMPARE(game->installPath, install.path());
    QCOMPARE(controller.m_jobStore.jobById(job.id)->status, QStringLiteral("completed"));
    QCOMPARE(controller.m_jobStore.jobById(job.id)->detail, QStringLiteral("Installed"));
    QCOMPARE(notices.contains(QStringLiteral("Some add-ons could not be installed: game missing from catalog")),
             !selectedAddons.isEmpty());
    QVERIFY(game->components.isEmpty());

    // A later completion without a new session must not inherit the old selection.
    CatalogEntry entry;
    entry.id = job.entryId;
    CatalogComponent addon;
    addon.id = "missing-addon";
    entry.addons = {addon};
    controller.m_catalogCache = {entry};
    controller.m_catalogIdToCacheIndex.insert(entry.id, 0);
    finish();
    QVERIFY(controller.m_libraryStore.gameById(job.entryId)->components.isEmpty());
}

void CoreFlowTests::completionUsesJobMarkers_data()
{
    QTest::addColumn<bool>("owned");
    QTest::addColumn<QString>("version");
    QTest::addColumn<QString>("uploadDate");
    QTest::newRow("owned both markers") << true << QString("2") << QString("2026-01-02");
    QTest::newRow("external both markers") << false << QString("2") << QString("2026-01-02");
    QTest::newRow("version only") << true << QString("2") << QString();
    QTest::newRow("upload date only") << true << QString() << QString("2026-01-02");
}

void CoreFlowTests::completionUsesJobMarkers()
{
    QFETCH(bool, owned);
    QFETCH(QString, version);
    QFETCH(QString, uploadDate);
    QTemporaryDir install;
    QVERIFY(install.isValid());
    CoreController controller;
    JobEntry job;
    job.id = "version-race-job";
    job.entryId = "version-race-game";
    job.sourceId = "version-race-source";
    job.title = "Version race fixture";
    job.status = "completed";
    job.kind = JobKind::Update;
    job.pluginDownload = owned;
    job.expectedVersion = version;
    job.expectedUploadDate = uploadDate;
    controller.m_jobStore.upsertJob(job);
    controller.m_jobs.setJobs({job});

    LibraryGame previous;
    previous.id = job.entryId;
    previous.installPath = install.path();
    previous.version = "1";
    previous.uploadDate = "2026-01-01";
    controller.m_libraryStore.upsertGame(previous);

    CatalogEntry catalog;
    catalog.id = job.entryId;
    catalog.title = job.title;
    catalog.version = "3";
    catalog.uploadDate = "2026-01-03";
    controller.m_catalogCache = {catalog};
    controller.m_catalogIdToCacheIndex.insert(catalog.id, 0);
    const QString artifact = install.filePath("payload");
    QFile payload(artifact);
    QVERIFY(payload.open(QIODevice::WriteOnly));
    payload.close();
    emit controller.m_jobOrchestrator->downloadCompleted(
        job.id, job.entryId, job.sourceId, owned ? install.path() : artifact, job.kind, job.libraryId);

    const LibraryGame* game = controller.m_libraryStore.gameById(job.entryId);
    QVERIFY(game);
    QCOMPARE(game->version, version.isEmpty() ? catalog.version : version);
    QCOMPARE(game->uploadDate, uploadDate.isEmpty() ? catalog.uploadDate : uploadDate);
    QVERIFY(game->hasUpdate);
}

void CoreFlowTests::mergedCatalogPublication_data()
{
    QTest::addColumn<QString>("scenario");
    for (const char* scenario : {"single", "multiple", "waiting", "preview", "final after preview",
                                 "stale result", "no enabled sources", "source removed by hook",
                                 "missing source rows", "empty source rows", "no model or hooks"}) {
        QTest::newRow(scenario) << QString::fromLatin1(scenario);
    }
}

void CoreFlowTests::mergedCatalogPublication()
{
    QFETCH(QString, scenario);
    const bool stale = scenario == "stale result";
    const bool preview = scenario == "preview";
    const bool finalAfterPreview = scenario == "final after preview";
    const bool waiting = scenario == "waiting";
    const bool multiple = scenario == "multiple" || waiting;
    const bool noEnabled = scenario == "no enabled sources";
    const bool noModel = scenario == "no model or hooks";
    const bool removeSource = scenario == "source removed by hook";

    const SourcePluginInfo alpha{.id = "alpha", .name = "Alpha", .enabled = !noEnabled};
    const SourcePluginInfo beta{.id = "beta", .name = "Beta", .enabled = multiple};
    SourcePluginModel sources;
    sources.setPlugins({alpha, beta});
    CatalogEntry oldRow;
    oldRow.id = "old";
    CatalogEntry newRow;
    newRow.id = "new";
    CatalogEntry offer;
    offer.id = "alternate";
    offer.sourceId = "beta";
    QVector<CatalogEntry> cache{oldRow};
    QReadWriteLock cacheLock;
    CatalogModel model;
    model.bindSource(&cache);
    model.setVisibleIndicesPresorted({0});

    QStringList events;
    CatalogController::Hooks hooks;
    if (!noModel) {
        hooks.cacheReplaced = [&] {
            events.append("cache");
            QCOMPARE(cache.first().id, newRow.id);
            QCOMPARE(model.count(), 1);
            // The cache replacement hook runs after the write lock is released.
            QVERIFY(cacheLock.tryLockForRead());
            cacheLock.unlock();
        };
        hooks.mergedEntriesReady = [&](QVector<CatalogEntry>& entries, const QStringList& ids,
                                       const QString& query) {
            events.append("entries");
            QCOMPARE(entries.first().id, newRow.id);
            QCOMPARE(ids, (QStringList{"alpha", "beta", "missing"}));
            QCOMPARE(query, QStringLiteral("query"));
            if (removeSource)
                sources.setPlugins({});
        };
        hooks.rebuildIdIndex = [&] { events.append("index"); };
        hooks.rebuildGenres = [&] { events.append("genres"); };
        hooks.applyFilter = [&](const QString& query) {
            events.append("filter");
            QCOMPARE(query, QStringLiteral("query"));
        };
        hooks.warmCovers = [&] { events.append("covers"); };
        hooks.catalogReady = [&] { events.append("ready"); };
    }
    CatalogController controller(noModel ? nullptr : &model, &sources, nullptr, &cache, hooks);
    if (!multiple)
        controller.setMergedCacheLock(&cacheLock);
    controller.m_activeSourceIds = {"alpha", "beta", "missing"};
    controller.m_activeQuery = "query";
    controller.m_mergeGeneration = 2;
    controller.m_previewActive = preview || finalAfterPreview;
    // Disabled or missing sources must never block publication.
    controller.m_loadingSourceIds = {"missing"};
    if (waiting || !multiple)
        controller.m_loadingSourceIds.insert("beta");
    if (preview)
        controller.m_loadingSourceIds.insert("alpha");
    if (scenario != "missing source rows") {
        controller.m_catalogBySource.insert(
            "alpha", scenario == "empty source rows" ? QVector<CatalogEntry>{}
                                                     : QVector<CatalogEntry>{newRow});
    }
    connect(&model, &CatalogModel::countChanged, this, [&] { events.append("clear"); });
    connect(&controller, &CatalogController::catalogPartialChanged, this, [&] {
        events.append("partial");
        QCOMPARE(cache.first().id, finalAfterPreview ? oldRow.id : newRow.id);
    });
    connect(&controller, &CatalogController::catalogStatusChanged, this,
            [&] { events.append("status"); });
    connect(&controller, &CatalogController::catalogLoadingChanged, this,
            [&](bool loading) {
                events.append("loading");
                QVERIFY(loading);
            });

    controller.applyMergedCatalogResult(stale ? 1 : 2, {newRow}, {{"group", {offer}}},
                                       {{newRow.id, "group"}}, preview);
    if (stale) {
        QVERIFY(events.isEmpty());
        QCOMPARE(cache.first().id, oldRow.id);
        QCOMPARE(model.count(), 1);
        QVERIFY(controller.installOffersForEntry(newRow.id).isEmpty());
        return;
    }

    const auto resolved = controller.resolveInstallOffer(newRow.id, offer.sourceId);
    QVERIFY(resolved);
    QCOMPARE(resolved->id, offer.id);
    QCOMPARE(cache.first().id, newRow.id);
    QCOMPARE(model.count(), noModel ? 1 : 0);
    QCOMPARE(controller.catalogPartial(), preview);
    if (scenario == "missing source rows")
        QVERIFY(!controller.catalogsBySource().contains("alpha"));
    else
        QCOMPARE(controller.catalogsBySource().value("alpha").size(),
                 multiple || preview || noEnabled ? 1 : 0);

    if (waiting || preview) {
        QVERIFY(controller.catalogStatus().isEmpty());
        const QStringList expected = waiting
            ? QStringList{"cache", "clear", "index", "loading"}
            : QStringList{"cache", "clear", "entries", "index", "genres", "filter", "covers",
                          "loading", "partial"};
        QCOMPARE(events, expected);
        return;
    }

    const QString label = noEnabled ? "0 sources" : multiple ? "2 sources"
        : removeSource ? "alpha" : "Alpha";
    QCOMPARE(controller.catalogStatus(), label + QStringLiteral(" · 1 games"));
    QStringList expected;
    if (finalAfterPreview)
        expected.append("partial");
    if (!noModel)
        expected.append({"cache", "clear", "entries", "index", "genres", "filter", "covers"});
    expected.append({"status", "loading"});
    if (!noModel)
        expected.append("ready");
    QCOMPARE(events, expected);
}

void CoreFlowTests::catalogSourceDiskLoad_data()
{
    QTest::addColumn<QString>("scenario");
    for (const char* scenario : {"cold", "in memory", "orphan snapshot", "snapshot only",
                                 "plugin JSON", "schema at tail", "feed with outdated snapshot",
                                 "plugin array fallback",
                                 "unparseable payload", "expired", "unknown age",
                                 "foreign key", "already reloading"}) {
        QTest::newRow(scenario) << QString::fromLatin1(scenario);
    }
}

void CoreFlowTests::catalogSourceDiskLoad()
{
    QFETCH(QString, scenario);
    const QString id = QStringLiteral("disk-fixture-") + QString::fromLatin1(QTest::currentDataTag());
    const QByteArray etag = "\"disk-etag\"";
    const bool cold = scenario == "cold";
    const bool inMemory = scenario == "in memory";
    const bool orphan = scenario == "orphan snapshot";
    const bool snapshotOnly = scenario == "snapshot only";
    const bool invalid = scenario == "unparseable payload";
    const bool outdatedSnapshot = scenario == "feed with outdated snapshot";
    const bool foreignKey = scenario == "foreign key";
    const bool stale = snapshotOnly || foreignKey || scenario == "expired" || scenario == "unknown age";
    const bool alreadyReloading = scenario == "already reloading";

    CatalogEntry row;
    row.id = "disk-game";
    row.title = "Disk Game";
    row.magnetUris = {"magnet:?xt=urn:btih:0123456789012345678901234567890123456789"};
    const QByteArray pluginJson = serializePluginCatalogJson({row});
    QByteArray payload = pluginJson;
    if (scenario == "schema at tail")
        payload.prepend(QByteArray(4096, ' '));
    else if (outdatedSnapshot)
        payload = R"({"downloads":[{"id":"disk-game","title":"Disk Game","uris":["magnet:?xt=urn:btih:0123456789012345678901234567890123456789"]}]})";
    else if (scenario == "plugin array fallback")
        payload = pluginJson.mid(pluginJson.indexOf('['),
                                 pluginJson.lastIndexOf(']') - pluginJson.indexOf('[') + 1);
    else if (invalid)
        payload = R"({"schema":"arachnel.plugin.catalog.v1","entries":[]})";
    const QByteArray fingerprint = CatalogDiskCache::payloadFingerprint(payload);
    QByteArray storedKey = fingerprint;
    if (foreignKey)
        storedKey += "|other-build";
    if (outdatedSnapshot)
        storedKey = "old-key";

    if (snapshotOnly || orphan || foreignKey) {
        QVERIFY(CatalogSnapshot::save(id, storedKey, {row}));
        if (snapshotOnly)
            CatalogDiskCache::saveMeta(id, storedKey, etag);
    }
    if (outdatedSnapshot) {
        CatalogEntry oldRow = row;
        oldRow.title = "Outdated Snapshot";
        QVERIFY(CatalogSnapshot::save(id, "different-key", {oldRow}));
    }
    if (!cold && !inMemory && !orphan && !snapshotOnly)
        QVERIFY(CatalogDiskCache::savePayload(id, payload, etag, storedKey));
    if (scenario == "expired" || scenario == "unknown age" || snapshotOnly || alreadyReloading) {
        QFile meta(CatalogDiskCache::sidecarPath(id, ".meta"));
        QVERIFY(meta.open(QIODevice::WriteOnly | QIODevice::Truncate));
        const QByteArray stamp = scenario == "unknown age" || snapshotOnly ? QByteArray("0")
            : QByteArray::number(QDateTime::currentMSecsSinceEpoch()
                                 - CatalogController::kCatalogCacheTtlMs);
        const QByteArray contents = storedKey + '\n' + etag + '\n' + stamp + '\n';
        QCOMPARE(meta.write(contents), contents.size());
        if (scenario == "unknown age") {
            QFile diskPayload(CatalogDiskCache::sidecarPath(id, ".json"));
            QVERIFY(diskPayload.open(QIODevice::ReadWrite));
            QVERIFY(diskPayload.setFileTime(QDateTime::fromMSecsSinceEpoch(0),
                                            QFileDevice::FileModificationTime));
        }
    }

    SourcePluginModel sources;
    // Hold any background HTTP revalidation so we can observe its ETag without network I/O.
    const bool hasUrl = !(cold || inMemory || orphan || invalid);
    sources.setPlugins({SourcePluginInfo{.id = id,
        .catalogUrl = hasUrl ? QStringLiteral("http://127.0.0.1/") : QString()}});
    CatalogModel model;
    QVector<CatalogEntry> cache;
    CatalogController::Hooks hooks;
    hooks.prepareEntry = [](CatalogEntry& entry) { entry.title += " prepared"; };
    CatalogController controller(&model, &sources, nullptr, &cache, hooks);
    controller.m_catalogHttpLoadActive = !(cold || inMemory || orphan);
    if (inMemory)
        controller.storeCatalogForSource(id, {row}, false);
    if (alreadyReloading) {
        // Model a load started by a synchronous listener during publication.
        connect(&controller, &CatalogController::catalogLoadingChanged, this,
                [&] { controller.m_loadingSourceIds.insert(id); });
    }
    QSignalSpy counts(&controller, &CatalogController::catalogCountsChanged);
    QStringList notices;
    connect(&controller, &CatalogController::noticeRequested, this,
            [&](const QString& notice) { notices.append(notice); });

    controller.loadCatalogSourceNow(id);
    QCOMPARE(controller.hasInFlightPluginCatalogLoads(), !(cold || inMemory));
    QTRY_VERIFY(!controller.hasInFlightPluginCatalogLoads());

    if (cold || inMemory || orphan) {
        QVERIFY(notices.contains(QStringLiteral("No catalog URL configured for source ") + id));
        QCOMPARE(counts.size(), 0);
        QCOMPARE(controller.catalogsBySource().contains(id), inMemory);
        return;
    }
    QVERIFY(!notices.contains(QStringLiteral("No catalog URL configured for source ") + id));
    if (invalid) {
        QCOMPARE(counts.size(), 0);
        QVERIFY(!controller.catalogsBySource().contains(id));
        QVERIFY(controller.m_deferredRevalidations.isEmpty());
        QVERIFY(!CatalogSnapshot::exists(id));
        return;
    }

    QCOMPARE(counts.size(), 1);
    const auto entries = controller.catalogsBySource().value(id);
    QCOMPARE(entries.size(), 1);
    QCOMPARE(entries.first().id, row.id);
    QCOMPARE(entries.first().sourceId, id);
    QCOMPARE(entries.first().title, row.title + QStringLiteral(" prepared"));
    QCOMPARE(entries.first().magnetUris, row.magnetUris);
    QCOMPARE(controller.m_loadingSourceIds.contains(id), alreadyReloading);
    QCOMPARE(controller.m_deferredRevalidations.contains(id), stale);
    if (stale)
        QCOMPARE(controller.m_deferredRevalidations.value(id), etag);
    const QByteArray expectedKey = foreignKey ? storedKey : fingerprint;
    QCOMPARE(CatalogDiskCache::storedPayloadKey(id), expectedKey);
    QCOMPARE(controller.m_sourcePayloadSha.value(id), expectedKey);
    QVector<CatalogEntry> snapshot;
    QVERIFY(CatalogSnapshot::load(id, expectedKey, &snapshot));
    QCOMPARE(snapshot.size(), 1);
    QCOMPARE(snapshot.first().title, row.title);
}

void CoreFlowTests::steamidraDlcLookupSettles_data()
{
    QTest::addColumn<QString>("entryId");
    QTest::addColumn<int>("expectedAddons");
    QTest::newRow("no DLC") << "steam-1988540" << 0;
    QTest::newRow("DLC the relay has not titled") << "steam-placeholder-dlc" << 1;
}

void CoreFlowTests::steamidraDlcLookupSettles()
{
    QFETCH(QString, entryId);
    QFETCH(int, expectedAddons);
    const QString pluginsRoot = PluginHost::writablePluginsDir();
    QVERIFY(QDir().mkpath(pluginsRoot));
    QTemporaryDir pluginDir(QDir(pluginsRoot).filePath("steamidra-test-XXXXXX"));
    QVERIFY(pluginDir.isValid());
    CoreController core;
    const QString pluginLibrary = QStringLiteral(CORE_FLOW_STEAMIDRA_TEST_PLUGIN);
    QVERIFY(QFile::copy(pluginLibrary, pluginDir.filePath(QFileInfo(pluginLibrary).fileName())));
    QFile manifest(pluginDir.filePath("plugin.json"));
    QVERIFY(manifest.open(QIODevice::WriteOnly));
    QVERIFY(manifest.write(R"({"id":"steamidra","name":"Steamidra Test","library":"core_flow_steamidra_test_plugin","apiVersion":4})") > 0);
    manifest.close();
    core.m_pluginHost->scan();
    QVERIFY2(core.m_pluginHost->hasPlugin("steamidra"),
             qPrintable(core.m_pluginHost->lastLoadRejectReason()));
    QVERIFY(core.m_pluginHost->pluginCatalogEntryLayoutTrusted("steamidra"));

    CatalogEntry entry;
    entry.id = entryId;
    entry.title = "DLC lookup fixture";
    entry.dlcCount = 7;
    entry.sourceId = "steamidra";
    core.m_catalogCache = {entry};
    core.catalogFacade()->rebuildCatalogIdIndex();

    QSignalSpy ready(core.catalogFacade(), &CatalogFacade::catalogAddonsReady);
    QVERIFY(!core.catalogFacade()->ensureCatalogAddons(entry.id));
    QVERIFY(!core.catalogFacade()->ensureCatalogAddons(entry.id));
    QCOMPARE(ready.size(), 0);
    QTRY_COMPARE(ready.count(), 1);
    QCOMPARE(ready.first().first().toString(), entryId);
    // ODD: an empty lookup replaces the addons but leaves the previous DLC count.
    QCOMPARE(core.m_catalogCache.first().dlcCount, expectedAddons ? expectedAddons : 7);
    QCOMPARE(core.m_catalogCache.at(0).addons.size(), expectedAddons);
    QVERIFY2(core.catalogFacade()->ensureCatalogAddons(entry.id), "a finished lookup must count as ready");
    QVERIFY(!core.catalogFacade()->hasInFlightCatalogAddonEnrich());

    // A catalog reload brings fresh relay data, so the game is looked up again.
    core.m_catalogCache = {entry};
    core.catalogFacade()->rebuildCatalogIdIndex();
    QVERIFY(!core.catalogFacade()->ensureCatalogAddons(entry.id));
    QTRY_VERIFY(!core.catalogFacade()->hasInFlightCatalogAddonEnrich());
}

void CoreFlowTests::cachedAddonSelection()
{
    CoreController core;
    CatalogEntry entry;
    entry.id = "cached-addon-test";
    entry.addons = {{.id = "fix.zip"}, {.id = "steam-123", .title = "Expansion"}};
    QSignalSpy ready(core.catalogFacade(), &CatalogFacade::catalogAddonsReady);
    for (const QString& source : QStringList{"freetp", "steamidra"}) {
        entry.sourceId = source;
        core.m_catalogCache = {entry};
        core.catalogFacade()->rebuildCatalogIdIndex();
        QVERIFY(core.catalogFacade()->ensureCatalogAddons(entry.id));
        QCOMPARE(ready.size(), 1);
        QCOMPARE(ready.takeFirst().first().toString(), entry.id);
        const auto& addons = core.m_catalogCache.first().addons;
        QCOMPARE(addons.size(), source == "steamidra" ? 1 : 2);
        QCOMPARE(addons.last().id, QString("steam-123"));
    }
}

void CoreFlowTests::missingInstallLink()
{
    CoreController core;
    CatalogEntry entry;
    entry.title = "Missing link";
    const int jobs = core.m_jobStore.jobs().size();
    QSignalSpy notice(&core, &CoreController::userNoticeChanged);
    QVERIFY(core.installFacade()->installResolvedCatalogEntry(entry, {}, {}, {}).isEmpty());
    QCOMPARE(core.m_jobStore.jobs().size(), jobs);
    QCOMPARE(notice.size(), 1);
    if (core.protonReady())
        QCOMPARE(core.userNotice(), QString("No download link for Missing link"));
    else
        QVERIFY(core.userNotice().contains("Settings → Launch before downloading games"));
}

void CoreFlowTests::reusedInstallJob_data()
{
    QTest::addColumn<bool>("selected");
    QTest::newRow("no DLC") << false;
    QTest::newRow("selected DLC") << true;
}

void CoreFlowTests::reusedInstallJob()
{
    QFETCH(bool, selected);
    CoreController core;
    if (!core.protonReady())
        QSKIP("Install start requires Proton on Linux");
    CatalogEntry entry;
    entry.id = selected ? "install-selected" : "install-empty";
    entry.title = "Install fixture";
    entry.sourceId = "freetp";
    entry.version = "v1";
    entry.magnetUris = {"magnet:?xt=urn:btih:0123456789012345678901234567890123456789"};
    entry.addons = {{.id = "dlc", .title = "Expansion"}};
    JobEntry job;
    job.id = entry.id + "-job";
    job.entryId = entry.id;
    job.status = "downloading";
    core.m_jobs.addJob(job);
    core.m_jobStore.upsertJob(job);
    const int jobs = core.m_jobStore.jobs().size();
    const QVariantList addons = selected ? QVariantList{"  dlc  ", "", "unknown"} : QVariantList{};
    QCOMPARE(core.installFacade()->installResolvedCatalogEntry(entry, {}, addons, "update"), job.id);
    QCOMPARE(core.m_jobStore.jobs().size(), jobs);
    const auto* game = core.m_libraryStore.gameById(entry.id);
    QVERIFY(game);
    QCOMPARE(game->title, entry.title);
    QCOMPARE(game->version, entry.version);
    QCOMPARE(game->libraryId, core.m_settings.defaultLibraryId());
    QVERIFY(game->installPath.isEmpty());
    QCOMPARE(game->components.size(), selected ? 1 : 0);
    if (selected) {
        QCOMPARE(game->components.first().id, QString("dlc"));
        QVERIFY(!game->components.first().installed);
    }
}

void CoreFlowTests::ownedInstallGuards()
{
    const QString pluginsRoot = PluginHost::writablePluginsDir();
    QVERIFY(QDir().mkpath(pluginsRoot));
    QTemporaryDir pluginDir(QDir(pluginsRoot).filePath("owned-install-XXXXXX"));
    QVERIFY(pluginDir.isValid());
    CoreController core;
    if (!core.protonReady())
        QSKIP("Install start requires Proton on Linux");
    const QString pluginLibrary = QStringLiteral(CORE_FLOW_TEST_PLUGIN);
    QVERIFY(QFile::copy(pluginLibrary, pluginDir.filePath(QFileInfo(pluginLibrary).fileName())));
    QFile manifest(pluginDir.filePath("plugin.json"));
    QVERIFY(manifest.open(QIODevice::WriteOnly));
    QVERIFY(manifest.write(R"({"id":"boundary-test","name":"Test","library":"core_flow_test_plugin","apiVersion":4})") > 0);
    manifest.close();
    core.m_pluginHost->scan();
    QVERIFY(core.m_pluginHost->pluginOwnsDownload("boundary-test"));
    CatalogEntry entry;
    entry.id = "owned-install";
    entry.title = "Owned fixture";
    entry.sourceId = "boundary-test";
    const int jobs = core.m_jobStore.jobs().size();
    QVERIFY(core.installFacade()->installResolvedCatalogEntry(entry, {}, {}, {}).isEmpty());
    QCOMPARE(core.userNotice(), QString("No Steam App ID for Owned fixture"));
    entry.steamAppId = "480";
    JobEntry job;
    job.id = "existing-owned-job";
    job.entryId = entry.id;
    job.status = "downloading";
    core.m_jobStore.upsertJob(job);
    QVERIFY(core.installFacade()->installResolvedCatalogEntry(entry, {}, {}, "UPDATE").isEmpty());
    QCOMPARE(core.userNotice(), QString("Owned fixture is already downloading"));
    QCOMPARE(core.m_jobStore.jobs().size(), jobs + 1);
    QVERIFY(!core.m_libraryStore.gameById(entry.id));
}

void CoreFlowTests::cliInstallUsesActiveJob()
{
    CoreController core;
    CatalogEntry entry;
    entry.id = "cli-install-fixture";
    entry.title = "CLI install fixture";
    core.m_catalogCache = {entry};
    core.catalogFacade()->rebuildCatalogIdIndex();
    JobEntry job;
    job.id = "active-download";
    job.entryId = entry.id;
    job.status = "downloading";
    core.m_jobStore.upsertJob(job);

    auto* install = core.installFacade();
    QVERIFY(install->answerCliInstall("unrelated").isEmpty());
    const auto payload = cli_install::encodePayload({entry.title, {}, {}});
    const auto reply = QJsonDocument::fromJson(install->answerCliInstall(payload).toUtf8()).object();
    QCOMPARE(reply.value("status").toString(), QString("downloading"));
    QCOMPARE(reply.value("jobId").toString(), job.id);
}

void CoreFlowTests::cliLaunchUsesLibraryStore()
{
    CoreController core;
    LibraryGame game;
    game.id = "cli-launch-fixture";
    game.title = "CLI Launch Fixture";
    core.m_libraryStore.setGames({game});
    const auto payload = cli_launch::encodePayload({game.title, {}});
    const auto reply = cli_launch::interpretReply(core.libraryFacade()->answerCliLaunch(payload));
    QCOMPARE(reply.value("status").toString(), QString("not_installed"));
    QCOMPARE(reply.value("gameId").toString(), game.id);
    QVERIFY(core.libraryFacade()->answerCliLaunch("unrelated").isEmpty());
}

void CoreFlowTests::facadeServiceSignals()
{
    CoreController core;
    LibraryGame game;
    game.id = "test";
    game.title = "Wiring fixture";
    game.coverUrl = "file:///old-cover";
    core.m_libraryStore.upsertGame(game);
    core.libraryFacade()->syncLibraryFromStore();
    QSignalSpy covers(core.catalogFacade(), &CatalogFacade::catalogCoverChanged);
    emit core.m_catalogCovers->coverApplied("test", "https://example.org/cover");
    QCOMPARE(covers.size(), 0);
    QCOMPARE(core.m_libraryStore.gameById(game.id)->coverUrl, game.coverUrl);
    emit core.m_catalogCovers->coverApplied("test", "file:///cover");
    QCOMPARE(covers.size(), 1);
    QCOMPARE(covers.first().first().toString(), QString("test"));
    QCOMPARE(core.m_libraryStore.gameById(game.id)->coverUrl, QString("file:///cover"));
    QCOMPARE(core.m_library.gameById(game.id)->coverUrl, QString("file:///cover"));
    QSignalSpy cache(core.installFacade(), &InstallFacade::torboxCacheChanged);
    emit core.installFacade()->m_torboxCache->changed();
    QCOMPARE(cache.size(), 1);

    QSignalSpy heroes(core.catalogFacade(), &CatalogFacade::catalogHeroCoverChanged);
    emit core.m_catalogCovers->heroCoverApplied("test", "file:///hero");
    QCOMPARE(heroes.size(), 1);
    QCOMPARE(heroes.first().first().toString(), game.id);

    QSignalSpy loading(core.catalogFacade(), &CatalogFacade::catalogLoadingChanged);
    QSignalSpy partial(core.catalogFacade(), &CatalogFacade::catalogPartialChanged);
    QSignalSpy status(core.catalogFacade(), &CatalogFacade::catalogStatusChanged);
    QSignalSpy sources(core.catalogFacade(), &CatalogFacade::activeCatalogSourceIdsChanged);
    QSignalSpy source(core.catalogFacade(), &CatalogFacade::activeCatalogSourceIdChanged);
    QSignalSpy counts(core.catalogFacade(), &CatalogFacade::catalogCountsChanged);
    emit core.m_catalogController->catalogLoadingChanged(true);
    emit core.m_catalogController->catalogPartialChanged();
    emit core.m_catalogController->catalogStatusChanged("fixture");
    emit core.m_catalogController->activeCatalogSourcesChanged();
    emit core.m_catalogController->catalogCountsChanged();
    QCOMPARE(loading.size(), 1);
    QCOMPARE(partial.size(), 1);
    QCOMPARE(status.size(), 1);
    QCOMPARE(sources.size(), 1);
    QCOMPARE(source.size(), 1);
    QCOMPARE(counts.size(), 1);
    emit core.m_catalogController->noticeRequested("catalog notice");
    QCOMPARE(core.userNotice(), QString("catalog notice"));

    QSignalSpy trailerReady(core.catalogFacade(), &CatalogFacade::trailerReady);
    QSignalSpy trailerProgress(core.catalogFacade(), &CatalogFacade::trailerProgress);
    QSignalSpy trailerFailed(core.catalogFacade(), &CatalogFacade::trailerFailed);
    emit core.catalogFacade()->m_trailerCache->ready("remote", "file:///trailer");
    emit core.catalogFacade()->m_trailerCache->progress("remote", 0.5);
    emit core.catalogFacade()->m_trailerCache->failed("remote");
    QCOMPARE(trailerReady.size(), 1);
    QCOMPARE(trailerReady.first(), QVariantList({"remote", "file:///trailer"}));
    QCOMPARE(trailerProgress.size(), 1);
    QCOMPARE(trailerProgress.first(), QVariantList({"remote", 0.5}));
    QCOMPARE(trailerFailed.size(), 1);
    QCOMPARE(trailerFailed.first().first().toString(), QString("remote"));

    QSignalSpy running(core.libraryFacade(), &LibraryFacade::runningGameChanged);
    QSignalSpy ended(core.libraryFacade(), &LibraryFacade::launchSessionEnded);
    QSignalSpy options(core.libraryFacade(), &LibraryFacade::launchOptionSelectionRequested);
    emit core.m_launchController->runningGameChanged();
    emit core.m_launchController->launchSessionEnded("unknown", 1234, true);
    GameLaunchOption option;
    option.id = "desktop";
    option.title = "Desktop";
    option.executable = "game.exe";
    option.workingDirectory = "bin";
    option.arguments = {"-windowed"};
    option.type = "default";
    option.isDefault = true;
    emit core.m_launchController->launchOptionSelectionRequested(game.id, {option});
    QCOMPARE(running.size(), 1);
    QCOMPARE(ended.size(), 1);
    QCOMPARE(ended.first(), QVariantList({"unknown", 1234, true}));
    QCOMPARE(options.size(), 1);
    QCOMPARE(options.first().first().toString(), game.id);
    const QVariantMap expectedOption{{"id", option.id}, {"title", option.title},
        {"executable", option.executable}, {"workingDirectory", option.workingDirectory},
        {"arguments", option.arguments}, {"type", option.type}, {"isDefault", true}};
    QCOMPARE(options.first().last().toList(), QVariantList({expectedOption}));

    QSignalSpy achievements(core.libraryFacade(), &LibraryFacade::gameAchievementsChanged);
    emit core.libraryFacade()->m_achievements->changed("test");
    QCOMPARE(achievements.size(), 1);
    QCOMPARE(achievements.first().first().toString(), QString("test"));
    core.m_settings.setAchievementNotifications(false);
    emit core.libraryFacade()->m_achievements->unlocked(game.id, "name", "First steps");
    QCOMPARE(core.userNotice(), QString("catalog notice"));
    core.m_settings.setAchievementNotifications(true);
    emit core.libraryFacade()->m_achievements->unlocked("unknown", "name", "First steps");
    QCOMPARE(core.userNotice(), QString("catalog notice"));
    emit core.libraryFacade()->m_achievements->unlocked(game.id, "name", "First steps");
    QCOMPARE(core.userNotice(), QString("Achievement unlocked: Wiring fixture - First steps"));
}

void CoreFlowTests::catalogSourceResults()
{
    CoreController core;
    auto* catalog = core.catalogFacade();
    QSignalSpy validated(catalog, &CatalogFacade::hydraCatalogUrlValidated);
    emit catalog->m_catalogValidateLoader->feedLoaded("validate:source", {CatalogEntry{}}, {});
    emit catalog->m_catalogValidateLoader->feedFailed("validate:other", "unavailable");
    QCOMPARE(validated.size(), 2);
    QCOMPARE(validated.at(0), QVariantList({"source", true, 1, QString()}));
    QCOMPARE(validated.at(1), QVariantList({"other", false, 0, "unavailable"}));

    QSignalSpy loaded(catalog, &CatalogFacade::hydraLibrarySourcesLoaded);
    QSignalSpy failed(catalog, &CatalogFacade::hydraLibrarySourcesFailed);
    const QVariantList sources{QVariantMap{{"name", "fixture"}}};
    emit catalog->m_hydraLibrary->loaded(sources);
    emit catalog->m_hydraLibrary->failed("offline");
    QCOMPARE(loaded.size(), 1);
    QCOMPARE(loaded.first().first().toList(), sources);
    QCOMPARE(failed.size(), 1);
    QCOMPARE(failed.first().first().toString(), QString("offline"));
}

void CoreFlowTests::facadeHooks()
{
    CoreController core;
    const auto& catalog = core.m_catalogController->m_hooks;
    QVERIFY(catalog.prepareEntry);
    QVERIFY(catalog.mergedEntriesReady);
    QVERIFY(catalog.rebuildIdIndex);
    QVERIFY(catalog.cacheReplaced);
    QVERIFY(catalog.applyFilter);
    QVERIFY(catalog.rebuildGenres);
    QVERIFY(catalog.warmCovers);
    QVERIFY(catalog.catalogReady);
    CatalogEntry entry;
    entry.id = "wiring-hooks";
    entry.title = "Wiring hooks";
    entry.coverUrl = "https://example.org/cover";
    catalog.prepareEntry(entry);
    QVERIFY(entry.coverUrl.isEmpty());
    QCOMPARE(entry.remoteCoverUrl, QString("https://example.org/cover"));
    core.m_catalogCache = {entry};
    catalog.rebuildIdIndex();
    QCOMPARE(core.m_catalogIdToCacheIndex.value(entry.id, -1), 0);

    const auto& launch = core.m_launchController->m_hooks;
    QVERIFY(launch.notice);
    QVERIFY(launch.ensureRuntime);
    QVERIFY(launch.touchLastPlayed);
    QVERIFY(launch.playtimeProgress);
    QVERIFY(launch.setOnlineFixEnabled);
    QVERIFY(launch.setSelectedLaunchOption);
    launch.notice("launch notice");
    QCOMPARE(core.userNotice(), QString("launch notice"));
    LibraryGame game;
    game.id = entry.id;
    game.title = entry.title;
    core.m_libraryStore.upsertGame(game);
    core.libraryFacade()->syncLibraryFromStore();
    launch.setSelectedLaunchOption(game.id, "desktop");
    QCOMPARE(core.m_libraryStore.gameById(game.id)->selectedLaunchOptionId, QString("desktop"));
    QCOMPARE(core.m_library.gameById(game.id)->selectedLaunchOptionId, QString("desktop"));
    LibraryStore saved;
    QTRY_VERIFY((saved.load(), saved.gameById(game.id) != nullptr));
    QCOMPARE(saved.gameById(game.id)->selectedLaunchOptionId, QString("desktop"));
    launch.playtimeProgress(game.id, 1000, 1000, false);
    QCOMPARE(core.m_libraryStore.gameById(game.id)->playtimeMs, 1000);
    QCOMPARE(core.m_library.gameById(game.id)->playtimeMs, 1000);
    launch.touchLastPlayed(game.id);
    QVERIFY(!core.m_libraryStore.gameById(game.id)->lastPlayedAt.isEmpty());
}

void CoreFlowTests::moveJobResult_data()
{
    QTest::addColumn<bool>("missing");
    QTest::newRow("moved") << false;
    QTest::newRow("missing source") << true;
}

void CoreFlowTests::moveJobResult()
{
    QFETCH(bool, missing);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    GameMoveWork work;
    work.gameId = "move-fixture";
    work.title = "Move fixture";
    work.sourceId = "fixture";
    work.coverUrl = "file:///cover";
    work.targetLibraryId = "target";
    work.fromPath = dir.filePath("from");
    work.toPath = dir.filePath("to");
    if (!missing) {
        QVERIFY(QDir().mkpath(work.fromPath));
        QFile payload(work.fromPath + "/data");
        QVERIFY(payload.open(QIODevice::WriteOnly));
        QCOMPARE(payload.write("abc"), 3);
    }
    CoreController core;
    core.installFacade()->startGameMove(work);
    QString id;
    for (const auto& job : core.m_jobStore.jobs()) {
        if (job.entryId == work.gameId && job.status == "moving")
            id = job.id;
    }
    QVERIFY(!id.isEmpty());
    const JobEntry initial = *core.m_jobStore.jobById(id);
    QCOMPARE(initial.kind, JobKind::Move);
    QCOMPARE(initial.title, QString("Moving Move fixture"));
    QCOMPARE(initial.sourceId, work.sourceId);
    QCOMPARE(initial.coverUrl, work.coverUrl);
    QCOMPARE(initial.libraryId, work.targetLibraryId);
    QCOMPARE(initial.savePath, work.toPath);
    QCOMPARE(initial.progress, 0);
    QCOMPARE(initial.detail, QString::fromUtf8("Preparing…"));
    QSignalSpy notices(&core, &CoreController::userNoticeChanged);
    QTRY_COMPARE(core.m_jobStore.jobById(id)->status, missing ? "failed" : "completed");
    const auto& job = *core.m_jobStore.jobById(id);
    QCOMPARE(job.progress, missing ? 0 : 100);
    QVERIFY(!job.completedAt.isEmpty());
    QCOMPARE(notices.size(), 1);
    if (missing) {
        QCOMPARE(job.detail, "Missing source or destination already exists: " + work.toPath);
        QCOMPARE(core.userNotice(), "Could not move: " + job.detail);
    } else {
        QCOMPARE(job.totalBytes, 3);
        QCOMPARE(job.bytesDownloaded, 3);
        QVERIFY(job.detail.isEmpty());
        QCOMPARE(core.userNotice(), QString("Game moved: Move fixture"));
        QVERIFY(!QFileInfo::exists(work.fromPath));
        QFile moved(work.toPath + "/data");
        QVERIFY(moved.open(QIODevice::ReadOnly));
        QCOMPARE(moved.readAll(), QByteArray("abc"));
    }
}

void CoreFlowTests::shutdownIsIdempotent()
{
    CoreController core;
    QSignalSpy running(core.libraryFacade(), &LibraryFacade::runningGameChanged);
    core.prepareShutdown();
    QVERIFY(core.m_pluginCallsBlocked);
    QVERIFY(core.m_prepareShutdownDone);
    QVERIFY(!core.libraryFacade()->gameRunning());
    QCOMPARE(running.size(), 0);
    core.m_pluginCallsBlocked = false;
    core.prepareShutdown();
    QVERIFY(!core.m_pluginCallsBlocked);
}

void CoreFlowTests::shutdownAfterDataClear()
{
    CoreController core;
    core.m_applicationDataCleared = true;
    core.prepareShutdown();
    QVERIFY(!core.m_prepareShutdownDone);
    QVERIFY(!core.m_pluginCallsBlocked);
    core.m_applicationDataCleared = false;
}

int main(int argc, char* argv[])
{
#ifdef Q_OS_WIN
    if (argc == 3 && QByteArray(argv[1]) == "run" && QByteArray(argv[2]) == "C:\\arachnel\\steam.exe")
        return 0;
#endif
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
