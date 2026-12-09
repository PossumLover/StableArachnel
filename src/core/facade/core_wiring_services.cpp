#include "core_controller_impl.h"

#include <QDateTime>
#include <QDebug>
#include <QTimer>
#include <QWriteLocker>

#include "social_controller.h"

namespace arachnel::core {

void CoreController::initializeServices()
{
    // Each step uses services the steps before it created: keep the order.
    wireCatalogServices();
    wireJobServices();
    auto* installSession = wireInstallServices();
    wireLibraryServices();
    wireLaunchServices();
    createInstallFacade(installSession);
    connect(m_jobOrchestrator, &JobOrchestrator::pluginDownloadResumeRequested,
            m_installFacade, &InstallFacade::restartPluginOwnedDownload);
    m_jobOrchestrator->setFinishedJobKeepPredicate([install = m_installFacade](const JobEntry& job) {
        return install->canManualInstallJob(job.id) || install->canRetryJobInstall(job.id);
    });
    m_jobOrchestrator->restoreJobs();
    m_installFacade->resumePluginOwnedDownloads();
    connect(&m_jobs, &JobModel::jobsChanged, this, &CoreController::syncInstallKindProbeSuspension);
    connect(&m_settings, &SettingsStore::debridChanged, this, &CoreController::syncInstallKindProbeSuspension);
    syncInstallKindProbeSuspension();
    // Queued: some paths update the model before the store, and the check reads the store.
    connect(&m_jobs, &JobModel::jobsChanged, m_libraryFacade, &LibraryFacade::resumeDeferredLibraryHealth,
            Qt::QueuedConnection);
    wireAppAndPluginUpdates();
    wireProtonServices();
    wireSourceLoaders();
    wireDownloadResults();
}

void CoreController::wireCatalogServices()
{
    m_metadataService = new GameMetadataService(this);
    {
        const QUrl catalogUrl(m_settings.catalogUrlForSource(QStringLiteral("steamidra")));
        if (catalogUrl.isValid() && !catalogUrl.host().isEmpty()) {
            const QString base = QStringLiteral("%1://%2")
                                     .arg(catalogUrl.scheme().isEmpty() ? QStringLiteral("https")
                                                                        : catalogUrl.scheme(),
                                          catalogUrl.authority());
            m_metadataService->setSizeApiBaseUrl(base);
        } else {
            m_metadataService->setSizeApiBaseUrl(QStringLiteral("https://ryuu.badkiko.ru"));
        }
    }
    wireCatalogCovers();
    CatalogController::Hooks catalogHooks;
    catalogHooks.prepareEntry = [this](CatalogEntry& entry) { applyCachedMetadata(entry); };
    catalogHooks.mergedEntriesReady = [this](QVector<CatalogEntry>& entries,
                                             const QStringList& sourceIds, const QString& query) {
        if (!m_installKindProbe)
            return;
        // applyCachedKinds is non-const and would detach a shared QVector.
        bool anyMagnet = false;
        for (const CatalogEntry& entry : std::as_const(entries)) {
            if (!entry.magnetUris.isEmpty()) {
                anyMagnet = true;
                break;
            }
        }
        if (!anyMagnet)
            return;
        m_installKindProbe->applyCachedKinds(entries);
        for (const QString& sourceId : sourceIds)
            m_installKindProbe->queueCatalog(sourceId, entries, query);
    };
    catalogHooks.rebuildIdIndex = [this]() {
        rebuildCatalogIdIndex();
        if (m_catalogCovers) {
            m_catalogCovers->rebuildRemoteCoverIndex();
            m_catalogCovers->clearFailedCoverHints();
        }
    };
    catalogHooks.cacheReplaced = [this]() {
        if (m_catalogFilters)
            m_catalogFilters->invalidateTable();
    };
    catalogHooks.applyFilter = [this](const QString& query) { applyCatalogFilter(query); };
    catalogHooks.rebuildGenres = [this]() { rebuildAvailableCatalogGenres(); };
    catalogHooks.warmCovers = [this]() {
        QTimer::singleShot(750, this, [this]() { warmActiveCatalogCovers(); });
    };
    catalogHooks.catalogReady = [this]() { onCatalogReady(); };
    m_catalogController =
        new CatalogController(&m_catalog, &m_sources, m_pluginHost, &m_catalogCache,
                              std::move(catalogHooks), this);
    m_catalogController->setMergedCacheLock(&m_catalogCacheLock);
    m_catalog.setExtraEntryLookup([this](const QString& id) -> const CatalogEntry* {
        return m_catalogController ? m_catalogController->entryByIdDeep(id) : nullptr;
    });
    if (m_catalogFilters)
        m_catalogFilters->setCacheLock(&m_catalogCacheLock);
    if (m_pluginHost) {
        m_pluginHost->setBeforeUnloadHook([this](const QString& pluginId) {
            if (m_catalogController)
                m_catalogController->waitForInFlightPluginCatalogLoads();
            // Install / owned-download workers still hold ISourcePlugin* into the DSO.
            // Scoped to the plugin going away: these run for the whole length of a
            // download, so draining every plugin's workers here froze the UI.
            m_pluginHost->waitForInFlightPluginWorkers(pluginId);
        });
    }
    connect(m_catalogController, &CatalogController::catalogLoadingChanged, this,
            [this](bool) { emit catalogLoadingChanged(); });
    connect(m_catalogController, &CatalogController::catalogPartialChanged, this,
            &CoreController::catalogPartialChanged);
    connect(m_catalogController, &CatalogController::catalogStatusChanged, this,
            [this](const QString&) { emit catalogStatusChanged(); });
    connect(m_catalogController, &CatalogController::activeCatalogSourcesChanged, this,
            [this]() {
                emit activeCatalogSourceIdsChanged();
                emit activeCatalogSourceIdChanged();
            });
    connect(m_catalogController, &CatalogController::catalogCountsChanged, this,
            &CoreController::catalogCountsChanged);
    connect(m_catalogController, &CatalogController::noticeRequested, this,
            [this](const QString& message) { showNotice(message); });
}

void CoreController::wireCatalogCovers()
{
    m_coverCache = new CoverImageCache(this);
    m_trailerCache = new TrailerCache(this);
    connect(m_trailerCache, &TrailerCache::ready, this, &CoreController::trailerReady);
    connect(m_trailerCache, &TrailerCache::progress, this, &CoreController::trailerProgress);
    connect(m_trailerCache, &TrailerCache::failed, this, &CoreController::trailerFailed);
    m_catalogCovers = new CatalogCoverCoordinator(
        m_coverCache, m_metadataService, &m_settings, &m_catalog,
        [this](const QString& entryId) -> CatalogEntry* {
            const auto index = m_catalogIdToCacheIndex.constFind(repairCatalogEntryId(entryId));
            if (index != m_catalogIdToCacheIndex.cend() && index.value() >= 0
                && index.value() < m_catalogCache.size()) {
                return &m_catalogCache[index.value()];
            }
            for (CatalogEntry& entry : m_catalogCache) {
                if (entry.id == entryId)
                    return &entry;
            }
            return nullptr;
        },
        [this]() -> QVector<CatalogEntry>& { return m_catalogCache; }, this);
    m_catalogCovers->setCacheLock(&m_catalogCacheLock);

    if (qEnvironmentVariableIntValue("ARACHNEL_COVER_METRICS") > 0) {
        auto* logTimer = new QTimer(this);
        logTimer->setInterval(2000);
        QObject::connect(logTimer, &QTimer::timeout, this, [this]() {
            if (m_catalogCovers)
                qInfo().noquote() << "[cover-metrics]" << m_catalogCovers->metricsText();
        });
        logTimer->start();
    }
    connect(m_catalogCovers, &CatalogCoverCoordinator::coverApplied, this,
            [this](const QString& entryId, const QString& coverUrl) {
                // Discovery shelves use CatalogShelfModel, not CatalogModel - refresh them too.
                if (m_catalogDiscovery)
                    m_catalogDiscovery->onEntryMetadataChanged(entryId);

                // Persist only local cached covers into the library store.
                if (!coverUrl.startsWith(QStringLiteral("file:")))
                    return;
                emit catalogCoverChanged(entryId);

                const LibraryGame* existing = m_libraryStore.gameById(entryId);
                if (!existing || existing->coverUrl == coverUrl)
                    return;
                LibraryGame game = *existing;
                game.coverUrl = coverUrl;
                m_libraryStore.upsertGame(game);
                if (!m_library.replaceGame(game))
                    m_libraryFacade->syncLibraryFromStore();
            });
    connect(m_catalogCovers, &CatalogCoverCoordinator::heroCoverApplied, this,
            [this](const QString& entryId, const QString&) {
                emit catalogHeroCoverChanged(entryId);
            });
}

void CoreController::wireJobServices()
{
    m_torrentSession = new TorrentSession(this);
    m_httpSession = new HttpDownloadSession(this);
    m_jobOrchestrator = new JobOrchestrator(&m_settings, &m_jobStore, m_torrentSession,
                                            m_httpSession, &m_jobs, this);
}

InstallSessionService* CoreController::wireInstallServices()
{
    m_protonManager = new ProtonManager(this);
    InstallSessionService::Hooks installHooks;
    installHooks.showNotice = [this](const QString& message, bool addToHistory) {
        showNotice(message, addToHistory);
    };
    installHooks.findCatalogEntry = [this](const QString& entryId) {
        return findCatalogEntry(entryId);
    };
    installHooks.findCatalogAddon = [this](const CatalogEntry& entry, const QString& addonId) {
        return findCatalogAddon(entry, addonId);
    };
    installHooks.isEntryPlayable = [this](const QString& entryId) {
        return m_libraryFacade->isEntryPlayable(entryId);
    };
    installHooks.isAddonInstalled = [this](const QString& entryId, const QString& addonId) {
        return m_installFacade->isCatalogAddonInstalled(entryId, addonId);
    };
    installHooks.addonArtifactPath = [this](const QString& entryId, const QString& addonId) {
        return m_installFacade->resolveAddonArtifactPath(entryId, addonId);
    };
    installHooks.markAddonInstalled = [this](const QString& entryId, const QString& addonId,
                                             const QString& uploadDate) {
        m_installFacade->markCatalogAddonInstalled(entryId, addonId, uploadDate);
    };
    installHooks.syncCatalogInstallKind = [this](const QString& entryId, InstallKind kind) {
        syncCatalogInstallKind(entryId, kind);
    };
    installHooks.offerManualInstall = [this](const JobEntry& job) { m_installFacade->offerManualInstallForJob(job); };
    installHooks.reconcileJobInstallState = [this]() { m_installFacade->reconcileJobInstallState(); };
    installHooks.syncLibrary = [this]() { m_libraryFacade->syncLibraryFromStore(); };
    installHooks.recalculateLibraryUpdates = [this]() {
        if (!m_catalogCache.isEmpty())
            recalculateLibraryUpdates(false);
    };
    installHooks.sourceNameForId = [this](const QString& sourceId) {
        return m_sources.nameForId(sourceId);
    };
    installHooks.metadataSteamAppIdForTitle = [this](const QString& title) {
        return m_metadataService ? m_metadataService->metadataForTitle(title).steamAppId : QString();
    };
    installHooks.findGameExecutable = [](const QString& path, const QString& title) {
        return findGameExecutableInTree(path, title);
    };
    installHooks.fillProtonInstallFields = [](const QString& entryId, const QString& protonId,
                                              QString* executable, QString* compatData,
                                              QString* compatClient) {
        fillProtonInstallFields(entryId, protonId, executable, compatData, compatClient);
    };
    installHooks.gameCommitted = [this](const LibraryGame& game) {
        m_libraryFacade->queueLibraryHealthRefresh(game.id);
    };
    m_steamlessService = new SteamlessService(
        [this](const QString& message) { showNotice(message); }, this);

    // One-time Steamless setup: only downloads when the tool is missing or was
    // deleted; already-installed setups are a no-op. Delayed so it never blocks
    // startup UI (and Wine is checked first on Linux).
    QTimer::singleShot(3000, this, [this]() {
        if (m_steamlessService)
            m_steamlessService->ensureSetup();
    });

    return new InstallSessionService(&m_settings, &m_libraryStore, &m_jobStore, &m_jobs,
                                     m_jobOrchestrator, m_pluginHost, m_installAnalyzer,
                                     m_protonManager, m_steamlessService, std::move(installHooks),
                                     this);
}

void CoreController::wireLibraryServices()
{
    LibraryController::Hooks libraryHooks;
    libraryHooks.syncLibrary = [this]() { m_libraryFacade->syncLibraryFromStore(); };
    libraryHooks.removeJobs = [this](const QString& entryId) { m_installFacade->removeJobsForEntry(entryId); };
    libraryHooks.notice = [this](const QString& message) { showNotice(message); };
    libraryHooks.deleteGameFilesAsync = [this](const QStringList& paths, const QString& title) {
        // Jobs were already cancelled on the UI thread; give torrent/HTTP a beat to drop
        // file handles before the wipe worker hits the same folders (Windows locks).
        QTimer::singleShot(400, this, [this, paths, title]() {
            m_installFacade->wipeGameFilesWhenStopped(paths, title, 0);
        });
    };
    libraryHooks.moveGameAsync = [this](const GameMoveWork& work) { m_installFacade->startGameMove(work); };
    libraryHooks.findCatalogEntry = [this](const QString& entryId) {
        return findCatalogEntry(entryId);
    };
    libraryHooks.findLatestJob = [this](const QString& entryId) {
        return m_jobStore.findLatestJobForEntry(entryId);
    };
    libraryHooks.sourceWebsiteFor = [this](const QString& sourceId) {
        return sourceWebsiteFor(sourceId);
    };
    libraryHooks.detectInstallKind = [this](const QString& sourceId, const QString& path) {
        return m_installFacade->detectInstallKindForEntry(sourceId, path);
    };
    m_libraryController = new LibraryController(
        &m_library, &m_catalog, &m_libraryStore, &m_jobStore, &m_settings, m_pluginHost,
        m_metadataService, std::move(libraryHooks));

    LibraryMaintenanceService::Hooks maintenanceHooks;
    maintenanceHooks.syncLibrary = [this]() { m_libraryFacade->syncLibraryFromStore(); };
    maintenanceHooks.restorePlaceholders = [this]() { m_installFacade->restoreLibraryPlaceholders(); };
    maintenanceHooks.reconcileInstallState = [this]() { m_installFacade->reconcileJobInstallState(); };
    maintenanceHooks.retryPendingInstalls = [this]() { m_installFacade->retryPendingInstalls(); };
    m_libraryMaintenance =
        new LibraryMaintenanceService(&m_libraryStore, &m_jobStore, std::move(maintenanceHooks));

    GameUpdateService::Hooks updateHooks;
    updateHooks.syncLibrary = [this]() { m_libraryFacade->syncLibraryFromStore(); };
    updateHooks.notice = [this](const QString& message) { showNotice(message); };
    updateHooks.refreshCatalog = [this]() {
        const QString sourceId = m_sources.firstEnabledId();
        if (sourceId.isEmpty())
            showNotice(QCoreApplication::translate("Core", "No catalog sources enabled"));
        else
            refreshCatalog(sourceId);
    };
    updateHooks.entryPlayable = [this](const QString& entryId) { return m_libraryFacade->isEntryPlayable(entryId); };
    updateHooks.entryHasActiveJob = [this](const QString& entryId) {
        return m_jobStore.entryHasActiveJob(entryId);
    };
    updateHooks.updateCatalogEntry = [this](const QString& entryId) {
        m_installFacade->updateCatalogEntry(entryId);
    };
    updateHooks.catalogUpdateHasDlcRisk = [this](const QString& entryId) {
        return m_installFacade->catalogUpdateHasDlcRisk(entryId);
    };
    updateHooks.findCachedEntry = [this](const QString& entryId) -> const CatalogEntry* {
        const auto it = m_catalogIdToCacheIndex.constFind(entryId);
        if (it == m_catalogIdToCacheIndex.cend())
            return nullptr;
        const int idx = it.value();
        return (idx >= 0 && idx < m_catalogCache.size()) ? &m_catalogCache.at(idx) : nullptr;
    };
    m_gameUpdates = new GameUpdateService(&m_libraryStore, &m_settings, m_pluginHost,
                                          m_jobOrchestrator, &m_catalogCache, std::move(updateHooks));
}

void CoreController::createInstallFacade(InstallSessionService* installSession)
{
    InstallFacade::Hooks hooks;
    hooks.findCatalogEntry = [this](const QString& id) { return findCatalogEntry(id); };
    hooks.findCatalogAddon = [this](const CatalogEntry& entry, const QString& id) {
        return findCatalogAddon(entry, id);
    };
    hooks.ensureCatalogAddons = [this](const QString& id) { return ensureCatalogAddons(id); };
    hooks.onCatalogAddonsReady = [this](QObject* context, std::function<void(const QString&)> ready) {
        return connect(this, &CoreController::catalogAddonsReady, context, std::move(ready));
    };
    m_installFacade = new InstallFacade({m_settings, m_libraryStore, m_jobStore, m_jobs, m_sources,
        m_catalogCache, m_catalogCacheLock, m_libraryFacade, m_libraryController, m_gameUpdates,
        m_jobOrchestrator, installSession, m_installAnalyzer, m_pluginHost,
        m_catalogController, m_catalogCovers, m_protonManager, m_httpSession, m_torrentSession},
        std::move(hooks), this);
    connect(m_installFacade, &InstallFacade::noticeRequested, this,
            [this](const QString& message) { showNotice(message); });
    connect(m_installFacade, &InstallFacade::deepLinkRequested, this, &CoreController::requestDeepLink);
    connect(m_installFacade, &InstallFacade::installKindDetected, this, &CoreController::syncCatalogInstallKind);
}

void CoreController::createLibraryFacade()
{
    LibraryFacade::Hooks hooks;
    hooks.findCatalogEntry = [this](const QString& id) { return findCatalogEntry(id); };
    hooks.sourceUpdating = [this](const QString& sourceId) {
        return m_autoUpdatingOfficialPlugins && m_pluginInstallBusy && m_pluginCatalog
            && sourceId == m_pluginCatalog->installingPluginId();
    };
    m_libraryFacade = new LibraryFacade({m_library, m_libraryStore, m_settings, m_sources,
        m_jobStore, m_libraryController, m_launchController, m_pluginHost, m_protonManager,
        m_coverCache, m_metadataService, m_gameUpdates, m_quitRequested}, std::move(hooks), this);
    connect(m_libraryFacade, &LibraryFacade::noticeRequested, this,
            [this](const QString& message) { showNotice(message); });
}

void CoreController::wireLaunchServices()
{
    LaunchController::Hooks launchHooks;
    launchHooks.notice = [this](const QString& message) { showNotice(message); };
    launchHooks.ensureRuntime = [this](const LibraryGame& game, std::function<void(bool)> done) {
        m_libraryFacade->ensureRuntimeDependenciesForGame(game, std::move(done));
    };
    launchHooks.touchLastPlayed = [this](const QString& gameId) {
        m_libraryFacade->touchLastPlayed(gameId);
        m_libraryFacade->refreshGameAchievements(gameId);
    };
    launchHooks.playtimeProgress = [this](const QString& gameId, qint64 deltaMs,
                                         qint64 sessionMs, bool ended) {
        m_libraryStore.recordPlaytime(gameId, deltaMs, sessionMs, ended);
        if (const auto* game = m_libraryStore.gameById(gameId))
            m_library.replaceGame(*game);
        if (ended)
            m_libraryFacade->queueLibraryHealthRefresh(gameId);
    };
    launchHooks.setOnlineFixEnabled = [this](const QString& gameId, bool enabled) {
        if (m_libraryController)
            m_libraryController->setGameOnlineFixEnabled(gameId, enabled);
    };
    launchHooks.setSelectedLaunchOption = [this](const QString& gameId, const QString& optionId) {
        const LibraryGame* existing = m_libraryStore.gameById(gameId);
        if (existing) {
            LibraryGame updated = *existing;
            updated.selectedLaunchOptionId = optionId;
            m_libraryStore.upsertGame(updated);
            m_libraryStore.save();
            m_library.replaceGame(updated);
            m_libraryFacade->queueLibraryHealthRefresh(gameId);
        }
    };
    m_launchController =
        new LaunchController(&m_library, &m_settings, m_pluginHost, m_protonManager,
                             m_steamlessService, std::move(launchHooks), this);
    createLibraryFacade();
    m_socialController = new SocialController(this);
    connect(m_socialController, &SocialController::noticeRequested, this,
            [this](const QString& message) { showNotice(message); });
    connect(m_socialController, &SocialController::friendsChanged, this, [this]() {
        if (!m_catalogDiscovery || !m_socialController)
            return;
        QStringList friendEntryIds;
        const FriendsModel* model = qobject_cast<const FriendsModel*>(m_socialController->friends());
        if (!model)
            return;
        for (int row = 0; row < model->count(); ++row) {
            const QVariantMap info = model->friendInfo(row);
            const QString currentGameId = info.value(QStringLiteral("currentGameId")).toString().trimmed();
            const QString suggestedGameId = info.value(QStringLiteral("suggestedGameId")).toString().trimmed();
            if (!currentGameId.isEmpty() && !friendEntryIds.contains(currentGameId))
                friendEntryIds.append(currentGameId);
            if (!suggestedGameId.isEmpty() && !friendEntryIds.contains(suggestedGameId))
                friendEntryIds.append(suggestedGameId);
        }
        m_catalogDiscovery->setFriendEntryIds(friendEntryIds);
    });
    connect(m_launchController, &LaunchController::runningGameChanged, this, [this]() {
        if (!m_socialController || !m_launchController)
            return;
        m_socialController->setLocalPresence(m_launchController->gameRunning(),
                                             m_launchController->runningGameId(),
                                             m_launchController->runningGameTitle(),
                                             m_launchController->runningGameCoverUrl());
    });
}

void CoreController::wireAppAndPluginUpdates()
{
    m_appUpdater = new AppUpdater(this);
    m_appUpdater->setIncludePreReleases(m_settings.includeAppPreReleases());
    connect(&m_settings, &SettingsStore::includeAppPreReleasesChanged, this, [this]() {
        if (m_appUpdater)
            m_appUpdater->setIncludePreReleases(m_settings.includeAppPreReleases());
    });
    m_pluginCatalog = new PluginCatalogService(this);
    connect(m_pluginCatalog, &PluginCatalogService::installFinished, this,
            [this](const QString& pluginId, bool ok, const QString& detail) {
                if (!ok) {
                    showNotice(detail.isEmpty()
                                   ? QCoreApplication::translate("Core", "Plugin install failed")
                                   : detail);
                    return;
                }
                // detail is temp .arach path on success from catalog service
                if (detail.endsWith(QStringLiteral(".arach"), Qt::CaseInsensitive)
                    || QFileInfo::exists(detail)) {
                    installOfficialPluginPackage(detail);
                    return;
                }
                if (!m_autoUpdatingOfficialPlugins) {
                    showNotice(QCoreApplication::translate("Core", "Plugin installed: %1").arg(pluginId));
                } else {
                    ++m_autoUpdatePluginSuccessCount;
                }
                m_pluginCatalog->completeInstallAttempt();
            });
    connect(m_pluginCatalog, &PluginCatalogService::installQueueDrained, this, [this]() {
        if (m_autoUpdatingOfficialPlugins)
            finishOfficialPluginAutoUpdate();
    });
    connect(m_appUpdater, &AppUpdater::updateCheckFinished, this,
            [this](bool available, const QString& latestVersion) {
                if (!available)
                    return;
                // History only - AppUpdateSheet in QML owns the prompt UX.
                m_notifications.add(
                    QCoreApplication::translate("Core", "Sprout %1 is available").arg(latestVersion),
                    QStringLiteral("info"));
            });
    connect(m_appUpdater, &AppUpdater::installerLaunchRequested, this, [this]() {
        requestQuit();
    });
}

void CoreController::wireProtonServices()
{
    connect(m_protonManager, &ProtonManager::downloadStateChanged, this,
            &CoreController::protonDownloadChanged);
    connect(m_protonManager, &ProtonManager::downloadFinished, this,
            [this](bool success, const QString& error) {
                emit protonDownloadChanged();
                emit availableProtonsChanged();
                emit protonStateChanged();
                if (success) {
                    syncProtonCatalog();
                    if (m_settings.defaultProtonId().isEmpty()) {
                        const QString latest = m_protonManager->latestGeReleaseName();
                        for (const ProtonEntry& entry :
                             m_protonManager->availableEntries(true)) {
                            if (entry.name == latest) {
                                m_settings.setDefaultProtonId(entry.id);
                                break;
                            }
                        }
                    }
                    showNotice(QCoreApplication::translate("Core", "Proton-GE installed"));
                } else if (!error.isEmpty()) {
                    showNotice(QCoreApplication::translate("Core", "Proton-GE download failed: %1")
                                   .arg(error));
                }
            });
    connect(m_protonManager, &ProtonManager::versionsChanged, this, [this]() {
        syncProtonCatalog();
        emit availableProtonsChanged();
        emit protonStateChanged();
    });
    connect(m_protonManager, &ProtonManager::availableEntriesChanged, this,
            &CoreController::availableProtonsChanged);
    connect(m_protonManager, &ProtonManager::latestGeReleaseChanged, this,
            &CoreController::protonLatestReleaseChanged);
    connect(&m_settings, &SettingsStore::defaultProtonIdChanged, this,
            &CoreController::protonStateChanged);
    connect(&m_settings, &SettingsStore::protonPriorityChanged, this,
            &CoreController::protonStateChanged);

#if defined(Q_OS_LINUX)
    if (m_protonManager) {
        m_protonManager->refreshLatestGeRelease();
        syncProtonCatalog();
    }
#endif
}

void CoreController::wireSourceLoaders()
{
    m_catalogValidateLoader = new CatalogFeedLoader(this);
    connect(m_catalogValidateLoader, &CatalogFeedLoader::feedLoaded, this,
            [this](const QString& tag, const QVector<CatalogEntry>& entries, const QByteArray&) {
                if (!tag.startsWith(QStringLiteral("validate:")))
                    return;
                const QString requestId = tag.mid(9);
                emit hydraCatalogUrlValidated(requestId, true, entries.size(), {});
            });
    connect(m_catalogValidateLoader, &CatalogFeedLoader::feedFailed, this,
            [this](const QString& tag, const QString& error) {
                if (!tag.startsWith(QStringLiteral("validate:")))
                    return;
                const QString requestId = tag.mid(9);
                emit hydraCatalogUrlValidated(requestId, false, 0, error);
            });

    m_hydraLibrary = new HydraLibraryDirectory(this);
    connect(m_hydraLibrary, &HydraLibraryDirectory::loaded, this,
            &CoreController::hydraLibrarySourcesLoaded);
    connect(m_hydraLibrary, &HydraLibraryDirectory::failed, this,
            &CoreController::hydraLibrarySourcesFailed);
}

void CoreController::wireDownloadResults()
{
    connect(m_metadataService, &GameMetadataService::metadataReady, this,
            &CoreController::onCatalogMetadataReady);
    connect(m_jobOrchestrator, &JobOrchestrator::downloadCompleted, m_installFacade,
            &InstallFacade::onDownloadCompleted);
    connect(m_jobOrchestrator, &JobOrchestrator::downloadFailed, m_installFacade,
            &InstallFacade::onDownloadFailed);
}

void CoreController::onCatalogMetadataReady(const QString& entryId, const GameMetadata& metadata)
{
    bool applied = false;
    {
        QWriteLocker locker(&m_catalogCacheLock);
        // Index lookup instead of scanning ~125k rows per metadata result.
        const auto idxIt = m_catalogIdToCacheIndex.constFind(entryId);
        if (idxIt != m_catalogIdToCacheIndex.cend() && idxIt.value() >= 0
            && idxIt.value() < m_catalogCache.size()
            && m_catalogCache.at(idxIt.value()).id == entryId) {
            applyMetadataToEntry(m_catalogCache[idxIt.value()], metadata);
            applied = true;
        }
    }
    if (applied) {
        syncEntryToCatalogModel(entryId);
        const int cacheIndex = m_catalogIdToCacheIndex.value(entryId, -1);
        if (m_catalogFilters && cacheIndex >= 0)
            m_catalogFilters->syncFilterRow(cacheIndex);
    }
    if (!metadata.coverUrl.isEmpty())
        m_catalogCovers->ensureDiskCover(entryId, metadata.coverUrl);
    else
        m_catalogCovers->applyCover(entryId, {});
    emit entryMetadataChanged(entryId);
    if (m_catalogDiscovery)
        m_catalogDiscovery->onEntryMetadataChanged(entryId);
}

} // namespace arachnel::core
