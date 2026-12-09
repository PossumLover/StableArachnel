#include "core_controller_impl.h"

#include "catalog_genre_normalize.h"

#include <QUrl>
#include <QDate>
#include <QWriteLocker>

namespace arachnel::core {

void CoreController::showNotice(const QString& message, bool addToHistory)
{
    if (message.isEmpty())
        return;
    m_userNotice = message;
    ++m_userNoticeSerial;
    if (addToHistory)
        m_notifications.add(message, notificationKindForMessage(message));
    emit userNoticeChanged();
}

void CoreController::markNotificationsRead()
{
    m_notifications.markAllRead();
}

void CoreController::clearNotifications()
{
    m_notifications.clear();
}

const CatalogEntry* CatalogFacade::findCatalogEntry(const QString& entryId) const
{
    const QString resolved = repairCatalogEntryId(entryId);
    const auto cacheIt = m_services.catalogIdToCacheIndex.constFind(resolved);
    if (cacheIt != m_services.catalogIdToCacheIndex.cend()) {
        const int idx = cacheIt.value();
        if (idx >= 0 && idx < m_services.catalogCache.size())
            return &m_services.catalogCache.at(idx);
    }
    // Non-showcase source rows (FreeTP under a steamidra card) live in offers / bySource.
    if (m_services.catalogController) {
        if (const CatalogEntry* deep = m_services.catalogController->entryByIdDeep(resolved))
            return deep;
        if (resolved != entryId) {
            if (const CatalogEntry* deep = m_services.catalogController->entryByIdDeep(entryId))
                return deep;
        }
    }
    if (const CatalogEntry* found = m_services.catalog.entryById(resolved))
        return found;
    if (resolved != entryId)
        return m_services.catalog.entryById(entryId);
    return nullptr;
}

std::optional<CatalogEntry> InstallFacade::resolveCatalogEntry(const QString& entryId) const
{
    if (const CatalogEntry* found = m_services.catalogFacade.findCatalogEntry(entryId))
        return *found;

    const LibraryGame* game = m_services.libraryStore.gameById(entryId);
    if (!game || game->magnetUri.isEmpty())
        return std::nullopt;

    CatalogEntry entry;
    entry.id = game->id;
    entry.title = game->title;
    entry.coverUrl = game->coverUrl;
    entry.sourceId = game->sourceId;
    entry.version = game->version;
    entry.sizeLabel = game->sizeLabel;
    entry.uploadDate = game->uploadDate;
    entry.installKind = game->installKind;
    entry.steamAppId = game->steamAppId;
    entry.magnetUris.append(game->magnetUri);
    if (entry.steamAppId.isEmpty() && game->magnetUri.startsWith(QStringLiteral("steam://app/")))
        entry.steamAppId = game->magnetUri.mid(QStringLiteral("steam://app/").size());
    return entry;
}

const CatalogComponent* CatalogFacade::findCatalogAddon(const CatalogEntry& entry,
                                                         const QString& addonId) const
{
    for (const auto& addon : entry.addons) {
        if (addon.id == addonId)
            return &addon;
    }
    return nullptr;
}

void CatalogFacade::applyCachedMetadata(CatalogEntry& entry) const
{
    if (!entry.coverUrl.startsWith(QStringLiteral("file:"))) {
        const bool http = entry.coverUrl.startsWith(QStringLiteral("http://"), Qt::CaseInsensitive)
                          || entry.coverUrl.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive);
        if (entry.steamAppId.isEmpty() && entry.remoteCoverUrl.isEmpty() && http)
            entry.remoteCoverUrl = entry.coverUrl;
        entry.coverUrl.clear();
    }
    const GameMetadata metadata = m_services.metadataService->metadataForTitle(entry.title);
    if (!metadata.steamAppId.isEmpty() && entry.steamAppId.isEmpty())
        entry.steamAppId = metadata.steamAppId;
    if (metadata.recommendationsTotal > 0)
        entry.recommendationsTotal = metadata.recommendationsTotal;
    if (metadata.metacriticScore > 0)
        entry.metacriticScore = metadata.metacriticScore;
    if (metadata.currentPlayers >= 0) {
        entry.currentPlayers = metadata.currentPlayers;
        entry.playersFetchedAt = metadata.playersFetchedAt;
    }
    prepareCatalogEntry(entry);
}

