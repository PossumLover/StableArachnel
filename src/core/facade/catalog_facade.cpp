#include "catalog_facade.h"

#include "catalog_controller.h"
#include "catalog_cover_coordinator.h"
#include "catalog_feed_loader.h"
#include "catalog_filter_service.h"
#include "content_rating_store.h"
#include "game_metadata_service.h"
#include "hydra_library_directory.h"
#include "install_kind_probe_service.h"
#include "settings_store.h"
#include "trailer_cache.h"

namespace arachnel::core {

CatalogFacade::CatalogFacade(Services services, QObject* parent)
    : QObject(parent), m_services(services)
{
    if (!m_services.catalogController) // Crash reporter mode
        return;
    connect(m_services.installKindProbe, &InstallKindProbeService::installKindResolved, this,
            &CatalogFacade::syncCatalogInstallKind);
    connect(m_services.metadataService, &GameMetadataService::metadataReady, this,
            &CatalogFacade::onCatalogMetadataReady);
    connect(m_services.catalogController, &CatalogController::catalogLoadingChanged, this,
            [this](bool) { emit catalogLoadingChanged(); });
    connect(m_services.catalogController, &CatalogController::catalogPartialChanged, this,
            &CatalogFacade::catalogPartialChanged);
    connect(m_services.catalogController, &CatalogController::catalogStatusChanged, this,
            [this](const QString&) { emit catalogStatusChanged(); });
    connect(m_services.catalogController, &CatalogController::activeCatalogSourcesChanged, this,
            [this]() {
                emit activeCatalogSourceIdsChanged();
                emit activeCatalogSourceIdChanged();
            });
    connect(m_services.catalogController, &CatalogController::catalogCountsChanged, this,
            &CatalogFacade::catalogCountsChanged);
    connect(m_services.catalogController, &CatalogController::noticeRequested, this,
            &CatalogFacade::noticeRequested);

    m_trailerCache = new TrailerCache(this);
    connect(m_trailerCache, &TrailerCache::ready, this, &CatalogFacade::trailerReady);
    connect(m_trailerCache, &TrailerCache::progress, this, &CatalogFacade::trailerProgress);
    connect(m_trailerCache, &TrailerCache::failed, this, &CatalogFacade::trailerFailed);
    connect(m_services.catalogCovers, &CatalogCoverCoordinator::coverApplied, this,
            [this](const QString& entryId, const QString& coverUrl) {
                // Discovery shelves use CatalogShelfModel, not CatalogModel - refresh them too.
                if (m_catalogDiscovery)
                    m_catalogDiscovery->onEntryMetadataChanged(entryId);

                // The card poster is ready once the local cover has been applied.
                if (!coverUrl.startsWith(QStringLiteral("file:")))
                    return;
                emit catalogCoverChanged(entryId);
            });
    connect(m_services.catalogCovers, &CatalogCoverCoordinator::heroCoverApplied, this,
            [this](const QString& entryId, const QString&) {
                emit catalogHeroCoverChanged(entryId);
            });
    wireSourceLoaders();
}

void CatalogFacade::initializePresentation()
{
    m_services.catalog.bindSource(&m_services.catalogCache);
    m_contentRatings = new ContentRatingStore(this);
    m_catalogFilters = new CatalogFilterService(&m_services.catalog, this);
    m_catalogFilters->setCache(&m_services.catalogCache);
    m_catalogFilters->setCacheLock(&m_services.catalogCacheLock);
    connect(m_catalogFilters, &CatalogFilterService::filtersChanged, this,
            &CatalogFacade::catalogFiltersChanged);
    connect(m_catalogFilters, &CatalogFilterService::availableGenresChanged, this,
            &CatalogFacade::availableCatalogGenresChanged);
    m_catalogFilters->setContentRatings(m_contentRatings);
    m_catalogFilters->setHideAdult(m_services.settings.hideAdultGames());
    m_catalogDiscovery = new CatalogDiscoveryService(this);
    m_catalogDiscovery->setCache(&m_services.catalogCache);
    m_catalogDiscovery->setIdIndex(&m_services.catalogIdToCacheIndex);
    m_catalogDiscovery->setContentRatings(m_contentRatings);
    m_catalogDiscovery->setHideAdult(m_services.settings.hideAdultGames());
    connect(&m_services.settings, &SettingsStore::hideAdultGamesChanged, this, [this]() {
        m_catalogFilters->setHideAdult(m_services.settings.hideAdultGames());
        m_catalogDiscovery->setHideAdult(m_services.settings.hideAdultGames());
    });
    // Ratings arrive in the background (first run: a few minutes for the whole
    // catalog); re-flag rows and re-apply the current view as they do.
    connect(m_contentRatings, &ContentRatingStore::ratingsChanged, this, [this]() {
        // Flag rows on the filter worker, not here: a rebuild walks the whole catalog.
        m_catalogFilters->invalidateTable();
        m_catalogFilters->scheduleRefilter();
        m_catalogDiscovery->onCatalogCacheRebuilt();
    });
}

void CatalogFacade::refreshDiscovery()
{
    if (m_catalogDiscovery)
        m_catalogDiscovery->onCatalogCacheRebuilt();
    if (m_contentRatings) {
        QReadLocker locker(&m_services.catalogCacheLock);
        m_contentRatings->requestMissing(m_services.catalogCache);
    }
}

void CatalogFacade::invalidateFilterTable()
{
    if (m_catalogFilters)
        m_catalogFilters->invalidateTable();
}

void CatalogFacade::stopFiltering()
{
    if (m_catalogFilters)
        m_catalogFilters->stop();
}

void CatalogFacade::cancelValidation()
{
    if (m_catalogValidateLoader)
        m_catalogValidateLoader->cancelActive();
}

void CatalogFacade::wireSourceLoaders()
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
            &CatalogFacade::hydraLibrarySourcesLoaded);
    connect(m_hydraLibrary, &HydraLibraryDirectory::failed, this,
            &CatalogFacade::hydraLibrarySourcesFailed);
}

