#pragma once

#include "catalog_model.h"
#include "catalog_discovery_service.h"
#include <QFuture>
#include <QReadWriteLock>

class CoreFlowTests;

namespace arachnel::core {

struct GameMetadata;
class CatalogController;
class CatalogCoverCoordinator;
class CatalogFeedLoader;
class CatalogFilterService;
class ContentRatingStore;
class CoverImageCache;
class GameMetadataService;
class HydraLibraryDirectory;
class InstallKindProbeService;
class LibraryController;
class PluginHost;
class SettingsStore;
class SourcePluginModel;
class TrailerCache;

class CatalogFacade : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool catalogLoading READ catalogLoading NOTIFY catalogLoadingChanged)
    Q_PROPERTY(bool catalogPartial READ catalogPartial NOTIFY catalogPartialChanged)
    Q_PROPERTY(QString catalogStatus READ catalogStatus NOTIFY catalogStatusChanged)
    Q_PROPERTY(QString activeCatalogSourceId READ activeCatalogSourceId NOTIFY activeCatalogSourceIdChanged)
    Q_PROPERTY(QStringList activeCatalogSourceIds READ activeCatalogSourceIds NOTIFY activeCatalogSourceIdsChanged)
    Q_PROPERTY(int catalogTypeFilter READ catalogTypeFilter WRITE setCatalogTypeFilter NOTIFY catalogFiltersChanged)
    Q_PROPERTY(int catalogSizeFilter READ catalogSizeFilter WRITE setCatalogSizeFilter NOTIFY catalogFiltersChanged)
    Q_PROPERTY(int catalogRecencyFilter READ catalogRecencyFilter WRITE setCatalogRecencyFilter NOTIFY catalogFiltersChanged)
    Q_PROPERTY(bool catalogHasAddonsFilter READ catalogHasAddonsFilter WRITE setCatalogHasAddonsFilter NOTIFY catalogFiltersChanged)
    Q_PROPERTY(QString catalogGenreFilter READ catalogGenreFilter WRITE setCatalogGenreFilter NOTIFY catalogFiltersChanged)
    Q_PROPERTY(int catalogPlayModeFilter READ catalogPlayModeFilter WRITE setCatalogPlayModeFilter NOTIFY catalogFiltersChanged)
    Q_PROPERTY(int catalogActiveFilterCount READ catalogActiveFilterCount NOTIFY catalogFiltersChanged)
    Q_PROPERTY(QStringList availableCatalogGenres READ availableCatalogGenres NOTIFY availableCatalogGenresChanged)
    Q_PROPERTY(QVariantMap catalogGenreCounts READ catalogGenreCounts NOTIFY availableCatalogGenresChanged)
    Q_PROPERTY(QStringList hiddenCatalogSourceIds READ hiddenCatalogSourceIds NOTIFY catalogFiltersChanged)
    Q_PROPERTY(CatalogDiscoveryService* catalogDiscovery READ catalogDiscovery CONSTANT)

