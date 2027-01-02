// Downloads and installs as jobs: completion, plugin installs, retries and restarts.
// Part of core_flow_tests (the class is declared in core_flow_tests.h).
#include "core_flow_tests.h"
#include "game_update_service.h"

namespace {

// Restores a test-only process environment variable when the test leaves scope.
class ScopedEnvVar
{
public:
    ScopedEnvVar(const char* name, const QByteArray& value)
        : m_name(name), m_old(qgetenv(name)), m_had(qEnvironmentVariableIsSet(name))
    {
        qputenv(name, value);
    }
    ~ScopedEnvVar()
    {
        if (m_had)
            qputenv(m_name, m_old);
        else
            qunsetenv(m_name);
    }
    void set(const QByteArray& value) { qputenv(m_name, value); }
    ScopedEnvVar(const ScopedEnvVar&) = delete;
    ScopedEnvVar& operator=(const ScopedEnvVar&) = delete;

private:
    const char* m_name;
    QByteArray m_old;
    bool m_had = false;
};

} // namespace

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
    QTest::newRow("missing HTTP artifact") << "missing-http" << "Download files not found";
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
    if (scenario == "missing-http") {
        job.httpDownload = true;
        job.savePath = files.path();
        job.artifactPath = files.filePath("deleted.zip");
    }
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

void CoreFlowTests::autoUpdateReportsOnlyStartedJobs()
{
    const QString root = PluginHost::writablePluginsDir();
    QVERIFY(QDir().mkpath(root));
    QTemporaryDir plugins(QDir(root).filePath("auto-update-XXXXXX"));
    CoreController core;
    loadInstallPlugin(core.m_pluginHost, plugins);
    QVERIFY(core.m_pluginHost->pluginOwnsDownload("boundary-test"));
    core.m_settings.setAutoInstallUpdates(true);
    LibraryGame game;
    game.id = "auto-update";
    game.hasUpdate = true;
    core.m_libraryStore.setGames({game});
    CatalogEntry offer;
    offer.id = game.id;
    offer.sourceId = "boundary-test";
    const QVector<CatalogEntry> catalog{offer};
    QStringList notices;
    int requests = 0;
    bool active = false;
    GameUpdateService::Hooks hooks;
    hooks.entryHasActiveJob = [&](const QString&) { return active; };
    hooks.updateCatalogEntry = [&](const QString&) { active = ++requests == 2; };
    hooks.notice = [&](const QString& message) { notices.append(message); };
    GameUpdateService updates(&core.m_libraryStore, &core.m_settings, core.m_pluginHost,
                              nullptr, &catalog, hooks);
    updates.runAutoInstallUpdates();
    QCOMPARE(requests, 1);
    QVERIFY(notices.isEmpty());
    updates.runAutoInstallUpdates();
    QCOMPARE(notices, QStringList{"Started 1 update(s)"});
    updates.runAutoInstallUpdates();
    QCOMPARE(requests, 2);
    QCOMPARE(notices.size(), 1);
    core.m_settings.setAutoInstallUpdates(false);
}