QString CoreController::sourceWebsiteFor(const QString& sourceId) const
{
    if (sourceId == QStringLiteral("freetp"))
        return QStringLiteral("https://freetp.org/");
    // Do not invent a website from catalogUrl (relay / API hosts are not a public source site).
    Q_UNUSED(sourceId);
    return {};
}

void CatalogFacade::applyMetadataToEntry(CatalogEntry& entry,
                                          const GameMetadata& metadata) const
{
    // Full enrich for a single opened game / peek — cold fields OK on one row.
    if (!metadata.description.isEmpty())
        entry.description = metadata.description;
    if (!metadata.genres.isEmpty()) {
        // Keep Ryuu DRM token when Steam store genres replace the catalog string.
        const bool hadDrm = entry.hasDrm
                            || entry.genres.contains(QStringLiteral("DRM"), Qt::CaseInsensitive);
        entry.genres = metadata.genres;
        if (hadDrm && !entry.genres.contains(QStringLiteral("DRM"), Qt::CaseInsensitive)) {
            if (!entry.genres.isEmpty())
                entry.genres += QStringLiteral(", ");
            entry.genres += QStringLiteral("DRM");
        }
    }
    if (!metadata.steamAppId.isEmpty() && entry.steamAppId.isEmpty())
        entry.steamAppId = metadata.steamAppId;
    if (!metadata.sizeLabel.isEmpty())
        entry.sizeLabel = metadata.sizeLabel;
    if (!metadata.trailerUrl.isEmpty())
        entry.trailerUrl = metadata.trailerUrl;
    if (!metadata.trailerThumbnailUrl.isEmpty())
        entry.trailerThumbnailUrl = metadata.trailerThumbnailUrl;
    if (!metadata.screenshotUrls.isEmpty())
        entry.screenshotUrls = metadata.screenshotUrls;
    if (metadata.recommendationsTotal > 0)
        entry.recommendationsTotal = metadata.recommendationsTotal;
    if (metadata.metacriticScore > 0)
        entry.metacriticScore = metadata.metacriticScore;
    if (!metadata.releaseDate.isEmpty()) {
        const QDate release = QDate::fromString(metadata.releaseDate.left(10), Qt::ISODate);
        if (release.isValid()) {
            entry.releaseDay = release.toJulianDay();
        } else {
            // Steam often uses "1 Jan, 2020" — keep score via prepare only.
            const QDate parsed = QDate::fromString(metadata.releaseDate, QStringLiteral("d MMM, yyyy"));
            if (parsed.isValid())
                entry.releaseDay = parsed.toJulianDay();
        }
    }
    if (metadata.currentPlayers >= 0) {
        entry.currentPlayers = metadata.currentPlayers;
        entry.playersFetchedAt = metadata.playersFetchedAt;
    }
    const quint32 existingGenreBits = entry.genreBits;
    const quint8 existingPlay = entry.playModeMask;
    prepareCatalogEntry(entry);
    entry.genreBits |= existingGenreBits;
    entry.playModeMask |= existingPlay;
    if (!metadata.description.isEmpty())
        entry.description = metadata.description;
    if (!metadata.screenshotUrls.isEmpty())
        entry.screenshotUrls = metadata.screenshotUrls;
    if (!metadata.trailerUrl.isEmpty())
        entry.trailerUrl = metadata.trailerUrl;
    if (!metadata.trailerThumbnailUrl.isEmpty())
        entry.trailerThumbnailUrl = metadata.trailerThumbnailUrl;
}

void CatalogFacade::syncEntryToCatalogModel(const QString& entryId)
{
    m_services.catalog.notifyEntryChanged(entryId);
}

