// Installed games: removal, rescans, install commits and executable choice.
// Part of core_flow_tests (the class is declared in core_flow_tests.h).
#include "core_flow_tests.h"
#include "steamless_service.h"

#ifdef Q_OS_WIN
void CoreFlowTests::bundledToolCopyFailure()
{
    if (!qEnvironmentVariableIsEmpty("ARACHNEL_STEAMLESS_PATH"))
        QSKIP("An external CLI overrides the bundled tool.");
    const QDir data(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation));
    const QDir kit(data.filePath("kits/steamfix/steamless"));
    QVERIFY(kit.mkpath("Plugins"));
    for (const auto name : {"Steamless.CLI.exe", "Plugins/dependency.dll"}) {
        QFile file(kit.filePath(name));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write("fixture"), 7);
    }
    SteamlessService service({});
    QSignalSpy available(&service, &SteamlessService::toolAvailableChanged);
    const auto dependency = QDir::toNativeSeparators(kit.filePath("Plugins/dependency.dll"));
    HANDLE lock = CreateFileW(dependency.toStdWString().c_str(), GENERIC_READ, 0, nullptr,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    QVERIFY(lock != INVALID_HANDLE_VALUE);
    QString error;
    const bool installed = service.ensureTool(&error);
    CloseHandle(lock);
    QVERIFY(!installed);
    QVERIFY(!error.isEmpty());
    QVERIFY(!service.isAvailable());
    QCOMPARE(available.size(), 0);
    QVERIFY(service.ensureTool());
    QCOMPARE(available.size(), 1);
    QVERIFY(QFileInfo(service.cliPath()).dir().exists("Plugins/dependency.dll"));
    QVERIFY(QFile::remove(service.cliPath()));
    QVERIFY(QFile::remove(kit.filePath("Steamless.CLI.exe")));
}
#endif