void CatalogFacade::onCatalogMetadataReady(const QString& entryId, const GameMetadata& metadata)
{
    bool applied = false;
    {
        QWriteLocker locker(&m_services.catalogCacheLock);
        // Index lookup instead of scanning ~125k rows per metadata result.
        const auto idxIt = m_services.catalogIdToCacheIndex.constFind(entryId);
        if (idxIt != m_services.catalogIdToCacheIndex.cend() && idxIt.value() >= 0
            && idxIt.value() < m_services.catalogCache.size()
            && m_services.catalogCache.at(idxIt.value()).id == entryId) {
            applyMetadataToEntry(m_services.catalogCache[idxIt.value()], metadata);
            applied = true;
        }
    }
    if (applied) {
        syncEntryToCatalogModel(entryId);
        const int cacheIndex = m_services.catalogIdToCacheIndex.value(entryId, -1);
        if (m_catalogFilters && cacheIndex >= 0)
            m_catalogFilters->syncFilterRow(cacheIndex);
    }
    if (!metadata.coverUrl.isEmpty())
        m_services.catalogCovers->ensureDiskCover(entryId, metadata.coverUrl);
    else
        m_services.catalogCovers->applyCover(entryId, {});
    emit entryMetadataChanged(entryId);
    if (m_catalogDiscovery)
        m_catalogDiscovery->onEntryMetadataChanged(entryId);
}

bool CatalogFacade::catalogLoading() const
{
    return m_services.catalogController && m_services.catalogController->catalogLoading();
}

void CatalogFacade::startCatalogLoadEarly()
{
    if (!m_services.catalogController)
        return;
    pruneDisabledCatalogSources();
    m_services.catalogController->ensureActiveSourceCatalogs();
}

bool CatalogFacade::catalogPartial() const
{
    return m_services.catalogController && m_services.catalogController->catalogPartial();
}

QString CatalogFacade::catalogStatus() const
{
    return m_services.catalogController ? m_services.catalogController->catalogStatus() : QString();
}

QString CatalogFacade::activeCatalogSourceId() const
{
    return m_services.catalogController ? m_services.catalogController->activeCatalogSourceId() : QString();
}

QStringList CatalogFacade::activeCatalogSourceIds() const
{
    return m_services.catalogController ? m_services.catalogController->activeCatalogSourceIds() : QStringList();
}

} // namespace arachnel::core