InstallKind InstallFacade::detectInstallKindForEntry(const QString& sourceId,
                                                      const QString& downloadPath) const
{
    if (downloadPath.isEmpty() || !m_services.installAnalyzer)
        return InstallKind::PortableArchive;

    InstallContext ctx;
    ctx.sourceId = sourceId;
    ctx.downloadPath = downloadPath;
    return m_services.installAnalyzer->resolveDownload(ctx).analysis.kind;
}

bool InstallFacade::hasInstallHandlerForPath(const QString& sourceId,
                                              const QString& downloadPath) const
{
    if (downloadPath.isEmpty() || !m_services.installAnalyzer)
        return false;

    InstallContext ctx;
    ctx.sourceId = sourceId;
    ctx.downloadPath = downloadPath;
    return m_services.installAnalyzer->resolveDownload(ctx).installerPlugin != nullptr;
}

void CoreController::syncInstallKindProbeSuspension()
{
    if (!m_installKindProbe)
        return;
    m_installKindProbe->setBackgroundProbesEnabled(!m_settings.torboxEnabled() && m_jobs.activeCount() == 0);
}

void CatalogFacade::syncCatalogInstallKind(const QString& entryId, InstallKind kind)
{
    const auto it = m_services.catalogIdToCacheIndex.constFind(entryId);
    if (it == m_services.catalogIdToCacheIndex.cend())
        return;
    const int idx = it.value();
    QWriteLocker locker(&m_services.catalogCacheLock);
    if (idx < 0 || idx >= m_services.catalogCache.size())
        return;
    CatalogEntry& entry = m_services.catalogCache[idx];
    if (entry.installKind == kind)
        return;
    entry.installKind = kind;
    locker.unlock();
    syncEntryToCatalogModel(entryId);
}

QString CatalogFacade::trailerSource(const QString& remoteUrl)
{
    if (!m_trailerCache)
        return remoteUrl;
    const QString local = m_trailerCache->localUrlFor(remoteUrl);
    if (!local.isEmpty())
        return local;
    // A stream is never opened from the network (slow start, and closing it mid-load blocks the
    // window): the caller waits for trailerReady after prefetchTrailer.
    return TrailerCache::isHls(remoteUrl) ? QString() : remoteUrl;
}

QString CatalogFacade::trailerPreviewUrl(const QString& remoteUrl) const
{
    // Steam keeps microtrailer.mp4 in the same folder as the HLS / DASH manifests.
    const QUrl url(remoteUrl);
    const QString path = url.path();
    if (url.host() != QStringLiteral("video.akamai.steamstatic.com")
        || !path.startsWith(QStringLiteral("/store_trailers/"))
        || !(path.endsWith(QStringLiteral(".m3u8")) || path.endsWith(QStringLiteral(".mpd"))))
        return remoteUrl;
    QUrl preview(url);
    preview.setPath(path.left(path.lastIndexOf(QLatin1Char('/')) + 1)
                    + QStringLiteral("microtrailer.mp4"));
    return preview.toString();
}

void CatalogFacade::prefetchTrailer(const QString& remoteUrl)
{
    if (m_trailerCache)
        m_trailerCache->prefetch(remoteUrl);
}

void CatalogFacade::requestCatalogCover(const QString& entryId)
{
    if (m_services.catalogCovers)
        m_services.catalogCovers->requestCatalogCover(entryId);
}

void CatalogFacade::cancelCatalogCover(const QString& entryId)
{
    if (m_services.catalogCovers)
        m_services.catalogCovers->cancelCatalogCover(entryId);
}

void CatalogFacade::invalidateCatalogCover(const QString& entryId)
{
    if (m_services.catalogCovers)
        m_services.catalogCovers->invalidateCatalogCover(entryId);
}

void CatalogFacade::requestCatalogHeroCover(const QString& entryId)
{
    if (m_services.catalogCovers)
        m_services.catalogCovers->requestCatalogHeroCover(entryId);
}

