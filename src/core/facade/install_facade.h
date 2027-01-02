#pragma once

#include "catalog_model.h"
#include "job_model.h"

#include <QReadWriteLock>
#include <QSet>
#include <functional>
#include <optional>

class CoreFlowTests;

namespace arachnel::core {

class CatalogFacade;
class SettingsStore;
class LibraryStore;
class JobStore;
class SourcePluginModel;
class LibraryFacade;
class LibraryController;
class GameUpdateService;
class JobOrchestrator;
class InstallSessionService;
class InstallAnalyzer;
class PluginHost;
class CatalogController;
class CatalogCoverCoordinator;
class ProtonManager;
class HttpDownloadSession;
class TorrentSession;
class ISourcePlugin;
class TorBoxCacheService;
struct GameMoveWork;
struct InstallContext;
struct LibraryGame;

class InstallFacade : public QObject
{
    Q_OBJECT

public:
    struct Services {
        SettingsStore& settings;
        LibraryStore& libraryStore;
        JobStore& jobStore;
        JobModel& jobs;
        SourcePluginModel& sources;
        const QVector<CatalogEntry>& catalogCache;
        QReadWriteLock& catalogCacheLock;
        LibraryFacade* libraryFacade;
        LibraryController* libraryController;
        GameUpdateService* gameUpdates;
        JobOrchestrator* jobOrchestrator;
        InstallSessionService* installSessionService;
        InstallAnalyzer* installAnalyzer;
        PluginHost* pluginHost;
        CatalogController* catalogController;
        CatalogCoverCoordinator* catalogCovers;
        ProtonManager* protonManager;
        HttpDownloadSession* httpSession;
        TorrentSession* torrentSession;
        CatalogFacade& catalogFacade;
    };
    InstallFacade(Services services, QObject* parent);
    void shutdownDownloads();
    void onDownloadCompleted(const QString& jobId, const QString& entryId, const QString& sourceId,
                             const QString& artifactPath, JobKind kind, const QString& libraryId);
    void onDownloadFailed(const QString& jobId, const QString& error);