void CoreFlowTests::removeGameProtectsSharedPaths_data()
{
    QTest::addColumn<QString>("protectedPath");
    QTest::addColumn<QString>("otherInstallPath");

    QTest::newRow("contains another game") << QStringLiteral("manual-installs")
                                          << QStringLiteral("manual-installs/other-game");
    QTest::newRow("inside another game") << QStringLiteral("other-game/bin")
                                         << QStringLiteral("other-game");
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
    QVERIFY(QFileInfo::exists(game.installPath));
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

void CoreFlowTests::moveGameProtectsSharedAndMissingInstalls()
{
    QTemporaryDir files;
    QVERIFY(files.isValid());
    SettingsStore settings;
    settings.storageLibraries()->setLibraries(
        {{"a", "Library A", files.filePath("a"), true},
         {"b", "Library B", files.filePath("b"), false}});
    LibraryStore store;
    JobStore jobs;
    LibraryGame game;
    game.id = "test-game";
    game.libraryId = "a";
    game.installPath = files.filePath("shared");
    LibraryGame other;
    other.id = "other";
    other.installPath = files.filePath("shared/other");
    QVERIFY(QDir().mkpath(other.installPath));
    QVERIFY(QDir().mkpath(settings.gameDirFor("a", game.id)));
    store.upsertGame(game);
    store.upsertGame(other);

    QString moved;
    LibraryController::Hooks hooks;
    hooks.notice = [](const QString&) {};
    hooks.moveGameAsync = [&](const GameMoveWork& work) { moved = work.fromPath; };
    LibraryController controller(nullptr, nullptr, &store, &jobs, &settings, nullptr, nullptr, hooks);
    QVERIFY(!controller.canWipePaths({game.installPath}));
    QVERIFY(controller.canWipePaths({files.filePath("unused")}));
    controller.moveGame(game.id, "b");
    QVERIFY(moved.isEmpty());
    store.removeGame(other.id);
    JobEntry job;
    job.entryId = "pending-download";
    job.savePath = other.installPath;
    jobs.setJobs({job});
    controller.moveGame(game.id, "b");
    QVERIFY(moved.isEmpty());

    job.entryId = game.id;
    job.kind = JobKind::Move;
    job.status = "moving";
    jobs.setJobs({job});
    controller.removeEntry(game.id, true);
    QVERIFY(store.gameById(game.id));
    QVERIFY(QFileInfo::exists(game.installPath));
    jobs.setJobs({});
    game.installPath = files.filePath("offline");
    store.upsertGame(game);
    controller.moveGame(game.id, "b");
    QVERIFY(moved.isEmpty());
    game.installPath.clear();
    store.upsertGame(game);
    controller.moveGame(game.id, "b");
    QCOMPARE(moved, settings.gameDirFor("a", game.id));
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
    auto* facade = core.libraryFacade();
    QSignalSpy started(facade, &LibraryFacade::installedGamesScanStarted);
    QSignalSpy finished(facade, &LibraryFacade::installedGamesScanFinished);
    facade->scanInstalledGames();
    facade->scanInstalledGames();
    QCOMPARE(started.size(), 1);
    QVERIFY(finished.isEmpty());
    if (!alreadyKnown)
        QVERIFY(!core.m_libraryStore.gameById(expectedId));
    QTRY_COMPARE(finished.size(), 1);
    QCOMPARE(finished.first().at(0).toInt(), alreadyKnown ? 0 : 1);
    QCOMPARE(finished.first().at(1).toInt(), alreadyKnown ? 1 : 0);
    QCOMPARE(finished.first().at(2).toInt(), 0);
    QVERIFY(!finished.first().at(3).toString().isEmpty());

    const auto* game = core.m_libraryStore.gameById(expectedId);
    QVERIFY(game);
    QCOMPARE(game->installPath, alreadyKnown ? QString() : installPath);
    if (!alreadyKnown) {
        QCOMPARE(game->title, entry.title);
        QCOMPARE(game->sourceId, expectedSourceId);
    }

    // The second pass sees a known path (or marker id) and a missing drive.
    core.m_settings.storageLibraries()->setLibraries({
        {"test-library", "Test", library.path(), true},
        {"missing", "Missing", library.filePath("missing"), false}});
    facade->scanInstalledGames();
    QCOMPARE(started.size(), 2);
    QTRY_COMPARE(finished.size(), 2);
    QCOMPARE(finished.last().at(0).toInt(), 0);
    QCOMPARE(finished.last().at(1).toInt(), 1);
    QCOMPARE(finished.last().at(2).toInt(), 1);
    QVERIFY(finished.last().at(3).toString() != finished.first().at(3).toString());

    if (alreadyKnown) {
        // An empty, readable drive must not look like a failed scan.
        const QString empty = library.filePath("empty");
        QVERIFY(QDir().mkpath(empty));
        core.m_settings.storageLibraries()->setLibraries({{"empty", "Empty", empty, true}});
        facade->scanInstalledGames();
        QTRY_COMPARE(finished.size(), 3);
        QCOMPARE(finished.last().at(0).toInt(), 0);
        QCOMPARE(finished.last().at(1).toInt(), 0);
        QCOMPARE(finished.last().at(2).toInt(), 0);
        const auto emptyMessage = finished.last().at(3).toString();
        QVERIFY(!emptyMessage.isEmpty());

        QVERIFY(QDir().rmdir(empty));
        facade->scanInstalledGames();
        QTRY_COMPARE(finished.size(), 4);
        QCOMPARE(finished.last().at(2).toInt(), 1);
        QVERIFY(finished.last().at(3).toString() != emptyMessage);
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
    QTest::newRow("small game in a subfolder") << QStringList{"bin/Game.exe:1"} << QString() << QString("bin/Game.exe");
    QTest::newRow("best of several small ones") << QStringList{"a/b/Tool.exe:3", "bin/Game.exe:1"} << QString() << QString("bin/Game.exe");
    QTest::newRow("small launcher on its own") << QStringList{"Launcher.exe:1"} << QString() << QString("Launcher.exe");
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

void CoreFlowTests::downloadWithSmallExecutable_data()
{
    // "name:MiB" as in gameExecutableScoring.
    QTest::addColumn<QStringList>("files");
    QTest::addColumn<QString>("method");
    QTest::newRow("tool beside an archive") << QStringList{"Game.part1.rar:1", "Tools/QuickSFV.exe:1"} << QString("portable-archive");
    QTest::newRow("game beside an archive") << QStringList{"Game.part1.rar:1", "Game.exe:1"} << QString("portable-ready");
    QTest::newRow("big game in a subfolder") << QStringList{"Game.part1.rar:1", "bin/Game.exe:40"} << QString("portable-ready");
}

void CoreFlowTests::downloadWithSmallExecutable()
{
    QFETCH(QStringList, files);
    QFETCH(QString, method);
    QTemporaryDir root;
    QVERIFY(root.isValid());
    for (const QString& spec : files) {
        const QString path = root.filePath(spec.section(QLatin1Char(':'), 0, 0));
        QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QVERIFY(file.resize(spec.section(QLatin1Char(':'), 1).toLongLong() * 1024 * 1024));
    }
    // An archive that counted as an installed game would never be extracted.
    QCOMPARE(analyzeDownloadPath(root.path()).methodId, method);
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