QString CatalogFacade::catalogHeroCoverUrl(const QString& entryId) const
{
    return m_services.catalogCovers ? m_services.catalogCovers->heroCoverUrl(entryId) : QString{};
}

QVariantMap CatalogFacade::coverFetchMetrics() const
{
    QVariantMap out;
    if (m_services.coverCache)
        out.insert(QStringLiteral("cache"), m_services.coverCache->statsMap());
    if (m_services.catalogCovers)
        out.insert(QStringLiteral("coordinator"), m_services.catalogCovers->statsMap());
    return out;
}

QString CatalogFacade::coverMetricsText() const
{
    return m_services.catalogCovers ? m_services.catalogCovers->metricsText() : QStringLiteral("cover n/a");
}

void CatalogFacade::resetCoverFetchMetrics()
{
    if (m_services.coverCache)
        m_services.coverCache->resetStats();
    if (m_services.catalogCovers)
        m_services.catalogCovers->resetStats();
}

void CatalogFacade::enrichCatalogEntry(const QString& entryId)
{
    const CatalogEntry* entry = findCatalogEntry(entryId);
    if (!entry)
        return;

    m_services.metadataService->queueFetch(entryId, entry->title, MetadataFetchMode::Full,
                                  m_services.settings.uiLanguage(), entry->steamAppId);

    if (m_services.installKindProbe) {
        QString magnet;
        for (const QString& uri : entry->magnetUris) {
            if (uri.startsWith(QStringLiteral("magnet:"), Qt::CaseInsensitive)) {
                magnet = uri;
                break;
            }
        }
        if (magnet.isEmpty())
            magnet = entry->magnetUris.value(0);
        if (!magnet.isEmpty())
            m_services.installKindProbe->prioritizeEntry(entry->sourceId, entryId, magnet);
    }
}

int CatalogFacade::catalogTypeFilter() const
{
    return m_catalogFilters ? m_catalogFilters->typeFilter() : -1;
}

void CatalogFacade::setCatalogTypeFilter(int filter)
{
    if (m_catalogFilters)
        m_catalogFilters->setTypeFilter(filter);
}

int CatalogFacade::catalogSizeFilter() const
{
    return m_catalogFilters ? m_catalogFilters->sizeFilter() : 0;
}

void CatalogFacade::setCatalogSizeFilter(int filter)
{
    if (m_catalogFilters)
        m_catalogFilters->setSizeFilter(filter);
}

int CatalogFacade::catalogRecencyFilter() const
{
    return m_catalogFilters ? m_catalogFilters->recencyFilter() : 0;
}

void CatalogFacade::setCatalogRecencyFilter(int filter)
{
    if (m_catalogFilters)
        m_catalogFilters->setRecencyFilter(filter);
}

bool CatalogFacade::catalogHasAddonsFilter() const
{
    return m_catalogFilters && m_catalogFilters->hasAddonsFilter();
}

void CatalogFacade::setCatalogHasAddonsFilter(bool enabled)
{
    if (m_catalogFilters)
        m_catalogFilters->setHasAddonsFilter(enabled);
}

QString CatalogFacade::catalogGenreFilter() const
{
    return m_catalogFilters ? m_catalogFilters->genreFilter() : QString();
}

void CatalogFacade::setCatalogGenreFilter(const QString& genre)
{
    if (m_catalogFilters)
        m_catalogFilters->setGenreFilter(genre);
}

int CatalogFacade::catalogPlayModeFilter() const
{
    return m_catalogFilters ? m_catalogFilters->playModeFilter() : 0;
}

void CatalogFacade::setCatalogPlayModeFilter(int filter)
{
    if (m_catalogFilters)
        m_catalogFilters->setPlayModeFilter(filter);
}

int CatalogFacade::catalogActiveFilterCount() const
{
    return m_catalogFilters ? m_catalogFilters->activeFilterCount() : 0;
}