    Q_INVOKABLE void checkTorboxCache(const QString& entryId);
    Q_INVOKABLE QString torboxCacheStatus(const QString& hash) const;
    Q_INVOKABLE void installCatalogEntry(const QString& entryId, const QString& libraryId = {},
                                         const QVariantList& addonIdsVariant = {}, const QString& installMode = {});
    Q_INVOKABLE QVariantList installOffersForEntry(const QString& entryId) const;
    Q_INVOKABLE void installCatalogEntryFromSource(const QString& entryId, const QString& sourceId,
                                                   const QString& libraryId = {}, const QVariantList& addonIdsVariant = {},
                                                   const QString& installMode = {});
    Q_INVOKABLE bool isCatalogAddonInstalled(const QString& entryId, const QString& addonId) const;
    Q_INVOKABLE QVariantList gameDlc(const QString& entryId) const;
    Q_INVOKABLE QString installGameDlc(const QString& entryId, const QStringList& ids);
    Q_INVOKABLE void updateCatalogEntry(const QString& entryId);
    /** Re-run an installed game's update path even when no update is currently flagged. */
    Q_INVOKABLE void forceUpdateCatalogEntry(const QString& entryId);
    Q_INVOKABLE bool canForceUpdate(const QString& entryId) const;
    /** Check an installed game's files against its source and re-download what's missing or changed. */
    Q_INVOKABLE void verifyGameFiles(const QString& entryId);
    Q_INVOKABLE bool canVerifyGameFiles(const QString& entryId) const;
    Q_INVOKABLE bool isVerifyingGameFiles(const QString& entryId) const;
    /** True when updating may break installed DLC (local check only - never blocks). */
    Q_INVOKABLE bool catalogUpdateHasDlcRisk(const QString& entryId) const;
    /** Like catalogUpdateHasDlcRisk(), but for a forced update of a game with no update flag. */
    Q_INVOKABLE bool forceUpdateDlcRisk(const QString& entryId) const;
    Q_INVOKABLE void healInstalledAddons(const QString& entryId);
    Q_INVOKABLE bool needsInstallLocationChoice() const;
    Q_INVOKABLE QString browseStorageFolder();
    Q_INVOKABLE void removeEntry(const QString& entryId, bool deleteFiles = true);
    Q_INVOKABLE void moveGame(const QString& gameId, const QString& targetLibraryId);
    Q_INVOKABLE QVariantList gamesOnLibrary(const QString& libraryId) const;
    Q_INVOKABLE bool removeStorageLibrary(const QString& libraryId, bool force = false);
    Q_INVOKABLE bool isEntryDownloadComplete(const QString& entryId) const;
    Q_INVOKABLE bool entryDownloadFilesExist(const QString& entryId) const;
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
    /** Moves a game's folder on a worker thread, shown as a Move job. */
    void startGameMove(const GameMoveWork& work);
    void markCatalogAddonInstalled(const QString&, const QString&, const QString&);
    QString resolveAddonArtifactPath(const QString&, const QString&) const;
    void retryPendingInstalls();
    void restoreLibraryPlaceholders();
    void resumePluginOwnedDownloads();
    bool restartPluginOwnedDownload(const QString& jobId);
    void reconcileJobInstallState();
    void removeJobsForEntry(const QString&);
    /** Delete a removed game's folders once the plugin workers it cancelled have exited. */
    void wipeGameFilesWhenStopped(const QStringList& paths, const QString& title, int attempt);
    InstallKind detectInstallKindForEntry(const QString&, const QString&) const;
    void offerManualInstallForJob(const JobEntry&);
    /** Answer an `arachnel-cli:install/` payload (`--install`); empty for any other payload. */
    QString answerCliInstall(const QString& payload);

signals:
    void torboxCacheChanged();
    void noticeRequested(const QString& message);
    void deepLinkRequested(const QString& entryId);
    void installKindDetected(const QString& entryId, InstallKind kind);

private:
    friend class ::CoreFlowTests;
    CatalogEntry entryForVerify(const LibraryGame& game) const;
    void restoreDownloadAddons(const JobEntry& job, const CatalogEntry& entry,
                               const LibraryGame* existing, InstallContext& ctx);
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
    std::optional<CatalogEntry> resolveCatalogEntry(const QString&, const QString&,
                                                    const JobEntry* = nullptr) const;
    bool gameNeedsInstall(const QString&) const;
    void ensureLibraryPlaceholder(const CatalogEntry&, const QString&, const QStringList& = {});
    // Single-file add-ons are driven by the retry and completion paths in C++.
    void installCatalogAddon(const QString& entryId, const QString& addonId);
    void installDownloadedCatalogAddon(const QString& entryId, const QString& addonId);
    void pruneUnselectedAddonJobs(const QString&, const QStringList&);
    void pruneCancelledAddonJobs();
    std::optional<CatalogEntry> resolveCatalogEntry(const QString&) const;
    bool hasInstallHandlerForPath(const QString&, const QString&) const;
    /** Retry for an installed game: installs its next downloaded add-on, or says one is missing.
     *  Returns true when the base game should be installed again instead. */
    bool retryInstalledGameAddons(const QString& entryId);
    bool isAddonReadyToInstall(const QString& gameId, const QString& addonId) const;
    /** Fails a plugin download that cannot restart. Returns false. */
    bool failOwnedRestart(const QString& jobId, const QString& why);
    /** What a restarted plugin download is given: its folders, Steam id and install mode. */
    InstallContext ownedResumeContext(const JobEntry& job, const CatalogEntry& entry,
                                      const QString& installPath) const;
    void reconcileAddonJob(const JobEntry& job);
    void reconcileGameJob(const JobEntry& job);
    /** Second half of updateCatalogEntry() for owns_download sources, once DLC are known. */
    void startOwnedUpdate(const QString& entryId, const QString& libraryId);
    void updateCatalogEntryInternal(const QString& entryId, bool force);
    bool dlcRiskForEntry(const QString& entryId, bool requireUpdateFlag) const;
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
    QString gameFileJobError(const QString& entryId, JobKind kind, const QString& ownJobId = {}) const;
    /** A refused fix addon often has a newer sibling that still downloads; try it. */
    bool retryAddonWithSiblingVersion(const QString& jobId, const QString& error);
    /** Returns the started job id, empty when the install did not start (a notice says why). */
    QString installResolvedCatalogEntry(const CatalogEntry& entry, const QString& libraryId,
                                        const QVariantList& addonIdsVariant,
                                        const QString& installMode);
    void startSelectedAddonDownloads(const CatalogEntry& entry, const QStringList& addonIds, bool owned);
    QString startOwnedCatalogJob(const CatalogEntry& entry, const QString& libId, bool isUpdate);
    void launchOwnedCatalogDownload(ISourcePlugin* plugin, const CatalogEntry& entry, const QString& libId,
                                    const QString& jobId, const QStringList& addonIds,
                                    const QString& installMode, bool isUpdate);

    Services m_services;
    TorBoxCacheService* m_torboxCache = nullptr;
    /** Verify jobs started on a game whose Online Fix the user had turned off. */
    QSet<QString> m_verifyKeepsOnlineFixOff;
    /** Plugin jobs cancelled by a game removal; its folder is wiped once they exit. */
    QSet<QString> m_stoppingOwnedJobs;
};

} // namespace arachnel::core
