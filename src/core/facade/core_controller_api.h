// Public Q_INVOKABLE surface for CoreController (included in class public section).

    Q_INVOKABLE void clearCatalogFilters();
    Q_INVOKABLE void setCatalogFilters(int typeFilter, int sizeFilter, int recencyFilter, bool hasAddonsFilter, const QString& genreFilter, int playModeFilter = 0);
    Q_INVOKABLE void applyCatalogPresentation(int sortMode, int typeFilter, int sizeFilter, int recencyFilter, bool hasAddonsFilter, const QString& genreFilter, int playModeFilter = 0);
    Q_INVOKABLE QString catalogGenreLabel(const QString& canonicalKey) const;
    Q_INVOKABLE QStringList displayGenreTokens(const QString& genres) const;
    Q_INVOKABLE void setHiddenCatalogSourceIds(const QStringList& ids);
    Q_INVOKABLE void setCatalogSourceHidden(const QString& sourceId, bool hidden);
    Q_INVOKABLE QVariantList pluginEntries() const;
    Q_INVOKABLE bool isPluginInstalledOnDisk(const QString& pluginId) const;
    Q_INVOKABLE void browsePluginArach();
    Q_INVOKABLE bool installPluginArach(const QUrl& fileUrl);
    Q_INVOKABLE bool uninstallPlugin(const QString& pluginId);
    Q_INVOKABLE void refreshOfficialPlugins();
    Q_INVOKABLE void installOfficialPlugin(const QString& pluginId);
    Q_INVOKABLE void openPluginsFolder();
    Q_INVOKABLE void rescanPlugins();
    Q_INVOKABLE void launchGame(const QString& gameId, const QString& optionId = {});
    Q_INVOKABLE void launchGameWithOption(const QString& gameId, const QString& optionId, bool rememberChoice = false);
    Q_INVOKABLE QVariantList gameLaunchOptions(const QString& gameId) const;
    Q_INVOKABLE void setGameSelectedLaunchOption(const QString& gameId, const QString& optionId);
    Q_INVOKABLE void stopRunningGame();
    Q_INVOKABLE void setGamePlayStatus(const QString& gameId, const QString& status);
    Q_INVOKABLE void checkTorboxCache(const QString& entryId);
    Q_INVOKABLE QString torboxCacheStatus(const QString& hash) const;
    Q_INVOKABLE void refreshGameAchievements(const QString& gameId, bool force = false);
    Q_INVOKABLE QVariantMap gameAchievements(const QString& gameId) const;
    Q_INVOKABLE QString gameLaunchLog() const;
    Q_INVOKABLE QString gameLaunchLog(const QString& gameId) const;
    Q_INVOKABLE QString gameLaunchLogHeadline(const QString& gameId) const;
    Q_INVOKABLE bool hasGameLaunchLog(const QString& gameId) const;
    Q_INVOKABLE void copyGameLaunchLog();
    Q_INVOKABLE void copyGameLaunchLog(const QString& gameId);
    Q_INVOKABLE void copyGameLaunchLogForIssue(const QString& gameId);
    Q_INVOKABLE void saveGameLaunchLog();
    Q_INVOKABLE void saveGameLaunchLog(const QString& gameId);
    Q_INVOKABLE void searchCatalog(const QString& sourceId, const QString& query);
    Q_INVOKABLE void installCatalogEntry(const QString& entryId, const QString& libraryId = {},
                                         const QVariantList& addonIdsVariant = {}, const QString& installMode = {});
    Q_INVOKABLE QVariantList installOffersForEntry(const QString& entryId) const;
    Q_INVOKABLE void installCatalogEntryFromSource(const QString& entryId, const QString& sourceId,
                                                   const QString& libraryId = {}, const QVariantList& addonIdsVariant = {},
                                                   const QString& installMode = {});
    Q_INVOKABLE void installCatalogAddon(const QString& entryId, const QString& addonId);
    Q_INVOKABLE void installDownloadedCatalogAddon(const QString& entryId, const QString& addonId);
    Q_INVOKABLE bool isCatalogAddonInstalled(const QString& entryId, const QString& addonId) const;
    Q_INVOKABLE void updateCatalogEntry(const QString& entryId);
    /** Check an installed game's files against its source and re-download what's missing or changed. */
    Q_INVOKABLE void verifyGameFiles(const QString& entryId);
    Q_INVOKABLE bool canVerifyGameFiles(const QString& entryId) const;
    Q_INVOKABLE bool isVerifyingGameFiles(const QString& entryId) const;
    /** Refresh Steam/plugin addons into the catalog cache (async). Returns true if already ready. */
    Q_INVOKABLE bool ensureCatalogAddons(const QString& entryId);
    /** True when updating may break installed DLC (local check only - never blocks). */
    Q_INVOKABLE bool catalogUpdateHasDlcRisk(const QString& entryId) const;
    Q_INVOKABLE void setGameAutoUpdate(const QString& entryId, bool enabled);
    Q_INVOKABLE void setGameLaunchArgs(const QString& entryId, const QString& args);
    Q_INVOKABLE void setGameExecutableOverride(const QString& entryId, const QString& path);
    Q_INVOKABLE void setGameProtonId(const QString& entryId, const QString& protonId);
    Q_INVOKABLE void setGameOnlineFixEnabled(const QString& entryId, bool enabled);
    Q_INVOKABLE void importGameOnlineFixPackage(const QString& entryId, const QUrl& folder);
    Q_INVOKABLE void restoreGameOnlineFixPackage(const QString& entryId);
    /** Force Valve's shift+tab overlay on for an Online Fix game (SOFL-style). */
    Q_INVOKABLE void setGameSteamOverlayForced(const QString& entryId, bool forced);
    Q_INVOKABLE void switchGameToSteamFix(const QString& entryId);
    /** Unsteam: second Steam compatibility layer; installs its payload on first use. */
    Q_INVOKABLE void setGameUnsteamEnabled(const QString& entryId, bool enabled);
    Q_INVOKABLE void setGameAddonEnabled(const QString& entryId, const QString& addonId, bool enabled);
    Q_INVOKABLE void healInstalledAddons(const QString& entryId);
    Q_INVOKABLE void openGameFolder(const QString& gameId);
    Q_INVOKABLE void createGameDesktopShortcut(const QString& gameId);
    Q_INVOKABLE void createGameStartMenuShortcut(const QString& gameId);
    Q_INVOKABLE void addGameToSteam(const QString& gameId);
    Q_INVOKABLE void refreshAvailableProtons();
    Q_INVOKABLE void moveProtonInPriority(const QString& protonId, int delta);
    Q_INVOKABLE QString protonNameForId(const QString& protonId) const;
    Q_INVOKABLE void downloadProtonGe();
    Q_INVOKABLE void refreshProtonLatestRelease();
    Q_INVOKABLE bool needsProtonOnPlatform() const;
    Q_INVOKABLE bool ensureProtonReady();
    Q_INVOKABLE bool needsInstallLocationChoice() const;
    Q_INVOKABLE QString browseGameExecutable(const QString& currentPath = {},
                                             const QString& preferredDir = {});
    Q_INVOKABLE QString browseStorageFolder();
    Q_INVOKABLE QVariantMap gameRuntimeContainerInfo(const QString& gameId) const;
    Q_INVOKABLE void openGameRuntimeContainer(const QString& gameId);
    Q_INVOKABLE void removeGame(const QString& gameId, bool deleteFiles = true);
    Q_INVOKABLE void removeEntry(const QString& entryId, bool deleteFiles = true);
    Q_INVOKABLE void moveGame(const QString& gameId, const QString& targetLibraryId);
    Q_INVOKABLE QVariantList gamesOnLibrary(const QString& libraryId) const;
    Q_INVOKABLE bool removeStorageLibrary(const QString& libraryId, bool force = false);
    Q_INVOKABLE int scanInstalledGames();
    Q_INVOKABLE bool isEntryPlayable(const QString& entryId) const;
    Q_INVOKABLE bool isEntryDownloadComplete(const QString& entryId) const;
    Q_INVOKABLE bool entryDownloadFilesExist(const QString& entryId) const;
    Q_INVOKABLE QVariantMap entryDetails(const QString& entryId) const;
    Q_INVOKABLE QVariantList libraryHealth(const QString& entryId) const;
    Q_INVOKABLE QString suggestionCoverUrl(const QString& gameId, const QString& gameTitle) const;
    Q_INVOKABLE void checkUpdates();
    Q_INVOKABLE void cancelJob(const QString& jobId);
    Q_INVOKABLE void toggleJobPause(const QString& jobId);
    Q_INVOKABLE void removeJob(const QString& jobId);
    Q_INVOKABLE void retryJob(const QString& jobId);
    Q_INVOKABLE void retryInstall(const QString& jobId);
    Q_INVOKABLE bool canRetryJobInstall(const QString& jobId) const;
    Q_INVOKABLE bool canManualInstallJob(const QString& jobId) const;
    /** canManualInstallJob(), narrowed to jobs Arachnel cannot install by itself. */
    Q_INVOKABLE bool jobNeedsManualInstall(const QString& jobId) const;
    Q_INVOKABLE void openJobDownloadFolder(const QString& jobId);
    Q_INVOKABLE void confirmManualInstall(const QString& jobId);
    Q_INVOKABLE QString browseInstallFolder(const QString& startPath = {});
    Q_INVOKABLE void clearFinishedJobs();
    Q_INVOKABLE void markNotificationsRead();
    Q_INVOKABLE void clearNotifications();
    Q_INVOKABLE void refreshCatalog(const QString& sourceId);
    Q_INVOKABLE void setActiveCatalogSource(const QString& sourceId);
    Q_INVOKABLE bool isCatalogSourceSelected(const QString& sourceId) const;
    Q_INVOKABLE void toggleCatalogSource(const QString& sourceId);
    Q_INVOKABLE void applyCatalogSearch(const QString& query);
    Q_INVOKABLE void refreshSelectedCatalogs();
    Q_INVOKABLE void pruneDisabledCatalogSources();
    Q_INVOKABLE void selectCatalogSource(const QString& sourceId, const QString& query = {});
    Q_INVOKABLE void clearCatalogView();
    Q_INVOKABLE int catalogEntryCount(const QString& sourceId) const;
    Q_INVOKABLE QString catalogLoadError(const QString& sourceId) const;
    Q_INVOKABLE void prefetchCatalogCounts();
    /** Random catalog games with a Steam page (so they have media), for the endless feed. */
    Q_INVOKABLE QStringList randomCatalogEntryIds(int count, const QStringList& exclude = {}) const;
    Q_INVOKABLE void validateHydraCatalogUrl(const QString& requestId, const QString& url);
    Q_INVOKABLE void fetchHydraLibrarySources();
    Q_INVOKABLE void invalidateSourceCatalog(const QString& sourceId);
    Q_INVOKABLE void openExternalUrl(const QString& url);
    Q_INVOKABLE QString applicationDataPath() const;
    Q_INVOKABLE bool clearApplicationData();
    Q_INVOKABLE bool hasPendingCrashReport() const;
    Q_INVOKABLE QString pendingCrashSummary() const;
    Q_INVOKABLE QString pendingCrashDetails() const;
    Q_INVOKABLE QString pendingCrashReportPath() const;
    Q_INVOKABLE void dismissPendingCrashReport();
    Q_INVOKABLE void openPendingCrashIssue();
    Q_INVOKABLE void revealPendingCrashReport();
    Q_INVOKABLE void copyPendingCrashReport();
    Q_INVOKABLE QString gameShareUrl(const QString& entryId) const;
    Q_INVOKABLE void shareGameLink(const QString& entryId);
    Q_INVOKABLE void refreshFriends();
    Q_INVOKABLE void createFriendInvite();
    Q_INVOKABLE void acceptFriendInvite(const QString& code);
    Q_INVOKABLE void removeFriendById(const QString& friendId);
    Q_INVOKABLE void renameFriendById(const QString& friendId, const QString& nickname);
    Q_INVOKABLE bool exportLibrarySnapshot(const QUrl& fileUrl);
    Q_INVOKABLE QVariantMap compareLibrarySnapshot(const QUrl& fileUrl) const;
    Q_INVOKABLE void suggestGameToFriend(const QString& friendId, const QString& entryId);
    Q_INVOKABLE void suggestGameToFriends(const QStringList& friendIds, const QString& entryId);
    Q_INVOKABLE void toggleBookmark(const QString& entryId);
    Q_INVOKABLE void requestDeepLink(const QString& rawOrUrl);
    /** Dev: save the whole first window to a PNG (used by AppWindow's --screenshot). */
    Q_INVOKABLE bool saveWindowScreenshot(const QString& path) const;
    Q_INVOKABLE void consumePendingDeepLink();
    Q_INVOKABLE void forceActivateMainWindow();
    Q_INVOKABLE void requestCatalogCover(const QString& entryId);
    /** Local file URL of a store trailer when it is already downloaded, else the remote URL. */
    Q_INVOKABLE QString trailerSource(const QString& remoteUrl);
    /** The short looping clip next to a full Steam trailer (the feed); the URL itself otherwise. */
    Q_INVOKABLE QString trailerPreviewUrl(const QString& remoteUrl) const;
    /** Downloads a store trailer in the background so playing it later starts at once. */
    Q_INVOKABLE void prefetchTrailer(const QString& remoteUrl);
    Q_INVOKABLE void cancelCatalogCover(const QString& entryId);
    Q_INVOKABLE void invalidateCatalogCover(const QString& entryId);
    Q_INVOKABLE void requestCatalogHeroCover(const QString& entryId);
    Q_INVOKABLE QString catalogHeroCoverUrl(const QString& entryId) const;
    Q_INVOKABLE QVariantMap coverFetchMetrics() const;
    Q_INVOKABLE QString coverMetricsText() const;
    Q_INVOKABLE void resetCoverFetchMetrics();
    Q_INVOKABLE void enrichCatalogEntry(const QString& entryId);
    void prepareShutdown();
    Q_INVOKABLE void requestQuit();
    Q_INVOKABLE void cancelRuntimeSetup();