void CoreFlowTests::updateProbeFlagsAndClears()
{
    const QString root = PluginHost::writablePluginsDir();
    QVERIFY(QDir().mkpath(root));
    QTemporaryDir plugins(QDir(root).filePath("update-probe-XXXXXX"));
    QVERIFY(plugins.isValid());
    QTemporaryDir install;
    QVERIFY(install.isValid());

    ScopedEnvVar probeEnabled("SPROUT_TEST_UPDATE_PROBE", "1");
    ScopedEnvVar probeResult("SPROUT_TEST_UPDATE_PROBE_RESULT", R"({"result":"update"})");
    CoreController core;
    loadInstallPlugin(core.m_pluginHost, plugins);
    QVERIFY(core.m_pluginHost->pluginHasUpdateProbe("boundary-test"));

    LibraryGame game;
    game.id = "probe-update-game";
    game.title = "Probe Update Game";
    game.sourceId = "boundary-test";
    game.installPath = install.path();
    game.steamAppId = "1203620";
    game.version = "27410447";
    core.m_libraryStore.setGames({game});

    // The catalog row has no newer markers: only the plugin probe can find the update.
    CatalogEntry remote;
    remote.id = game.id;
    remote.sourceId = game.sourceId;
    remote.steamAppId = game.steamAppId;
    core.m_catalogCache = {remote};
    core.catalogFacade()->rebuildCatalogIdIndex();
    QVERIFY(core.m_gameUpdates);

    // A normal recalculation also starts the probe for an unmarked installed game; the
    // asynchronous answer then flags the update without any catalog marker changing.
    QCOMPARE(core.m_gameUpdates->recalculateLibraryUpdates(false), 0);
    core.m_pluginHost->waitForInFlightPluginWorkers();
    QTRY_VERIFY_WITH_TIMEOUT(core.m_libraryStore.gameById(game.id)->hasUpdate, 2000);

    // A manual check re-probes an already flagged game and clears a probe-only flag when the
    // source says the installed files are current again.
    probeResult.set(R"({"result":"up_to_date"})");
    core.m_gameUpdates->checkUpdates(true);
    core.m_pluginHost->waitForInFlightPluginWorkers();
    QTRY_VERIFY_WITH_TIMEOUT(!core.m_libraryStore.gameById(game.id)->hasUpdate, 2000);

    // An up_to_date result is cached long enough that a normal recalculation does not probe
    // again right away, even if the source would now answer differently.
    probeResult.set(R"({"result":"update"})");
    core.m_gameUpdates->recalculateLibraryUpdates(false);
    QTest::qWait(50);
    core.m_pluginHost->waitForInFlightPluginWorkers();
    QCoreApplication::processEvents();
    QVERIFY(!core.m_libraryStore.gameById(game.id)->hasUpdate);

    // Probe errors, malformed answers and plugin failures are never updates.
    probeResult.set(R"({"result":"error"})");
    core.m_gameUpdates->checkUpdates(true);
    core.m_pluginHost->waitForInFlightPluginWorkers();
    QCoreApplication::processEvents();
    QVERIFY(!core.m_libraryStore.gameById(game.id)->hasUpdate);

    probeResult.set("not json");
    core.m_gameUpdates->checkUpdates(true);
    core.m_pluginHost->waitForInFlightPluginWorkers();
    QCoreApplication::processEvents();
    QVERIFY(!core.m_libraryStore.gameById(game.id)->hasUpdate);

    {
        ScopedEnvVar probeFail("SPROUT_TEST_UPDATE_PROBE_FAIL", "1");
        probeResult.set(R"({"result":"update"})");
        core.m_gameUpdates->checkUpdates(true);
        core.m_pluginHost->waitForInFlightPluginWorkers();
        QCoreApplication::processEvents();
        QVERIFY(!core.m_libraryStore.gameById(game.id)->hasUpdate);
    }

    // A fresh probe-found flag is trusted across recalculations...
    probeResult.set(R"({"result":"update"})");
    core.m_gameUpdates->checkUpdates(true);
    core.m_pluginHost->waitForInFlightPluginWorkers();
    QTRY_VERIFY_WITH_TIMEOUT(core.m_libraryStore.gameById(game.id)->hasUpdate, 2000);
    QCOMPARE(core.m_gameUpdates->recalculateLibraryUpdates(false), 1);
    QVERIFY(core.m_libraryStore.gameById(game.id)->hasUpdate);

    // ...but install commit clearing hasUpdate invalidates it: the recalculation right after
    // commit must not put the chip back, and the following one probes the new marker.
    LibraryGame committed = *core.m_libraryStore.gameById(game.id);
    committed.hasUpdate = false;
    core.m_libraryStore.upsertGame(committed);
    QCOMPARE(core.m_gameUpdates->recalculateLibraryUpdates(false), 0);
    QCoreApplication::processEvents();
    QVERIFY(!core.m_libraryStore.gameById(game.id)->hasUpdate);
    core.m_gameUpdates->recalculateLibraryUpdates(false);
    core.m_pluginHost->waitForInFlightPluginWorkers();
    QTRY_VERIFY_WITH_TIMEOUT(core.m_libraryStore.gameById(game.id)->hasUpdate, 2000);

    // A stopping host starts no new probe and never invokes its callback.
    bool called = false;
    core.m_pluginHost->requestOwnedDownloadStop();
    QVERIFY(!core.m_pluginHost->probeUpdateAsync(
        "boundary-test", R"({"appId":"1203620","installPath":"x"})",
        [&](const QByteArray&) { called = true; }));
    QCoreApplication::processEvents();
    QVERIFY(!called);
}

