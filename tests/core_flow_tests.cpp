// Facade wiring and shutdown tests, plus main(). The other core flow tests are in
// core_flow_tests_{launch,install,jobs,catalog}.cpp.
#include "core_flow_tests.h"
#include <QSettings>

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
    app.setOrganizationName(QStringLiteral("SproutTests"));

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
    // Keep the same settings identity across facade calls without touching the registry.
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, testData.path());

    CoreFlowTests tests;
    return QTest::qExec(&tests, argc, argv);
}
