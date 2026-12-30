// Catalog publication, disk loads, DLC lookups and the CLI entry points.
// Part of core_flow_tests (the class is declared in core_flow_tests.h).
#include "core_flow_tests.h"

#include <QTcpServer>
#include <QTcpSocket>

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

void CoreFlowTests::catalogMissingPayloadRequiresFullResponse()
{
    const QString id = QStringLiteral("metadata-only-fixture");
    CatalogDiskCache::saveMeta(id, "old-key", "old-etag");
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    SourcePluginModel sources;
    sources.setPlugins({SourcePluginInfo{.id = id,
        .catalogUrl = QStringLiteral("http://127.0.0.1:%1/feed").arg(server.serverPort())}});
    CatalogModel model;
    QVector<CatalogEntry> cache;
    CatalogController controller(&model, &sources, nullptr, &cache, {});
    controller.loadCatalogSourceNow(id);
    QTRY_VERIFY(server.hasPendingConnections());
    QTcpSocket* socket = server.nextPendingConnection();
    QTRY_VERIFY(socket->peek(socket->bytesAvailable()).contains("\r\n\r\n"));
    QVERIFY(!socket->readAll().toLower().contains("if-none-match:"));
    controller.m_loader->cancelActive();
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
    controller.m_catalogHttpLoadActive = hasUrl;
    if (invalid)
        controller.m_loadingSourceIds.insert(id);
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

    if (!hasUrl) {
        QVERIFY(notices.contains(QStringLiteral("No catalog URL configured for source ") + id));
        QCOMPARE(counts.size(), 0);
        QCOMPARE(controller.catalogsBySource().contains(id), inMemory);
        QVERIFY(!controller.m_loadingSourceIds.contains(id));
        QVERIFY(controller.m_deferredRevalidations.isEmpty());
        if (invalid)
            QVERIFY(!CatalogSnapshot::exists(id));
        return;
    }
    QVERIFY(!notices.contains(QStringLiteral("No catalog URL configured for source ") + id));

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

static void loadSteamDlcFixture(PluginHost* host, const QTemporaryDir& pluginDir)
{
    const QString pluginLibrary = QStringLiteral(CORE_FLOW_STEAMIDRA_TEST_PLUGIN);
    QVERIFY(QFile::copy(pluginLibrary, pluginDir.filePath(QFileInfo(pluginLibrary).fileName())));
    QFile manifest(pluginDir.filePath("plugin.json"));
    QVERIFY(manifest.open(QIODevice::WriteOnly));
    QVERIFY(manifest.write(R"({"id":"steamidra","name":"Steamidra Test","library":"core_flow_steamidra_test_plugin","apiVersion":4})") > 0);
    manifest.close();
    host->scan();
    QVERIFY2(host->hasPlugin("steamidra"),
             qPrintable(host->lastLoadRejectReason()));
    QVERIFY(host->pluginCatalogEntryLayoutTrusted("steamidra"));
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
    loadSteamDlcFixture(core.m_pluginHost, pluginDir);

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

void CoreFlowTests::installedGameDlc()
{
    QTemporaryDir files;
    QVERIFY(files.isValid());
    const QString pluginsRoot = PluginHost::writablePluginsDir();
    QVERIFY(QDir().mkpath(pluginsRoot));
    QTemporaryDir pluginDir(QDir(pluginsRoot).filePath("dlc-test-XXXXXX"));
    QVERIFY(pluginDir.isValid());
    CoreController core;
    loadSteamDlcFixture(core.m_pluginHost, pluginDir);
    CatalogEntry entry;
    entry.id = "steam-480";
    entry.title = "Fixture";
    entry.sourceId = "steamidra";
    entry.steamAppId = "480";
    entry.addons = {{.id = "steam-481", .title = "First"},
                    {.id = "steam-482", .title = "Second"},
                    {.id = "steam-483", .title = "Third", .contentAvailable = false}};
    core.m_catalogCache = {entry};
    core.catalogFacade()->rebuildCatalogIdIndex();
    LibraryGame game;
    game.id = entry.id;
    game.title = entry.title;
    game.sourceId = entry.sourceId;
    game.installPath = files.path();
    game.components = {{.id = "steam-481", .title = "DLC 481", .installed = true}};
    core.m_libraryStore.setGames({game});
    QFile marker(files.filePath(".arachnel-steamidra"));
    QVERIFY(marker.open(QIODevice::WriteOnly));
    marker.write(R"({"selectedDlc":["484"]})");
    marker.close();
    auto* install = core.installFacade();
    const auto rows = install->gameDlc(game.id);
    QCOMPARE(rows.size(), 4);
    QCOMPARE(rows.at(0).toMap().value("title").toString(), QString("First"));
    QVERIFY(rows.at(0).toMap().value("installed").toBool());
    QVERIFY(rows.at(3).toMap().value("installed").toBool());
    QVERIFY(!rows.at(2).toMap().value("available").toBool());
    QVERIFY(install->installGameDlc(game.id, {}).isEmpty());
    QVERIFY(install->installGameDlc(game.id, {"steam-481"}).isEmpty());
    QVERIFY(install->installGameDlc(game.id, {"steam-482", "steam-483"}).isEmpty());
    QVERIFY(install->installGameDlc(game.id, {"steam-999"}).isEmpty());
    if (!core.protonReady())
        QSKIP("Starting the test plugin requires Proton on Linux");
    const QString jobId = install->installGameDlc(game.id, {"steam-482"});
    QVERIFY2(!jobId.isEmpty(), qPrintable(core.userNotice()));
    const auto* job = core.m_jobStore.jobById(jobId);
    QVERIFY(job && job->addonIdsRecorded);
    QCOMPARE(job->addonIds, QStringList({"steam-481", "steam-484", "steam-482"}));
    QVERIFY(install->gameDlc(game.id).at(1).toMap().value("requested").toBool());
    QVERIFY(install->installGameDlc(game.id, {"steam-482"}).isEmpty());
    core.m_pluginHost->waitForInFlightPluginWorkers();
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
    QCOMPARE(core.userNotice(), QString("owned-install is busy - wait for its current task to finish"));
    QCOMPARE(core.m_jobStore.jobs().size(), jobs + 1);
    QVERIFY(!core.m_libraryStore.gameById(entry.id));
    QVERIFY(core.installFacade()->installResolvedCatalogEntry(entry, {}, {}, {}).isEmpty());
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
