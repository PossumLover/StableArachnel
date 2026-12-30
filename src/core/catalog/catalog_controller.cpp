#include "catalog_controller.h"
#include "torbox_cache_service.h"

#include "catalog_disk_cache.h"
#include "catalog_feed_loader.h"
#include "catalog_model.h"
#include "catalog_parser.h"
#include "catalog_identity.h"
#include "catalog_merge.h"
#include "catalog_search_utils.h"
#include "catalog_snapshot.h"
#include "crash_log.h"
#include "plugin_catalog_json.h"
#include "plugin_host.h"
#include "plugin_source_sync.h"
#include "source_plugin_model.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QFutureWatcher>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QReadLocker>
#include <QSet>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <QWriteLocker>
#include <QtConcurrent>

#include "process_memory.h"

#include <functional>
#include <optional>

namespace arachnel::core {
namespace {

// Normalizes ids and runs the per-entry prepare hook. Kept on one thread on purpose: with the
// per-token caches in prepareCatalogEntry the whole pass is ~150 ms for 125k rows, and splitting
// it across threads measured slower (each thread rebuilds its own caches and the cores are busy
// with startup).
void prepareCatalogRows(QVector<CatalogEntry>& entries, const QString& sourceId,
                        const std::function<void(CatalogEntry&)>& prepare)
{
    for (CatalogEntry& entry : entries) {
        entry.sourceId = sourceId;
        entry.id = repairCatalogEntryId(entry.id);
        if (prepare)
            prepare(entry);
        else
            prepareCatalogEntry(entry);
    }
}

// ARACHNEL_MEMLOG only: what the entries themselves hold (struct + string payloads + headers).
qint64 estimateCatalogBytes(const QVector<CatalogEntry>& entries)
{
    constexpr qint64 kStrHeader = 32; // QArrayData header + allocator overhead, roughly
    auto str = [](const QString& v) -> qint64 {
        return v.isEmpty() ? 0 : kStrHeader + v.capacity() * 2;
    };
    auto list = [&](const QStringList& l) -> qint64 {
        qint64 n = l.isEmpty() ? 0 : kStrHeader + l.capacity() * qint64(sizeof(QString));
        for (const QString& v : l)
            n += str(v);
        return n;
    };
    qint64 total = entries.capacity() * qint64(sizeof(CatalogEntry));
    for (const CatalogEntry& e : entries) {
        total += str(e.id) + str(e.title) + str(e.coverUrl) + str(e.remoteCoverUrl) + str(e.sourceId)
            + str(e.sourcePageUrl) + str(e.version) + str(e.sizeLabel) + str(e.description)
            + str(e.genres) + str(e.steamAppId) + str(e.trailerUrl) + str(e.trailerThumbnailUrl)
            + list(e.screenshotUrls) + list(e.magnetUris) + str(e.uploadDate) + str(e.parentEntryId)
            + str(e.titleLower);
        if (!e.addons.isEmpty())
            total += kStrHeader + e.addons.capacity() * qint64(sizeof(CatalogComponent));
        for (const CatalogComponent& c : e.addons) {
            total += str(c.id) + str(c.title) + list(c.magnetUris) + str(c.downloadUrl) + str(c.referer)
                + str(c.getfileUrl) + str(c.fileSize) + str(c.uploadDate) + str(c.coverUrl)
                + list(c.screenshotUrls);
        }
    }
    return total;
}

struct PluginCatalogLoad {
    QVector<CatalogEntry> entries;
    QByteArray payloadSha;
};

QVector<CatalogEntry> parseDiskCatalogPayload(const QByteArray& payload, const QString& sourceId)
{
    // Plugin JSON uses schema + entries[]; parseCatalogFeed treats "entries" as Ryuu
    // and used to drop FreeTP magnets. Prefer the plugin parser when schema matches.
    // Parsing a 70 MB feed just to read its "schema" field doubled the load time and
    // the peak memory. Object keys are written sorted, so the marker sits in the
    // first or last few KB; a false positive only costs the fallback chain below.
    constexpr qsizetype kSchemaProbe = 4096;
    const QByteArray marker("arachnel.plugin.catalog");
    QVector<CatalogEntry> entries;
    if (payload.left(kSchemaProbe).contains(marker) || payload.right(kSchemaProbe).contains(marker))
        entries = parsePluginCatalogJson(payload, sourceId);
    if (entries.isEmpty())
        entries = parseCatalogFeed(payload, sourceId);
    if (entries.isEmpty())
        entries = parsePluginCatalogJson(payload, sourceId);
    return entries;
}

// One plugin catalog load, shared by the first load and the background revalidation.
//  1. Plugins that export the catalog-source extension: the host downloads, caches and scans the
//     raw feed and the plugin only normalizes rows (see plugin_api.h).
//  2. Everything else, and any failure of (1): the plugin's catalog_json, exactly as before.
// Entries come back prepared; `entries` empty with `payloadSha == expectedSha` means unchanged.
PluginCatalogLoad loadPluginCatalogEntries(PluginHost* host, const QString& sourceId,
                                           const QByteArray& expectedSha,
                                           const std::function<void(CatalogEntry&)>& prepare,
                                           const PluginSourcePreview& onPreview = {})
{
    PluginCatalogLoad out;
    logMemoryStage(QStringLiteral("plugin load start %1").arg(sourceId));
    if (pluginCatalogSourceEnabled() && host->pluginHasCatalogSource(sourceId)) {
        PluginSourceSyncResult synced = syncPluginCatalogSource(*host, sourceId, expectedSha, false, onPreview);
        logMemoryStage(QStringLiteral("plugin source synced %1 n=%2").arg(sourceId).arg(synced.entries.size()));
        if (synced.status == PluginSourceSyncResult::Status::Unchanged) {
            out.payloadSha = synced.payloadKey;
            return out;
        }
        if (synced.status == PluginSourceSyncResult::Status::Loaded) {
            out.payloadSha = synced.payloadKey;
            out.entries = std::move(synced.entries);
            prepareCatalogRows(out.entries, sourceId, prepare);
            return out;
        }
        logDiagnostic(QStringLiteral("Plugin %1: catalog source failed (%2) - using catalog_json")
                          .arg(sourceId, synced.error));
    }

    QByteArray payload = host->loadPluginCatalogPayload(sourceId, &out.payloadSha, /*persist=*/false);
    if (payload.isEmpty())
        return out;
    if (!expectedSha.isEmpty() && out.payloadSha == expectedSha) {
        // Unchanged: only refreshes the cache stamps, nothing is rewritten.
        CatalogDiskCache::savePayload(sourceId, payload, {}, out.payloadSha);
        return out;
    }
    out.entries = parsePluginCatalogJson(payload, sourceId);
    logMemoryStage(QStringLiteral("plugin json parsed %1 n=%2").arg(sourceId).arg(out.entries.size()));
    // Snapshot first, then the payload/.meta key: the two never disagree, so the next
    // launch can use the snapshot.
    if (!out.entries.isEmpty() && !out.payloadSha.isEmpty())
        CatalogSnapshot::save(sourceId, out.payloadSha, out.entries);
    CatalogDiskCache::savePayload(sourceId, payload, {}, out.payloadSha);
    payload.clear();
    prepareCatalogRows(out.entries, sourceId, prepare);
    return out;
}

bool catalogCacheHasPollutedIds(const QVector<CatalogEntry>& entries)
{
    for (const CatalogEntry& entry : entries) {
        if (entry.id.startsWith(QStringLiteral("count:")))
            return true;
    }
    return false;
}

} // namespace

CatalogController::CatalogController(CatalogModel* catalog, SourcePluginModel* sources,
                                     PluginHost* pluginHost, QVector<CatalogEntry>* mergedCache,
                                     Hooks hooks, QObject* parent)
    : QObject(parent)
    , m_catalog(catalog)
    , m_sources(sources)
    , m_pluginHost(pluginHost)
    , m_mergedCache(mergedCache)
    , m_hooks(std::move(hooks))
    , m_loader(new CatalogFeedLoader(this))
    , m_probeLoader(new CatalogFeedLoader(this))
    , m_cacheTtlTimer(new QTimer(this))
{
    m_cacheTtlTimer->setInterval(60 * 1000);
    connect(m_cacheTtlTimer, &QTimer::timeout, this, &CatalogController::refreshStaleSources);
    m_cacheTtlTimer->start();

    connect(m_loader, &CatalogFeedLoader::feedLoaded, this,
            [this](const QString& sourceId, QVector<CatalogEntry> entries,
                   const QByteArray& payloadSha) {
                m_catalogHttpLoadActive = false;
                if (!payloadSha.isEmpty() && m_sourcePayloadSha.value(sourceId) == payloadSha
                    && m_catalogBySource.contains(sourceId)) {
                    m_sourceLoadedAtMs.insert(sourceId, QDateTime::currentMSecsSinceEpoch());
                    m_loadingSourceIds.remove(sourceId);
                    updateCatalogLoadingState();
                    processCatalogLoadQueue();
                    return;
                }
                if (!payloadSha.isEmpty())
                    m_sourcePayloadSha.insert(sourceId, payloadSha);

                // Prepare off the UI thread (same as disk/plugin paths).
                auto* watcher = new QFutureWatcher<QVector<CatalogEntry>>(this);
                m_inFlightPluginCatalogWatchers.append(watcher);
                const auto prepare = m_hooks.prepareEntry;
                connect(watcher, &QFutureWatcher<QVector<CatalogEntry>>::finished, this,
                        [this, watcher, sourceId]() {
                            m_inFlightPluginCatalogWatchers.removeAll(watcher);
                            // takeResult() moves the vector out of the future. result() would
                            // leave a second reference behind, and normalizing the entries
                            // below would then deep-copy the whole 125k-row catalog.
                            QVector<CatalogEntry> prepared = watcher->future().takeResult();
                            watcher->deleteLater();
                            storeCatalogForSource(sourceId, std::move(prepared),
                                                  /*prepareEntries=*/false);
                            processCatalogLoadQueue();
                        });
                watcher->setFuture(QtConcurrent::run(
                    [entries = std::move(entries), sourceId, prepare]() mutable {
                        prepareCatalogRows(entries, sourceId, prepare);
                        return entries;
                    }));
            });
    connect(m_loader, &CatalogFeedLoader::feedNotModified, this,
            [this](const QString& sourceId) {
                m_catalogHttpLoadActive = false;
                m_sourceLoadedAtMs.insert(sourceId, QDateTime::currentMSecsSinceEpoch());
                m_loadingSourceIds.remove(sourceId);
                updateCatalogLoadingState();
                processCatalogLoadQueue();
            });
    connect(m_loader, &CatalogFeedLoader::feedFailed, this,
            [this](const QString& sourceId, const QString& error) {
                m_catalogHttpLoadActive = false;
                m_loadingSourceIds.remove(sourceId);
                m_catalogErrors.insert(sourceId, error);
                emit catalogCountsChanged();
                dropCatalogPreview();
                if (m_activeSourceIds.contains(sourceId) && !m_catalogBySource.contains(sourceId)) {
                    emit noticeRequested(
                        QCoreApplication::translate("Core", "Catalog error: %1").arg(error));
                }
                if (m_activeSourceIds.contains(sourceId))
                    rebuildMergedCatalog();
                else
                    updateCatalogLoadingState();
                processCatalogLoadQueue();
            });
    connect(m_probeLoader, &CatalogFeedLoader::feedCountLoaded, this,
            [this](const QString& tag, int count) {
                if (!tag.startsWith(QStringLiteral("count:")))
                    return;
                const QString sourceId = tag.mid(6);
                m_catalogCounts.insert(sourceId, count);
                m_catalogErrors.remove(sourceId);
                emit catalogCountsChanged();
                if (m_activeSourceIds.contains(sourceId) && !m_catalogBySource.contains(sourceId))
                    requestCatalogLoad(sourceId);
                startNextCatalogPrefetch();
            });
    connect(m_probeLoader, &CatalogFeedLoader::feedFailed, this,
            [this](const QString& tag, const QString& error) {
                if (!tag.startsWith(QStringLiteral("count:")))
                    return;
                m_catalogCounts.insert(tag.mid(6), -1);
                m_catalogErrors.insert(tag.mid(6), error);
                emit catalogCountsChanged();
                startNextCatalogPrefetch();
            });
}

bool CatalogController::catalogLoading() const
{
    // Prefetch count watchers share m_inFlightPluginCatalogWatchers but must not
    // keep the catalog chrome stuck on "Loading…" after games are already shown.
    return !m_loadingSourceIds.isEmpty() || m_catalogHttpLoadActive;
}
QString CatalogController::catalogStatus() const { return m_catalogStatus; }
QString CatalogController::activeCatalogSourceId() const { return m_activeSourceIds.value(0); }
QStringList CatalogController::activeCatalogSourceIds() const { return m_activeSourceIds; }
int CatalogController::catalogEntryCount(const QString& id) const
{
    return id.isEmpty()
               ? -1
               : m_catalogBySource.contains(id) ? m_catalogBySource.value(id).size()
                                                : m_catalogCounts.value(id, -1);
}
QString CatalogController::catalogLoadError(const QString& id) const
{
    return m_catalogErrors.value(id);
}
bool CatalogController::isCatalogSourceSelected(const QString& id) const
{
    return m_activeSourceIds.contains(id);
}
const QHash<QString, QVector<CatalogEntry>>& CatalogController::catalogsBySource() const
{
    return m_catalogBySource;
}

QString CatalogController::normalizeTitleKey(const QString& title)
{
    return catalogTitleKey(title);
}

int CatalogController::showcaseScore(const CatalogEntry& entry)
{
    return catalogShowcaseScore(entry);
}

bool CatalogController::isSourceCacheFresh(const QString& sourceId) const
{
    if (!m_catalogBySource.contains(sourceId))
        return false;
    if (catalogCacheHasPollutedIds(m_catalogBySource.value(sourceId)))
        return false;
    const qint64 loadedAt = m_sourceLoadedAtMs.value(sourceId, 0);
    if (loadedAt <= 0)
        return false;
    return (QDateTime::currentMSecsSinceEpoch() - loadedAt) < kCatalogCacheTtlMs;
}

void CatalogController::refreshStaleSources()
{
    for (const QString& sourceId : m_activeSourceIds) {
        if (!m_catalogBySource.contains(sourceId))
            continue;
        if (isSourceCacheFresh(sourceId))
            continue;
        if (m_loadingSourceIds.contains(sourceId))
            continue;
        // Soft revalidate — hard refresh freezes the UI on huge catalogs.
        revalidateCatalogSource(sourceId);
    }
}

void CatalogController::normalizeCatalogSourceIds(QVector<CatalogEntry>& entries,
                                                  const QString& sourceId)
{
    for (CatalogEntry& entry : entries) {
        entry.sourceId = sourceId;
        entry.id = repairCatalogEntryId(entry.id);
    }
}

void CatalogController::storeCatalogForSource(const QString& sourceId, QVector<CatalogEntry> entries,
                                              bool prepareEntries)
{
    arachnel::logBreadcrumb(QStringLiteral("catalog.store"),
                            QStringLiteral("%1 n=%2").arg(sourceId).arg(entries.size()));
    normalizeCatalogSourceIds(entries, sourceId);
    if (prepareEntries) {
        for (CatalogEntry& entry : entries) {
            // prepareEntry (metadata) calls prepareCatalogEntry; otherwise prepare once here.
            if (m_hooks.prepareEntry)
                m_hooks.prepareEntry(entry);
            else
                prepareCatalogEntry(entry);
        }
    }
    m_catalogBySource.insert(sourceId, std::move(entries));
    logMemoryStage(QStringLiteral("catalog stored %1 entries~%2 MiB").arg(sourceId).arg(
        memoryStageLogEnabled() ? estimateCatalogBytes(m_catalogBySource.value(sourceId)) / (1024 * 1024) : 0));
    m_sourceLoadedAtMs.insert(sourceId, QDateTime::currentMSecsSinceEpoch());
    m_catalogCounts.insert(sourceId, m_catalogBySource.value(sourceId).size());
    m_catalogErrors.remove(sourceId);
    emit catalogCountsChanged();
    m_loadingSourceIds.remove(sourceId);
    if (m_activeSourceIds.contains(sourceId))
        rebuildMergedCatalog();
    else
        updateCatalogLoadingState();
}

void CatalogController::commitCatalogLoad(const QString& sourceId, QVector<CatalogEntry> entries)
{
    storeCatalogForSource(sourceId, std::move(entries));
}

void CatalogController::ensureActiveSourceCatalogs()
{
    QStringList enabledActiveIds;
    enabledActiveIds.reserve(m_activeSourceIds.size());
    for (const QString& sourceId : m_activeSourceIds) {
        const SourcePluginInfo* source = m_sources->pluginById(sourceId);
        if (source && source->enabled)
            enabledActiveIds.append(sourceId);
    }

    if (enabledActiveIds.isEmpty()) {
        if (m_catalog && m_catalog->count() > 0)
            rebuildMergedCatalog();
        return;
    }

    const bool multiSource = enabledActiveIds.size() > 1;
    for (const QString& sourceId : enabledActiveIds) {
        const bool inBySource = m_catalogBySource.contains(sourceId);
        const bool bySourceEmpty = inBySource && m_catalogBySource.value(sourceId).isEmpty();
        // Single-source catalogs evacuate into m_mergedCache and leave an empty
        // bySource row. That's loaded, not missing.
        if (!inBySource) {
            if (!multiSource && m_mergedCache && !m_mergedCache->isEmpty()
                && m_sourceLoadedAtMs.contains(sourceId))
                continue;
            rebuildMergedCatalog();
            return;
        }
        if (multiSource && bySourceEmpty) {
            rebuildMergedCatalog();
            return;
        }
    }
}

void CatalogController::rebuildMergedCatalog()
{
    if (m_activeSourceIds.isEmpty()) {
        ++m_mergeGeneration;
        m_installOffers.clear();
        m_entryIdToOfferGroup.clear();
        if (m_mergedCacheLock) {
            QWriteLocker locker(m_mergedCacheLock);
            m_mergedCache->clear();
        } else {
            m_mergedCache->clear();
        }
        m_catalog->clear();
        if (m_hooks.rebuildIdIndex)
            m_hooks.rebuildIdIndex();
        if (m_hooks.rebuildGenres)
            m_hooks.rebuildGenres();
        setCatalogStatus({});
        updateCatalogLoadingState();
        return;
    }

    QStringList enabledActiveIds;
    enabledActiveIds.reserve(m_activeSourceIds.size());
    for (const QString& sourceId : m_activeSourceIds) {
        const SourcePluginInfo* source = m_sources->pluginById(sourceId);
        if (source && source->enabled)
            enabledActiveIds.append(sourceId);
    }
    const bool multiSource = enabledActiveIds.size() > 1;

    // Kick loads for missing sources on the UI thread; heavy merge runs off-thread.
    // Empty bySource rows after a single-source evacuate must reload when multi-source.
    for (const QString& sourceId : enabledActiveIds) {
        const bool missing = !m_catalogBySource.contains(sourceId);
        const bool evacuated =
            multiSource && m_catalogBySource.contains(sourceId)
            && m_catalogBySource.value(sourceId).isEmpty();
        if (evacuated) {
            m_catalogBySource.remove(sourceId);
            m_sourceLoadedAtMs.remove(sourceId);
        }
        if ((missing || evacuated) && !m_loadingSourceIds.contains(sourceId))
            requestCatalogLoad(sourceId);
    }

    QStringList loadedSourceIds;
    loadedSourceIds.reserve(enabledActiveIds.size());
    for (const QString& sourceId : enabledActiveIds) {
        if (!m_catalogBySource.contains(sourceId))
            continue;
        if (m_catalogBySource.value(sourceId).isEmpty())
            continue;
        loadedSourceIds.append(sourceId);
    }

    if (loadedSourceIds.isEmpty())
        return;

    using MergeResult = CatalogMergeResult;

    const quint64 generation = ++m_mergeGeneration;
    const QStringList activeSourceIds = m_activeSourceIds;
    QHash<QString, QVector<CatalogEntry>> bySource;
    bySource.reserve(loadedSourceIds.size());
    for (const QString& sourceId : loadedSourceIds)
        bySource.insert(sourceId, m_catalogBySource.value(sourceId));

    QSet<QString> enabledIds(loadedSourceIds.begin(), loadedSourceIds.end());

    auto* watcher = new QFutureWatcher<MergeResult>(this);
    connect(watcher, &QFutureWatcher<MergeResult>::finished, this,
            [this, watcher, generation]() {
                MergeResult result = watcher->future().takeResult();
                watcher->deleteLater();
                applyMergedCatalogResult(generation, std::move(result.merged),
                                         std::move(result.installOffers),
                                         std::move(result.entryIdToOfferGroup));
            });
    watcher->setFuture(QtConcurrent::run(
        [bySource = std::move(bySource), activeSourceIds, enabledIds]() -> MergeResult {
            return mergeCatalogSources(bySource, activeSourceIds, enabledIds);
        }));
}

struct CatalogController::ActiveCatalogSources {
    int enabledCount = 0;
    QString firstEnabledId;
    bool waitingOnPeer = false;
};

void CatalogController::applyMergedCatalogResult(
    quint64 generation, QVector<CatalogEntry> merged,
    QHash<QString, QVector<CatalogEntry>> installOffers,
    QHash<QString, QString> entryIdToOfferGroup, bool preview)
{
    if (generation != m_mergeGeneration)
        return;
    if (!preview && m_previewActive) {
        m_previewActive = false;
        emit catalogPartialChanged();
    }

    m_installOffers = std::move(installOffers);
    m_entryIdToOfferGroup = std::move(entryIdToOfferGroup);
    replaceMergedCatalogCache(std::move(merged));
    const ActiveCatalogSources active = summarizeActiveCatalogSources();

    // Old visible indices point at the previous cache layout. Drop them before filtering
    // or waiting for another source so GridView can't bind to stale rows.
    if (m_catalog)
        m_catalog->setVisibleIndicesPresorted({});

    // Another enabled source is still downloading - don't push a partial catalog into
    // QML (freetp 2k then steamidra 100k reset was crashing GridView / Qt6QmlMeta).
    if (active.waitingOnPeer && !preview) {
        if (m_hooks.rebuildIdIndex)
            m_hooks.rebuildIdIndex();
        updateCatalogLoadingState();
        return;
    }

    refreshMergedCatalogView(active, preview);
    if (preview) {
        updateCatalogLoadingState();
        return;
    }

    updateMergedCatalogStatus(active);
    updateCatalogLoadingState();
    if (m_hooks.catalogReady)
        m_hooks.catalogReady();
}

void CatalogController::replaceMergedCatalogCache(QVector<CatalogEntry> merged)
{
    if (m_mergedCacheLock) {
        QWriteLocker locker(m_mergedCacheLock);
        *m_mergedCache = std::move(merged);
    } else {
        *m_mergedCache = std::move(merged);
    }

    if (m_hooks.cacheReplaced)
        m_hooks.cacheReplaced();
}

CatalogController::ActiveCatalogSources CatalogController::summarizeActiveCatalogSources() const
{
    ActiveCatalogSources active;
    for (const QString& sourceId : m_activeSourceIds) {
        const SourcePluginInfo* source = m_sources->pluginById(sourceId);
        if (!source || !source->enabled)
            continue;
        ++active.enabledCount;
        if (active.firstEnabledId.isEmpty())
            active.firstEnabledId = sourceId;
        if (m_loadingSourceIds.contains(sourceId))
            active.waitingOnPeer = true;
    }
    return active;
}

void CatalogController::refreshMergedCatalogView(const ActiveCatalogSources& active, bool preview)
{
    if (m_hooks.mergedEntriesReady)
        m_hooks.mergedEntriesReady(*m_mergedCache, m_activeSourceIds, m_activeQuery);

    if (!preview && active.enabledCount == 1 && !active.firstEnabledId.isEmpty()) {
        const auto it = m_catalogBySource.find(active.firstEnabledId);
        if (it != m_catalogBySource.end() && !it.value().isEmpty())
            it.value() = QVector<CatalogEntry>();
    }

    if (m_hooks.rebuildIdIndex)
        m_hooks.rebuildIdIndex();
    if (m_hooks.rebuildGenres)
        m_hooks.rebuildGenres();
    if (m_hooks.applyFilter)
        m_hooks.applyFilter(m_activeQuery);
    logMemoryStage(QStringLiteral("merged catalog applied"));
    if (m_hooks.warmCovers)
        m_hooks.warmCovers();
}

void CatalogController::updateMergedCatalogStatus(const ActiveCatalogSources& active)
{
    const int catalogTotal = m_mergedCache ? m_mergedCache->size() : (m_catalog ? m_catalog->count() : 0);
    if (active.enabledCount == 1) {
        const SourcePluginInfo* source = m_sources->pluginById(active.firstEnabledId);
        setCatalogStatus(QCoreApplication::translate("Core", "%1 · %2 games")
                             .arg(source ? source->name : active.firstEnabledId)
                             .arg(catalogTotal));
    } else {
        setCatalogStatus(QCoreApplication::translate("Core", "%1 sources · %2 games")
                             .arg(active.enabledCount)
                             .arg(catalogTotal));
    }
}

void CatalogController::applyCatalogPreview(const QString& sourceId, QVector<CatalogEntry> entries)
{
    // Only while the first load is still running and nothing is on screen yet, and only for a
    // single active source (a multi-source merge needs every source).
    if (entries.isEmpty() || !m_loadingSourceIds.contains(sourceId)
        || m_catalogBySource.contains(sourceId) || !m_mergedCache || !m_mergedCache->isEmpty()) {
        return;
    }
    int enabledActive = 0;
    for (const QString& id : m_activeSourceIds) {
        const SourcePluginInfo* source = m_sources->pluginById(id);
        if (source && source->enabled)
            ++enabledActive;
    }
    if (enabledActive != 1 || !m_activeSourceIds.contains(sourceId))
        return;

    normalizeCatalogSourceIds(entries, sourceId);
    m_previewActive = true;
    const quint64 generation = ++m_mergeGeneration;
    applyMergedCatalogResult(generation, std::move(entries), {}, {}, /*preview=*/true);
    emit catalogPartialChanged();
}

void CatalogController::dropCatalogPreview()
{
    if (!m_previewActive)
        return;
    m_previewActive = false;
    ++m_mergeGeneration;
    if (m_mergedCacheLock) {
        QWriteLocker locker(m_mergedCacheLock);
        m_mergedCache->clear();
    } else {
        m_mergedCache->clear();
    }
    m_catalog->clear();
    if (m_hooks.rebuildIdIndex)
        m_hooks.rebuildIdIndex();
    if (m_hooks.rebuildGenres)
        m_hooks.rebuildGenres();
    emit catalogPartialChanged();
}

QVariantList CatalogController::installOffersForEntry(const QString& entryId) const
{
    QVariantList out;
    const auto appendOffer = [&](const CatalogEntry& offer) {
        QVariantMap row;
        row.insert(QStringLiteral("entryId"), offer.id);
        row.insert(QStringLiteral("sourceId"), offer.sourceId);
        row.insert(QStringLiteral("sourceName"), m_sources->nameForId(offer.sourceId));
        row.insert(QStringLiteral("title"), offer.title);
        const QString uri = offer.magnetUris.value(0);
        row.insert(QStringLiteral("cacheHash"), TorBoxCacheService::magnetHash(uri));
        row.insert(QStringLiteral("directDownload"), QUrl(uri).scheme() == QStringLiteral("https")
            || QUrl(uri).scheme() == QStringLiteral("http"));
        row.insert(QStringLiteral("sizeBytes"), offer.sizeBytes);
        const QString sizeLabel =
            offer.sizeLabel.isEmpty() ? formatSizeLabelBytes(offer.sizeBytes) : offer.sizeLabel;
        row.insert(QStringLiteral("sizeLabel"), sizeLabel);
        out.append(row);
    };

    const QString groupKey = m_entryIdToOfferGroup.value(entryId);
    if (!groupKey.isEmpty()) {
        const QVector<CatalogEntry> offers = m_installOffers.value(groupKey);
        if (!offers.isEmpty()) {
            for (const CatalogEntry& offer : offers)
                appendOffer(offer);
            return out;
        }
    }

    // Single-offer: showcase row from merged cache.
    if (!m_mergedCache)
        return out;
    const auto findMerged = [&]() {
        for (const CatalogEntry& entry : *m_mergedCache) {
            if (entry.id == entryId) {
                appendOffer(entry);
                return;
            }
        }
    };
    if (m_mergedCacheLock) {
        QReadLocker locker(m_mergedCacheLock);
        findMerged();
    } else {
        findMerged();
    }
    return out;
}

std::optional<CatalogEntry> CatalogController::resolveInstallOffer(const QString& entryId,
                                                                   const QString& sourceId) const
{
    const QString groupKey = m_entryIdToOfferGroup.value(entryId);
    if (!groupKey.isEmpty()) {
        const QVector<CatalogEntry> offers = m_installOffers.value(groupKey);
        for (const CatalogEntry& offer : offers) {
            if (offer.sourceId == sourceId)
                return offer;
        }
        if (sourceId.isEmpty() && !offers.isEmpty())
            return offers.first();
    }

    if (!m_mergedCache)
        return std::nullopt;
    const auto findMerged = [&]() -> std::optional<CatalogEntry> {
        for (const CatalogEntry& entry : *m_mergedCache) {
            if (entry.id != entryId)
                continue;
            if (sourceId.isEmpty() || entry.sourceId == sourceId)
                return entry;
        }
        return std::nullopt;
    };
    if (m_mergedCacheLock) {
        QReadLocker locker(m_mergedCacheLock);
        return findMerged();
    }
    return findMerged();
}

const CatalogEntry* CatalogController::entryByIdDeep(const QString& entryId) const
{
    if (entryId.isEmpty())
        return nullptr;
    const QString resolved = repairCatalogEntryId(entryId);

    auto matchId = [&](const CatalogEntry& entry) {
        return entry.id == resolved || entry.id == entryId;
    };

    // Prefer install-offer snapshots: they keep FreeTP magnets/addons when steamidra is showcase.
    const QString groupKey = m_entryIdToOfferGroup.value(resolved);
    const QString groupKeyAlt =
        groupKey.isEmpty() && entryId != resolved ? m_entryIdToOfferGroup.value(entryId)
                                                  : QString();
    for (const QString& key : {groupKey, groupKeyAlt}) {
        if (key.isEmpty())
            continue;
        const auto offersIt = m_installOffers.constFind(key);
        if (offersIt == m_installOffers.cend())
            continue;
        for (const CatalogEntry& offer : offersIt.value()) {
            if (matchId(offer))
                return &offer;
        }
    }

    for (auto it = m_catalogBySource.cbegin(); it != m_catalogBySource.cend(); ++it) {
        for (const CatalogEntry& entry : it.value()) {
            if (matchId(entry))
                return &entry;
        }
    }
    return nullptr;
}

void CatalogController::requestCatalogLoad(const QString& sourceId)
{
    if (sourceId.isEmpty())
        return;
    if (m_catalogBySource.contains(sourceId)) {
        if (isSourceCacheFresh(sourceId))
            return;
        // Stale or polluted — drop and reload.
        m_catalogBySource.remove(sourceId);
        m_sourceLoadedAtMs.remove(sourceId);
    }
    if (m_loadingSourceIds.contains(sourceId)) {
        if (!m_catalogLoadQueue.contains(sourceId))
            m_catalogLoadQueue.append(sourceId);
        return;
    }

    m_loadingSourceIds.insert(sourceId);
    updateCatalogLoadingState();
    if (m_pluginHost && m_pluginHost->hasPlugin(sourceId)) {
        loadCatalogSourceNow(sourceId);
        return;
    }
    if (!m_catalogLoadQueue.contains(sourceId))
        m_catalogLoadQueue.append(sourceId);
    processCatalogLoadQueue();
}

void CatalogController::processCatalogLoadQueue()
{
    if (m_catalogHttpLoadActive)
        return;
    while (!m_catalogLoadQueue.isEmpty()) {
        const QString sourceId = m_catalogLoadQueue.takeFirst();
        if (isSourceCacheFresh(sourceId))
            continue;
        if (m_catalogBySource.contains(sourceId)) {
            m_catalogBySource.remove(sourceId);
            m_sourceLoadedAtMs.remove(sourceId);
        }
        if (m_loadingSourceIds.contains(sourceId) && m_pluginHost
            && m_pluginHost->hasPlugin(sourceId)) {
            return;
        }
        loadCatalogSourceNow(sourceId);
        return;
    }
    if (!m_catalogHttpLoadActive && !m_deferredRevalidations.isEmpty()) {
        const auto next = m_deferredRevalidations.begin();
        const QString sourceId = next.key();
        const QByteArray etag = next.value();
        m_deferredRevalidations.erase(next);
        revalidateCatalogSource(sourceId, etag);
    }
    updateCatalogLoadingState();
}

struct CatalogController::DiskCatalogLoad {
    QVector<CatalogEntry> entries;
    QByteArray payloadSha;
    QByteArray etag;
    qint64 savedAtMs = 0; // when the disk cache was last written (0 = unknown)
};

void CatalogController::loadCatalogSourceNow(const QString& sourceId)
{
    // Nothing on disk (first start): go straight to the network path. The disk worker below would
    // only report "nothing here" back to the UI thread, which may be busy loading QML.
    if (m_catalogBySource.contains(sourceId)
        || (!CatalogSnapshot::exists(sourceId)
            && !CatalogDiskCache::loadPayload(sourceId, nullptr, nullptr))) {
        loadCatalogSourceNowFromNetwork(sourceId);
        return;
    }

    loadCatalogSourceFromDisk(sourceId);
}

void CatalogController::loadCatalogSourceFromDisk(const QString& sourceId)
{
    // Fast path: read+parse disk cache on a worker (not the UI thread), then revalidate.
    auto* watcher = new QFutureWatcher<DiskCatalogLoad>(this);
    m_inFlightPluginCatalogWatchers.append(watcher);
    const auto prepare = m_hooks.prepareEntry;
    // Keys written by the catalog-source path end with the plugin version.
    const QByteArray expectedKeySuffix =
        m_pluginHost ? pluginCatalogSourceKeySuffix(*m_pluginHost, sourceId) : QByteArray();
    connect(watcher, &QFutureWatcher<DiskCatalogLoad>::finished, this,
            [this, watcher, sourceId]() {
                m_inFlightPluginCatalogWatchers.removeAll(watcher);
                DiskCatalogLoad loaded = watcher->future().takeResult();
                watcher->deleteLater();
                finishDiskCatalogLoad(sourceId, std::move(loaded));
            });
    watcher->setFuture(QtConcurrent::run([sourceId, prepare, expectedKeySuffix]() {
        return readDiskCatalog(sourceId, expectedKeySuffix, prepare);
    }));
}

CatalogController::DiskCatalogLoad CatalogController::readDiskCatalog(
    const QString& sourceId, const QByteArray& expectedKeySuffix,
    const std::function<void(CatalogEntry&)>& prepare)
{
    DiskCatalogLoad out;
    QByteArray etag;
    QVector<CatalogEntry> entries;

    // A key from another plugin build / loading path is still a correct snapshot of what
    // it was written for, so show it right away - but report it stale so the background
    // revalidation replaces it with the current plugin's output.
    const QByteArray earlyKey = CatalogDiskCache::storedPayloadKey(sourceId);
    const bool sourceKey = earlyKey.contains('|');
    const bool expectsSourceKey = !expectedKeySuffix.isEmpty();
    const bool keyFromOtherBuild = !earlyKey.isEmpty()
        && (sourceKey != expectsSourceKey || (sourceKey && !earlyKey.endsWith(expectedKeySuffix)));

    // Warm start: a snapshot written for exactly this payload skips reading, hashing and
    // parsing ~70 MB of JSON. Any mismatch falls through to the JSON path below.
    const QByteArray storedKey = CatalogDiskCache::storedPayloadKey(sourceId);
    if (!storedKey.isEmpty() && CatalogSnapshot::load(sourceId, storedKey, &entries)) {
        logMemoryStage(QStringLiteral("snapshot loaded %1 n=%2").arg(sourceId).arg(entries.size()));
        CatalogDiskCache::loadPayload(sourceId, nullptr, &etag, &out.savedAtMs);
        out.etag = etag;
        out.payloadSha = storedKey;
    } else {
        entries.clear();
        QByteArray payload;
        if (!CatalogDiskCache::loadPayload(sourceId, &payload, &etag, &out.savedAtMs)
            || payload.isEmpty())
            return out;
        out.etag = etag;
        out.payloadSha = CatalogDiskCache::payloadFingerprint(payload);
        if (out.payloadSha != storedKey)
            CatalogDiskCache::setStoredPayloadKey(sourceId, out.payloadSha);
        entries = parseDiskCatalogPayload(payload, sourceId);
        payload = QByteArray(); // release the raw feed before entries are post-processed
        // Snapshot the parser output (before the per-entry prepare below).
        if (!entries.isEmpty())
            CatalogSnapshot::save(sourceId, out.payloadSha, entries);
    }
    prepareCatalogRows(entries, sourceId, prepare);
    out.entries = std::move(entries);
    if (keyFromOtherBuild)
        out.savedAtMs = 0;
    return out;
}

void CatalogController::finishDiskCatalogLoad(const QString& sourceId, DiskCatalogLoad loaded)
{
    if (loaded.entries.isEmpty()) {
        // Fall through to plugin/network on the UI thread.
        loadCatalogSourceNowFromNetwork(sourceId);
        return;
    }

    if (!loaded.payloadSha.isEmpty())
        m_sourcePayloadSha.insert(sourceId, loaded.payloadSha);
    storeCatalogForSource(sourceId, std::move(loaded.entries), /*prepareEntries=*/false);

    // Show the disk cache immediately, then refresh it in the background if it is stale.
    const bool stale = loaded.savedAtMs <= 0
        || QDateTime::currentMSecsSinceEpoch() - loaded.savedAtMs >= kCatalogCacheTtlMs;
    if (stale && !m_loadingSourceIds.contains(sourceId))
        revalidateCatalogSource(sourceId, loaded.etag);
}

void CatalogController::loadCatalogSourceNowFromNetwork(const QString& sourceId)
{
    if (m_pluginHost) {
        if (m_pluginHost->hasPlugin(sourceId)) {
            auto* watcher = new QFutureWatcher<PluginCatalogLoad>(this);
            m_inFlightPluginCatalogWatchers.append(watcher);
            const auto prepare = m_hooks.prepareEntry;
            connect(watcher, &QFutureWatcher<PluginCatalogLoad>::finished, this,
                    [this, watcher, sourceId]() {
                        m_inFlightPluginCatalogWatchers.removeAll(watcher);
                        PluginCatalogLoad loaded = watcher->future().takeResult();
                        watcher->deleteLater();
                        if (!loaded.payloadSha.isEmpty()
                            && m_sourcePayloadSha.value(sourceId) == loaded.payloadSha
                            && !m_catalogBySource.value(sourceId).isEmpty()
                            && loaded.entries.isEmpty()) {
                            m_sourceLoadedAtMs.insert(sourceId,
                                                      QDateTime::currentMSecsSinceEpoch());
                            m_loadingSourceIds.remove(sourceId);
                            updateCatalogLoadingState();
                            processCatalogLoadQueue();
                            return;
                        }
                        if (!loaded.entries.isEmpty()) {
                            if (!loaded.payloadSha.isEmpty()
                                && m_sourcePayloadSha.value(sourceId) == loaded.payloadSha
                                && m_catalogBySource.contains(sourceId)) {
                                m_sourceLoadedAtMs.insert(sourceId,
                                                          QDateTime::currentMSecsSinceEpoch());
                                m_loadingSourceIds.remove(sourceId);
                                updateCatalogLoadingState();
                                processCatalogLoadQueue();
                                return;
                            }
                            if (!loaded.payloadSha.isEmpty())
                                m_sourcePayloadSha.insert(sourceId, loaded.payloadSha);
                            storeCatalogForSource(sourceId, std::move(loaded.entries),
                                                  /*prepareEntries=*/false);
                            return;
                        }
                        const QString url = m_sources->catalogUrlFor(sourceId);
                        if (!url.isEmpty()) {
                            m_catalogHttpLoadActive = true;
                            updateCatalogLoadingState();
                            QByteArray etag;
                            if (!m_catalogBySource.value(sourceId).isEmpty())
                                CatalogDiskCache::loadPayload(sourceId, nullptr, &etag);
                            m_loader->loadFeed(QUrl(url), sourceId, etag);
                            return;
                        }
                        m_loadingSourceIds.remove(sourceId);
                        dropCatalogPreview();
                        if (m_activeSourceIds.contains(sourceId)) {
                            emit noticeRequested(QCoreApplication::translate(
                                "Core", "Catalog empty or unavailable: %1")
                                                     .arg(m_sources->nameForId(sourceId)));
                        }
                        rebuildMergedCatalog();
                    });
            PluginHost* host = m_pluginHost;
            const QByteArray expectedSha = m_catalogBySource.value(sourceId).isEmpty()
                ? QByteArray() : m_sourcePayloadSha.value(sourceId);
            // Nothing cached and nothing on screen: show the first rows of the download early.
            PluginSourcePreview previewCb;
            if (!m_catalogBySource.contains(sourceId) && m_mergedCache && m_mergedCache->isEmpty()) {
                previewCb = [self = QPointer<CatalogController>(this), sourceId,
                             prepare](QVector<CatalogEntry> rows) {
                    prepareCatalogRows(rows, sourceId, prepare);
                    if (!self)
                        return;
                    QMetaObject::invokeMethod(
                        self.data(),
                        [self, sourceId, rows = std::move(rows)]() mutable {
                            if (self)
                                self->applyCatalogPreview(sourceId, std::move(rows));
                        },
                        Qt::QueuedConnection);
                };
            }
            watcher->setFuture(QtConcurrent::run([host, sourceId, prepare, expectedSha, previewCb]() {
                return loadPluginCatalogEntries(host, sourceId, expectedSha, prepare, previewCb);
            }));
            host->trackPluginWorker(sourceId, watcher->future());
            return;
        }
    }

    const QString url = m_sources->catalogUrlFor(sourceId);
    if (!url.isEmpty()) {
        m_catalogHttpLoadActive = true;
        updateCatalogLoadingState();
        QByteArray etag;
        if (!m_catalogBySource.value(sourceId).isEmpty())
            CatalogDiskCache::loadPayload(sourceId, nullptr, &etag);
        m_loader->loadFeed(QUrl(url), sourceId, etag);
        return;
    }
    m_loadingSourceIds.remove(sourceId);
    emit noticeRequested(QCoreApplication::translate("Core", "No catalog URL configured for source %1")
                             .arg(sourceId));
    rebuildMergedCatalog();
}

void CatalogController::revalidateCatalogSource(const QString& sourceId, const QByteArray& etag)
{
    if (m_pluginHost && m_pluginHost->hasPlugin(sourceId)) {
        auto* watcher = new QFutureWatcher<PluginCatalogLoad>(this);
        m_inFlightPluginCatalogWatchers.append(watcher);
        const auto prepare = m_hooks.prepareEntry;
        const QByteArray expectedSha = m_sourcePayloadSha.value(sourceId);
        connect(watcher, &QFutureWatcher<PluginCatalogLoad>::finished, this,
                [this, watcher, sourceId]() {
                    m_inFlightPluginCatalogWatchers.removeAll(watcher);
                    PluginCatalogLoad loaded = watcher->future().takeResult();
                    watcher->deleteLater();
                    if (!loaded.payloadSha.isEmpty()
                        && m_sourcePayloadSha.value(sourceId) == loaded.payloadSha
                        && loaded.entries.isEmpty()) {
                        m_sourceLoadedAtMs.insert(sourceId, QDateTime::currentMSecsSinceEpoch());
                        return;
                    }
                    if (loaded.entries.isEmpty())
                        return;
                    if (!loaded.payloadSha.isEmpty()
                        && m_sourcePayloadSha.value(sourceId) == loaded.payloadSha) {
                        m_sourceLoadedAtMs.insert(sourceId, QDateTime::currentMSecsSinceEpoch());
                        return;
                    }
                    if (!loaded.payloadSha.isEmpty())
                        m_sourcePayloadSha.insert(sourceId, loaded.payloadSha);
                    storeCatalogForSource(sourceId, std::move(loaded.entries),
                                          /*prepareEntries=*/false);
                });
        PluginHost* host = m_pluginHost;
        watcher->setFuture(QtConcurrent::run([host, sourceId, prepare, expectedSha]() {
                return loadPluginCatalogEntries(host, sourceId, expectedSha, prepare);
            }));
        host->trackPluginWorker(sourceId, watcher->future());
        return;
    }

    const QString url = m_sources->catalogUrlFor(sourceId);
    if (url.isEmpty())
        return;
    // One feed loader serves every HTTP source, and loadFeed() cancels the request in
    // flight without reporting it: another source's cold load would stay "loading"
    // forever. Wait for it to finish.
    if (m_catalogHttpLoadActive) {
        m_deferredRevalidations.insert(sourceId, etag);
        return;
    }
    // Keep chrome idle when we already showed disk cache; only block UI on cold load.
    if (!m_catalogBySource.contains(sourceId)) {
        m_catalogHttpLoadActive = true;
        m_loadingSourceIds.insert(sourceId);
        updateCatalogLoadingState();
    }
    m_loader->loadFeed(QUrl(url), sourceId, etag);
}

void CatalogController::updateCatalogLoadingState()
{
    emit catalogLoadingChanged(catalogLoading());
    if (m_previewActive)
        emit catalogPartialChanged();
}

void CatalogController::setCatalogStatus(const QString& status)
{
    if (m_catalogStatus == status)
        return;
    m_catalogStatus = status;
    emit catalogStatusChanged(status);
}

void CatalogController::refreshCatalog(const QString& sourceId)
{
    m_catalogBySource.remove(sourceId);
    m_sourceLoadedAtMs.remove(sourceId);
    m_sourcePayloadSha.remove(sourceId);
    m_catalogCounts.remove(sourceId);
    m_catalogErrors.remove(sourceId);
    CatalogDiskCache::remove(sourceId);
    CatalogSnapshot::remove(sourceId);
    emit catalogCountsChanged();
    m_loadingSourceIds.remove(sourceId);
    m_catalogLoadQueue.removeAll(sourceId);
    if (m_pluginHost) {
        if (ISourcePlugin* plugin = m_pluginHost->plugin(sourceId))
            plugin->resetCatalogCache();
    }
    if (m_activeSourceIds.contains(sourceId))
        requestCatalogLoad(sourceId);
}

void CatalogController::refreshSelectedCatalogs()
{
    for (const QString& id : m_activeSourceIds)
        refreshCatalog(id);
}

void CatalogController::selectAllEnabledSources()
{
    QStringList enabled;
    for (const SourcePluginInfo& source : m_sources->plugins()) {
        if (source.enabled)
            enabled.append(source.id);
    }
    if (enabled.size() == m_activeSourceIds.size()) {
        const QSet<QString> next(enabled.begin(), enabled.end());
        const QSet<QString> cur(m_activeSourceIds.begin(), m_activeSourceIds.end());
        if (next == cur)
            return;
    }
    m_activeSourceIds = enabled;
    emit activeCatalogSourcesChanged();
    rebuildMergedCatalog();
}

void CatalogController::setActiveCatalogSource(const QString& sourceId)
{
    // Unified catalog mode: selecting a single source still keeps all enabled sources active.
    Q_UNUSED(sourceId);
    selectAllEnabledSources();
}

void CatalogController::toggleCatalogSource(const QString& sourceId)
{
    Q_UNUSED(sourceId);
    selectAllEnabledSources();
}

void CatalogController::applyCatalogSearch(const QString& query)
{
    m_activeQuery = query;
    if (m_hooks.applyFilter)
        m_hooks.applyFilter(query);
}

void CatalogController::pruneDisabledCatalogSources()
{
    selectAllEnabledSources();
}

void CatalogController::selectCatalogSource(const QString& id, const QString& query)
{
    Q_UNUSED(id);
    m_activeQuery = query;
    selectAllEnabledSources();
    if (!query.isEmpty())
        applyCatalogSearch(query);
}

void CatalogController::clearCatalogView()
{
    m_activeSourceIds.clear();
    m_activeQuery.clear();
    {
        if (m_mergedCacheLock) {
            QWriteLocker locker(m_mergedCacheLock);
            m_mergedCache->clear();
        } else {
            m_mergedCache->clear();
        }
    }
    m_catalog->clear();
    m_installOffers.clear();
    m_entryIdToOfferGroup.clear();
    emit activeCatalogSourcesChanged();
    setCatalogStatus({});
    updateCatalogLoadingState();
}

void CatalogController::invalidateSourceCatalog(const QString& id)
{
    m_catalogBySource.remove(id);
    m_sourceLoadedAtMs.remove(id);
    m_sourcePayloadSha.remove(id);
    m_catalogCounts.remove(id);
    m_catalogErrors.remove(id);
    emit catalogCountsChanged();
    if (m_activeSourceIds.contains(id))
        rebuildMergedCatalog();
}

void CatalogController::prefetchCatalogCounts()
{
    m_catalogPrefetchQueue.clear();
    for (const SourcePluginInfo& source : m_sources->plugins()) {
        if (!source.enabled || m_catalogBySource.contains(source.id)
            || m_loadingSourceIds.contains(source.id))
            continue;
        m_catalogPrefetchQueue.append(m_pluginHost && m_pluginHost->hasPlugin(source.id)
                                          ? source.id
                                          : QStringLiteral("url:%1").arg(source.id));
    }
    startNextCatalogPrefetch();
}

void CatalogController::prefetchPluginCatalogCount(const QString& sourceId)
{
    // The count prefetch used to sync and fully parse the plugin catalog (~70 MB) just to learn
    // how many games it has, racing the real load. When a disk cache exists, the real load sets
    // the count shortly anyway.
    if (!m_pluginHost || !m_pluginHost->hasPlugin(sourceId) || m_catalogBySource.contains(sourceId)
        || m_loadingSourceIds.contains(sourceId)
        || !CatalogDiskCache::storedPayloadKey(sourceId).isEmpty()
        // The real load of a catalog-source plugin sets the count itself; a prefetch would run
        // the plugin's own download+parse a second time.
        || (pluginCatalogSourceEnabled() && m_pluginHost->pluginHasCatalogSource(sourceId))) {
        startNextCatalogPrefetch();
        return;
    }
    auto* watcher = new QFutureWatcher<QVector<CatalogEntry>>(this);
    m_inFlightPluginCatalogWatchers.append(watcher);
    connect(watcher, &QFutureWatcher<QVector<CatalogEntry>>::finished, this,
            [this, watcher, sourceId]() {
                m_inFlightPluginCatalogWatchers.removeAll(watcher);
                const QVector<CatalogEntry> entries = watcher->result();
                watcher->deleteLater();
                if (!entries.isEmpty() && !m_catalogBySource.contains(sourceId)) {
                    m_catalogBySource.insert(sourceId, entries);
                    m_sourceLoadedAtMs.insert(sourceId, QDateTime::currentMSecsSinceEpoch());
                    m_catalogCounts.insert(sourceId, entries.size());
                    emit catalogCountsChanged();
                }
                startNextCatalogPrefetch();
            });
    PluginHost* host = m_pluginHost;
    watcher->setFuture(QtConcurrent::run([host, sourceId]() {
        return host->loadPluginCatalog(sourceId);
    }));
    host->trackPluginWorker(sourceId, watcher->future());
}

void CatalogController::startNextCatalogPrefetch()
{
    if (m_catalogPrefetchQueue.isEmpty())
        return;
    const QString item = m_catalogPrefetchQueue.takeFirst();
    if (!item.startsWith(QStringLiteral("url:"))) {
        prefetchPluginCatalogCount(item);
        return;
    }
    const QString sourceId = item.mid(4);
    const QString url = m_sources->catalogUrlFor(sourceId);
    if (url.isEmpty()) {
        startNextCatalogPrefetch();
        return;
    }
    m_catalogCounts.insert(sourceId, -1);
    m_catalogErrors.remove(sourceId);
    emit catalogCountsChanged();
    m_probeLoader->loadFeed(QUrl(url), QStringLiteral("count:%1").arg(sourceId));
}

void CatalogController::waitForInFlightPluginCatalogLoads()
{
    m_catalogPrefetchQueue.clear();

    // List holds QFutureWatcher<PluginCatalogLoad|DiskCatalogLoad|QVector<...>>.
    // Waiting only on QVector skipped real plugin loads (unload race, #29).
    const QList<QObject*> watchers = m_inFlightPluginCatalogWatchers + m_drainingPluginCatalogWatchers;
    m_drainingPluginCatalogWatchers.clear();
    m_inFlightPluginCatalogWatchers.clear();
    for (QObject* obj : watchers) {
        auto* base = dynamic_cast<QFutureWatcherBase*>(obj);
        if (!base)
            continue;
        QObject::disconnect(obj, nullptr, this, nullptr);
        base->waitForFinished();
        obj->deleteLater();
    }

    if (!m_loadingSourceIds.isEmpty()) {
        m_loadingSourceIds.clear();
        m_catalogHttpLoadActive = false;
        updateCatalogLoadingState();
    }
}

void CatalogController::detachInFlightPluginCatalogLoads()
{
    m_catalogPrefetchQueue.clear();
    const QList<QObject*> watchers = m_inFlightPluginCatalogWatchers;
    m_inFlightPluginCatalogWatchers.clear();
    for (QObject* obj : watchers) {
        QObject::disconnect(obj, nullptr, this, nullptr);
        m_drainingPluginCatalogWatchers.append(obj);
    }
    if (!m_loadingSourceIds.isEmpty()) {
        m_loadingSourceIds.clear();
        m_catalogHttpLoadActive = false;
        updateCatalogLoadingState();
    }
}

bool CatalogController::hasDrainingPluginCatalogLoads()
{
    bool running = false;
    for (auto it = m_drainingPluginCatalogWatchers.begin();
         it != m_drainingPluginCatalogWatchers.end();) {
        auto* base = dynamic_cast<QFutureWatcherBase*>(*it);
        if (!base || base->isFinished()) {
            (*it)->deleteLater();
            it = m_drainingPluginCatalogWatchers.erase(it);
            continue;
        }
        running = true;
        ++it;
    }
    return running;
}

bool CatalogController::hasInFlightPluginCatalogLoads() const
{
    return !m_inFlightPluginCatalogWatchers.isEmpty();
}

} // namespace arachnel::core