void CoreFlowTests::forceUpdateEntryAndDlcRisk()
{
    const QString root = PluginHost::writablePluginsDir();
    QVERIFY(QDir().mkpath(root));
    QTemporaryDir plugins(QDir(root).filePath("force-update-XXXXXX"));
    QVERIFY(plugins.isValid());
    QTemporaryDir install;
    QVERIFY(install.isValid());
    CoreController core;
    loadInstallPlugin(core.m_pluginHost, plugins);
    QVERIFY(core.m_pluginHost->pluginOwnsDownload("boundary-test"));
    QVERIFY(!core.m_pluginHost->pluginHasUpdateProbe("boundary-test"));

    CatalogEntry entry;
    entry.id = "force-update-game";
    entry.title = "Force Update Game";
    entry.sourceId = "boundary-test";
    entry.steamAppId = "480";
    entry.addons = {{.id = "dlc", .title = "Expansion", .contentAvailable = false}};
    core.m_catalogCache = {entry};
    core.catalogFacade()->rebuildCatalogIdIndex();

    LibraryGame game;
    game.id = entry.id;
    game.title = entry.title;
    game.sourceId = entry.sourceId;
    game.steamAppId = entry.steamAppId;
    game.installPath = install.path();
    game.components = {{.id = "dlc", .title = "Expansion", .installed = true}};
    core.m_libraryStore.setGames({game});

    auto* installFacade = core.installFacade();
    QVERIFY(installFacade->canForceUpdate(entry.id));
    QVERIFY(!installFacade->catalogUpdateHasDlcRisk(entry.id));
    QVERIFY(installFacade->forceUpdateDlcRisk(entry.id));

    game.hasUpdate = true;
    core.m_libraryStore.upsertGame(game);
    QVERIFY(installFacade->catalogUpdateHasDlcRisk(entry.id));
    QVERIFY(installFacade->forceUpdateDlcRisk(entry.id));

    // With no update flag, forceUpdateDlcRisk still sees unavailable installed DLC.
    game.hasUpdate = false;
    core.m_libraryStore.upsertGame(game);
    if (!core.protonReady())
        QSKIP("Starting the test plugin requires Proton on Linux");
    installFacade->forceUpdateCatalogEntry(entry.id);
    const JobEntry* job = nullptr;
    for (const JobEntry& each : core.m_jobStore.jobs()) {
        if (each.entryId == entry.id)
            job = &each;
    }
    QVERIFY2(job, qPrintable(core.userNotice()));
    QCOMPARE(job->kind, JobKind::Update);
    core.m_pluginHost->waitForInFlightPluginWorkers();
}

void CoreFlowTests::restartOwnedDownload_data()
{
    // Expected uses {game} {lib} {downloads} {install} placeholders; empty = the restart refuses.
    QTest::addColumn<QString>("scenario");
    QTest::addColumn<bool>("started");
    QTest::addColumn<QString>("expected");
    QTest::newRow("not a plugin job") << "torrent" << false << "";
    QTest::newRow("plugin not loaded") << "no-plugin" << false << "Plugin not loaded: missing-plugin";
    QTest::newRow("retry verify while running") << "verify-running" << false
        << "Close Restart Game before verifying its files";
    QTest::newRow("retry update while running") << "update-running" << false
        << "Close Restart Game before updating its files";
    QTest::newRow("external update while running") << "update-external-running" << false
        << "Close Restart Game before updating its files";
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
    if (scenario == "update" || scenario == "verify" || scenario.endsWith("-running")) {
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
    job.pluginDownload = scenario != "torrent" && scenario != "update-external-running";
    job.kind = scenario.startsWith("update") ? JobKind::Update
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

    if (scenario.endsWith("-running")) {
        job.status = "failed";
        core.m_jobStore.upsertJob(job);
        core.m_jobs.setJobs({job});
        core.m_launchController->m_gameId = entry.id;
        core.installFacade()->retryJob(job.id);
        core.m_launchController->m_gameId.clear();
        if (!job.pluginDownload) {
            QCOMPARE(notices, QStringList{expected});
            QCOMPARE(core.m_jobStore.jobById(job.id)->status, QString("failed"));
            return;
        }
    } else {
        QCOMPARE(core.installFacade()->restartPluginOwnedDownload(job.id), started);
    }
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
