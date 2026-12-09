// Private CoreController declarations and state.
// Included only inside CoreController's private section.

    explicit CoreController(QObject* parent = nullptr);
    void initializeServices();
    void wireCatalogServices();
    void wireCatalogCovers();
    void wireJobServices();
    void wireInstallServices();
    void wireLibraryServices();
    void wireLaunchServices();
    void wireAchievements();
    void wireAppAndPluginUpdates();
    void wireProtonServices();
    void wireSourceLoaders();
    void wireDownloadResults();
    /** Moves a game's folder on a worker thread, shown as a Move job. */
    void startGameMove(const GameMoveWork& work);
    void onCatalogMetadataReady(const QString& entryId, const GameMetadata& metadata);
    void onDownloadCompleted(const QString& jobId, const QString& entryId, const QString& sourceId,
                             const QString& artifactPath, JobKind kind, const QString& libraryId);
    void applyOwnedUpdateMarkers(CatalogEntry& entry, const JobEntry& job, const QString& entryId,
                                 const QString& sourceId);
    void completeOwnedDownload(CatalogEntry& entry, const JobEntry& job, const QString& jobId,
                               const QString& entryId, const QString& sourceId,
                               const QString& artifactPath, JobKind kind, const QString& libraryId);
    void completeAddonDownload(const QString& parentEntryId, const QString& entryId);
    void completeExternalDownload(const CatalogEntry& entry, const QString& jobId,
                                  const QString& entryId, const QString& sourceId,
                                  const QString& artifactPath, JobKind kind,
                                  const QString& libraryId);
    void onDownloadFailed(const QString& jobId, const QString& error);
    void refreshGameAchievementsForSession(const QString& gameId, bool force, bool notifyUnlocks);

    QString sourceWebsiteFor(const QString&) const;
    void applyMetadataToEntry(CatalogEntry&, const GameMetadata&) const;
    void syncSourcesFromPlugins();
    void persistSourcesToSettings();
    void applyPluginCatalog(const QString&, QVector<CatalogEntry>);
    void onCatalogReady();
    void runAutoInstallUpdates();
    void syncLibraryFromStore();
    void changeGameOnlineFixPackage(const QString& entryId, const QString& folder, bool restore);
    void syncLibraryHealth();
    void queueLibraryHealthRefresh(const QString& gameId);
    void startLibraryHealthCheck();
    /** Run the health checks held back while their game had a job in progress. */
    void resumeDeferredLibraryHealth();
    void repairLibraryTitles();
    void syncProtonCatalog();
    void applyCatalogFilter(const QString&);
    void rebuildCatalogIdIndex();
    void rebuildAvailableCatalogGenres();
    void scheduleCatalogRefilter();
    void warmActiveCatalogCovers();

    void startPluginInstall(const CatalogEntry&, const QString&, const QString&, JobKind,
                            const QString& = {}, const QString& = {});
    void startPluginAddonInstall(const CatalogEntry&, const CatalogComponent&, const QString&,
                                 const QString&, const QString& = {},
                                 std::function<void(bool)> = {});
    void beginInstallSession(const QString&, const QString&, const QString&, const QStringList&);
    void advanceInstallSession(const QString&);
    void markCatalogAddonInstalled(const QString&, const QString&, const QString&);
    void commitInstalledCatalogGame(const CatalogEntry&, const QString&, const QString&,
                                    const QString&, const QString&, InstallKind, const QString&);
    QString resolveAddonArtifactPath(const QString&, const QString&) const;
    std::optional<CatalogEntry> resolveCatalogEntry(const QString&, const QString&,
                                                    const JobEntry* = nullptr) const;
    bool gameNeedsInstall(const QString&) const;
    void retryPendingInstalls();
    void migratePollutedEntryIds();
    void pruneAddonLibraryEntries();
    void restoreLibraryPlaceholders();
    void ensureLibraryPlaceholder(const CatalogEntry&, const QString&, const QStringList& = {});
    void resumePluginOwnedDownloads();
    bool restartPluginOwnedDownload(const QString& jobId);
    void reconcileJobInstallState();
    void removeJobsForEntry(const QString&);
    /** Delete a removed game's folders once the plugin workers it cancelled have exited. */
    void wipeGameFilesWhenStopped(const QStringList& paths, const QString& title, int attempt);
    void pruneUnselectedAddonJobs(const QString&, const QStringList&);
    void pruneCancelledAddonJobs();
    void touchLastPlayed(const QString&);
    const JobEntry* findLatestJobForEntry(const QString&) const;
    bool entryHasActiveJob(const QString&) const;
    void showNotice(const QString&, bool = true);
    GameLaunchTarget resolveShortcutTarget(const LibraryGame& game) const;
    bool isRemoteUploadDateNewer(const QString&, const QString&) const;
    bool gameHasUpdate(const LibraryGame&, const CatalogEntry&) const;
    int recalculateLibraryUpdates(bool);
    const CatalogEntry* findCatalogEntry(const QString&) const;
    std::optional<CatalogEntry> resolveCatalogEntry(const QString&) const;
    const CatalogComponent* findCatalogAddon(const CatalogEntry&, const QString&) const;
    void syncEntryToCatalogModel(const QString&);
    InstallKind detectInstallKindForEntry(const QString&, const QString&) const;
    bool hasInstallHandlerForPath(const QString&, const QString&) const;
    void offerManualInstallForJob(const JobEntry&);
    /** Second half of updateCatalogEntry() for owns_download sources, once DLC are known. */
    void startOwnedUpdate(const QString& entryId, const QString& libraryId);
    /** DLC the install carries (library row plus the steamidra marker). */
    static QStringList installedAddonIds(const LibraryGame& game);
    /** The DLC a player can pick for a game, or nullopt while its DLC list is still loading. */
    std::optional<QVector<CatalogComponent>> selectableAddonsWhenReady(const QString& entryId);
    /** Starts downloading DLC for an installed game; returns the job id, empty on failure. */
    QString addDlcToInstalledGame(const QString& entryId, const QStringList& dlcIds);
    /** DLC an owns_download install, update or resumed update should carry. */
    static QStringList ownedDownloadAddonIds(const CatalogEntry& entry, const LibraryGame* existing,
                                             const QStringList& requested, bool isUpdate);
    /** Runs an owns_download plugin job and reports its progress and result on the job. */
    void runOwnedDownload(ISourcePlugin* plugin, const InstallContext& ctx, const QString& failText);
    /** Installed DLC and the Online Fix state, for a verify job. */
    void prepareGameFilesVerify(const QString& jobId, const LibraryGame& game, InstallContext& ctx);
    void beginGameFilesVerifyCommit(const QString& jobId, const QString& entryId,
                                    const QString& sourceId);
    void restoreOnlineFixAfterVerify(const QString& jobId, const QString& entryId);
    void finishGameFilesVerify(const QString& jobId, const QString& entryId);
    /** A refused fix addon often has a newer sibling that still downloads; try it. */
    bool retryAddonWithSiblingVersion(const QString& jobId, const QString& error);
    void syncCatalogInstallKind(const QString&, InstallKind);
    void syncInstallKindProbeSuspension();
    void applyCachedMetadata(CatalogEntry&) const;
    /** Returns the started job id, empty when the install did not start (a notice says why). */
    QString installResolvedCatalogEntry(const CatalogEntry& entry, const QString& libraryId,
                                        const QVariantList& addonIdsVariant,
                                        const QString& installMode);
    void fetchCatalogAddons(const QString& sourceId, const QString& resolved);
    void startSelectedAddonDownloads(const CatalogEntry& entry, const QStringList& addonIds, bool owned);
    QString startOwnedCatalogJob(const CatalogEntry& entry, const QString& libId, bool isUpdate);
    void launchOwnedCatalogDownload(ISourcePlugin* plugin, const CatalogEntry& entry, const QString& libId,
                                    const QString& jobId, const QStringList& addonIds,
                                    const QString& installMode, bool isUpdate);
    void enrichLibraryGameCover(LibraryGame&) const;
    void ensureRuntimeDependenciesForGame(const LibraryGame&, std::function<void(bool)>);
    void setRuntimeSetupActive(const LibraryGame&, const QString&);
    void clearRuntimeSetup();
    void scheduleOfficialPluginAutoUpdate();
    void runOfficialPluginAutoUpdate();
    void finishOfficialPluginAutoUpdate();
    bool finishPluginArachInstall(const QString& path, bool official);
    void installOfficialPluginPackage(const QString& path);
    void finishPluginRescan();
    bool finishClearApplicationData();

    LibraryModel m_library;
    QHash<QString, LibraryHealthResult> m_libraryHealth;
    QHash<QString, LibraryHealthCheckMode> m_pendingLibraryHealth;
    /** Checks for games with a job in progress: their files are mid-write until it ends. */
    QHash<QString, LibraryHealthCheckMode> m_deferredLibraryHealth;
    bool m_libraryHealthScheduled = false;
    bool m_libraryHealthRunning = false;
    LibraryViewModel m_libraryView{&m_library, nullptr, true};
    TorBoxCacheService* m_torboxCache = nullptr;
    SourcePluginModel m_sources;
    CatalogModel m_catalog;
    JobModel m_jobs;
    NotificationModel m_notifications;
    SettingsStore m_settings;
    LibraryStore m_libraryStore;
    JobStore m_jobStore;
    CatalogFeedLoader* m_catalogValidateLoader = nullptr;
    HydraLibraryDirectory* m_hydraLibrary = nullptr;
    GameMetadataService* m_metadataService = nullptr;
    CoverImageCache* m_coverCache = nullptr;
    TrailerCache* m_trailerCache = nullptr;
    CatalogCoverCoordinator* m_catalogCovers = nullptr;
    CatalogController* m_catalogController = nullptr;
    TorrentSession* m_torrentSession = nullptr;
    HttpDownloadSession* m_httpSession = nullptr;
    JobOrchestrator* m_jobOrchestrator = nullptr;
    PluginHost* m_pluginHost = nullptr;
    InstallAnalyzer* m_installAnalyzer = nullptr;
    InstallKindProbeService* m_installKindProbe = nullptr;
    InstallSessionService* m_installSessionService = nullptr;
    LibraryController* m_libraryController = nullptr;
    LibraryMaintenanceService* m_libraryMaintenance = nullptr;
    GameUpdateService* m_gameUpdates = nullptr;
    LaunchController* m_launchController = nullptr;
    AchievementService* m_achievements = nullptr;
    RuntimeDependencyService* m_runtimeDependencyService = nullptr;
    ProtonManager* m_protonManager = nullptr;
    SteamlessService* m_steamlessService = nullptr;
    SocialController* m_socialController = nullptr;
    AppUpdater* m_appUpdater = nullptr;
    PluginCatalogService* m_pluginCatalog = nullptr;
    bool m_autoUpdatingOfficialPlugins = false;
    int m_autoUpdatePluginSuccessCount = 0;
    bool m_pluginInstallBusy = false;
    bool m_pluginRemoveBusy = false;
    QVector<CatalogEntry> m_catalogCache;
    QReadWriteLock m_catalogCacheLock;
    QHash<QString, int> m_catalogIdToCacheIndex;
    CatalogFilterService* m_catalogFilters = nullptr;
    CatalogDiscoveryService* m_catalogDiscovery = nullptr;
    ContentRatingStore* m_contentRatings = nullptr;
    QString m_userNotice;
    int m_userNoticeSerial = 0;
    QString m_pendingDeepLinkGameId;
    QString m_lastPluginError;
    bool m_runtimeSetupInProgress = false;
    std::shared_ptr<std::atomic_bool> m_runtimeCancel;
    QString m_runtimeSetupGameId;
    QString m_runtimeSetupTitle;
    QString m_runtimeSetupCoverUrl;
    QString m_runtimeSetupStatus;
    bool m_applicationDataCleared = false;
    bool m_prepareShutdownDone = false;
    bool m_quitRequested = false;
    bool m_startupLibraryUpdatesHandled = false;
    QSet<QString> m_catalogAddonEnrichInFlight;
    /** Games whose DLC lookup finished since the catalog last reloaded. */
    QSet<QString> m_catalogAddonsLookedUp;
    /** Verify jobs started on a game whose Online Fix the user had turned off. */
    QSet<QString> m_verifyKeepsOnlineFixOff;
    /** Plugin jobs cancelled by a game removal; its folder is wiped once they exit. */
    QSet<QString> m_stoppingOwnedJobs;
    QList<QFuture<void>> m_catalogAddonEnrichFutures;
    bool m_catalogAddonEnrichCallbackActive = false;
    bool m_pluginCallsBlocked = false;

    bool hasInFlightCatalogAddonEnrich() const;
    void reportIncompatiblePlugins();