public:
    struct Services {
        CatalogModel& catalog;
        SourcePluginModel& sources;
        SettingsStore& settings;
        QVector<CatalogEntry>& catalogCache;
        QReadWriteLock& catalogCacheLock;
        QHash<QString, int>& catalogIdToCacheIndex;
        CatalogController* catalogController;
        GameMetadataService* metadataService;
        CoverImageCache* coverCache;
        CatalogCoverCoordinator* catalogCovers;
        PluginHost* pluginHost;
        InstallKindProbeService* installKindProbe;
        LibraryController* libraryController;
        const bool& pluginCallsBlocked;
    };
    CatalogFacade(Services services, QObject* parent);
    void initializePresentation();
    void refreshDiscovery();
    void invalidateFilterTable();
    void cancelValidation();
    void stopFiltering();
    bool catalogLoading() const;
    bool catalogPartial() const;
    /**
     * Starts loading the active catalogs now instead of on the first event-loop turn. main() calls
     * it before the QML engine is created, so the download / snapshot read runs while the UI loads.
     */
    void startCatalogLoadEarly();
    QString catalogStatus() const;
    QString activeCatalogSourceId() const;
    QStringList activeCatalogSourceIds() const;
    int catalogTypeFilter() const;
    void setCatalogTypeFilter(int);
    int catalogSizeFilter() const;
    void setCatalogSizeFilter(int);
    int catalogRecencyFilter() const;
    void setCatalogRecencyFilter(int);
    bool catalogHasAddonsFilter() const;
    void setCatalogHasAddonsFilter(bool);
    QString catalogGenreFilter() const;
    void setCatalogGenreFilter(const QString&);
    int catalogPlayModeFilter() const;
    void setCatalogPlayModeFilter(int);
    int catalogActiveFilterCount() const;
    QStringList availableCatalogGenres() const;
    QVariantMap catalogGenreCounts() const;
    QStringList hiddenCatalogSourceIds() const;
    CatalogDiscoveryService* catalogDiscovery() { return m_catalogDiscovery; }
    Q_INVOKABLE void clearCatalogFilters();
    Q_INVOKABLE void setCatalogFilters(int typeFilter, int sizeFilter, int recencyFilter, bool hasAddonsFilter, const QString& genreFilter, int playModeFilter = 0);
    Q_INVOKABLE void applyCatalogPresentation(int sortMode, int typeFilter, int sizeFilter, int recencyFilter, bool hasAddonsFilter, const QString& genreFilter, int playModeFilter = 0);
    Q_INVOKABLE QString catalogGenreLabel(const QString& canonicalKey) const;
    Q_INVOKABLE QStringList displayGenreTokens(const QString& genres) const;
    Q_INVOKABLE void setHiddenCatalogSourceIds(const QStringList& ids);
    Q_INVOKABLE void setCatalogSourceHidden(const QString& sourceId, bool hidden);
    Q_INVOKABLE void searchCatalog(const QString& sourceId, const QString& query);
    /** Refresh Steam/plugin addons into the catalog cache (async). Returns true if already ready. */
    Q_INVOKABLE bool ensureCatalogAddons(const QString& entryId);
    Q_INVOKABLE QVariantMap entryDetails(const QString& entryId, bool refreshInstall = false) const;
    Q_INVOKABLE QString suggestionCoverUrl(const QString& gameId, const QString& gameTitle) const;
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
    void applyCatalogFilter(const QString&);
    void rebuildCatalogIdIndex();
    void rebuildAvailableCatalogGenres();
    void warmActiveCatalogCovers();
    const CatalogEntry* findCatalogEntry(const QString&) const;
    const CatalogComponent* findCatalogAddon(const CatalogEntry&, const QString&) const;
    void syncCatalogInstallKind(const QString&, InstallKind);
    void applyCachedMetadata(CatalogEntry&) const;
    bool hasInFlightCatalogAddonEnrich() const;

signals:
    void noticeRequested(const QString& message);
    void catalogLoadingChanged();
    void catalogPartialChanged();
    void catalogStatusChanged();
    void activeCatalogSourceIdChanged();
    void activeCatalogSourceIdsChanged();
    void catalogCountsChanged();
    void hydraCatalogUrlValidated(const QString&, bool, int, const QString&);
    void hydraLibrarySourcesLoaded(const QVariantList& sources);
    void hydraLibrarySourcesFailed(const QString& error);
    void entryMetadataChanged(const QString&);
    void catalogHeroCoverChanged(const QString& entryId);
    /** A local card cover was applied for this entry (the details page refreshes its poster). */
    void catalogCoverChanged(const QString& entryId);
    /** A trailer finished downloading; localUrl is what the player opens. */
    void trailerReady(const QString& remoteUrl, const QString& localUrl);
    void trailerProgress(const QString& remoteUrl, double fraction);
    void trailerFailed(const QString& remoteUrl);
    void catalogFiltersChanged();
    void availableCatalogGenresChanged();
    /** Fired when ensureCatalogAddons finished (or was already complete). */
    void catalogAddonsReady(const QString& entryId);

private:
    friend class ::CoreFlowTests;
    void onCatalogMetadataReady(const QString& entryId, const GameMetadata& metadata);
    void applyMetadataToEntry(CatalogEntry&, const GameMetadata&) const;
    void syncEntryToCatalogModel(const QString&);
    void fetchCatalogAddons(const QString& sourceId, const QString& resolved);
    void wireSourceLoaders();

    Services m_services;
    CatalogFilterService* m_catalogFilters = nullptr;
    CatalogDiscoveryService* m_catalogDiscovery = nullptr;
    ContentRatingStore* m_contentRatings = nullptr;
    CatalogFeedLoader* m_catalogValidateLoader = nullptr;
    HydraLibraryDirectory* m_hydraLibrary = nullptr;
    TrailerCache* m_trailerCache = nullptr;
    QSet<QString> m_catalogAddonEnrichInFlight;
    /** Games whose DLC lookup finished since the catalog last reloaded. */
    QSet<QString> m_catalogAddonsLookedUp;
    QList<QFuture<void>> m_catalogAddonEnrichFutures;
    bool m_catalogAddonEnrichCallbackActive = false;
};

} // namespace arachnel::core