QStringList CatalogFacade::availableCatalogGenres() const
{
    if (m_catalogFilters)
        return m_catalogFilters->availableGenres();
    return {};
}

QVariantMap CatalogFacade::catalogGenreCounts() const
{
    return m_catalogFilters ? m_catalogFilters->genreCounts() : QVariantMap{};
}

QString CatalogFacade::catalogGenreLabel(const QString& canonicalKey) const
{
    return genreDisplayLabel(canonicalKey);
}

QStringList CatalogFacade::displayGenreTokens(const QString& genres) const
{
    QStringList labels;
    for (const QString& raw : genres.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString label = raw.trimmed();
        const QString key = canonicalizeGenreToken(label);
        if (!label.isEmpty() && label.compare(QLatin1String("DRM"), Qt::CaseInsensitive) != 0
            && key != QLatin1String("Early Access") && key != QLatin1String("Free to Play")
            && label != genreDisplayLabel(QStringLiteral("Early Access"))
            && label != genreDisplayLabel(QStringLiteral("Free to Play")))
            labels.append(label);
    }
    return labels;
}

QStringList CatalogFacade::hiddenCatalogSourceIds() const
{
    return m_catalogFilters ? m_catalogFilters->hiddenSourceIds() : QStringList();
}

void CatalogFacade::setHiddenCatalogSourceIds(const QStringList& ids)
{
    if (m_catalogFilters)
        m_catalogFilters->setHiddenSourceIds(ids);
}

void CatalogFacade::setCatalogSourceHidden(const QString& sourceId, bool hidden)
{
    if (m_catalogFilters)
        m_catalogFilters->setSourceHidden(sourceId, hidden);
}

void CatalogFacade::clearCatalogFilters()
{
    if (m_catalogFilters)
        m_catalogFilters->clearFilters();
}

void CatalogFacade::setCatalogFilters(int typeFilter, int sizeFilter, int recencyFilter,
                                       bool hasAddonsFilter, const QString& genreFilter,
                                       int playModeFilter)
{
    if (m_catalogFilters)
        m_catalogFilters->setFilters(typeFilter, sizeFilter, recencyFilter, hasAddonsFilter,
                                     genreFilter, playModeFilter);
}

void CatalogFacade::applyCatalogPresentation(int sortMode, int typeFilter, int sizeFilter,
                                              int recencyFilter, bool hasAddonsFilter,
                                              const QString& genreFilter, int playModeFilter)
{
    if (m_catalogFilters)
        m_catalogFilters->applyPresentation(sortMode, typeFilter, sizeFilter, recencyFilter,
                                            hasAddonsFilter, genreFilter, playModeFilter);
}

void CatalogFacade::applyCatalogFilter(const QString& query)
{
    if (!m_catalogFilters)
        return;
    m_catalogFilters->setActiveQuery(query);
    m_catalogFilters->applyFilter(query);
}

void CatalogFacade::rebuildAvailableCatalogGenres()
{
    // Keep the previous counts during a merge; the filter worker publishes the replacement.
    if (m_catalogFilters)
        m_catalogFilters->invalidateGenreCounts();
}

void CatalogFacade::warmActiveCatalogCovers()
{
    if (!m_services.catalogCovers || !m_services.catalogController)
        return;
    m_services.catalogCovers->warmActiveCatalogCovers(m_services.catalogController->activeCatalogSourceIds(),
                                             m_catalogFilters->activeQuery(), 12);
}

void CatalogFacade::rebuildCatalogIdIndex()
{
    m_services.catalogIdToCacheIndex.clear();
    // Reloaded rows carry fresh relay data, so their DLC is looked up again.
    m_catalogAddonsLookedUp.clear();
    m_services.catalogIdToCacheIndex.reserve(m_services.catalogCache.size());
    for (int i = 0; i < m_services.catalogCache.size(); ++i)
        m_services.catalogIdToCacheIndex.insert(m_services.catalogCache.at(i).id, i);
}

} // namespace arachnel::core
