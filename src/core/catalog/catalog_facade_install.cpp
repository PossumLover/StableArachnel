#include "core_controller_impl.h"

#include <QDeadlineTimer>

#include <algorithm>
#include <memory>

#include "file_utils.h"

#include <QDebug>
#include <QFile>
#include <QFuture>
#include <QJsonDocument>
#include <QJsonObject>
#include <QScopedValueRollback>
#include <QStandardPaths>
#include <QWriteLocker>
#include <QtConcurrent>

namespace arachnel::core {

namespace {

QStringList variantListToStringList(const QVariantList& values)
{
    QStringList result;
    result.reserve(values.size());
    for (const QVariant& value : values) {
        const QString text = value.toString().trimmed();
        if (!text.isEmpty())
            result.append(text);
    }
    return result;
}

bool cachedAddonsReady(CatalogEntry& entry)
{
    // Other sources already hold the JSON-parsed row. plugin->entryById would pass a
    // CatalogEntry across the DLL and crash on a layout mismatch (FreeTP, issue #29).
    if (entry.sourceId != QStringLiteral("steamidra"))
        return true;
    // Drops Online-Fix zip/magnet rows so they never reach the picker.
    const auto selectable = selectableCatalogAddons(entry);
    if (selectable.size() != entry.addons.size())
        entry.addons = selectable;
    // Placeholder titles ("DLC 123") mean the relay has not filled /dlcs yet.
    return !entry.addons.isEmpty() && std::none_of(entry.addons.cbegin(), entry.addons.cend(),
        [](const CatalogComponent& addon) {
            return addon.title.isEmpty() || addon.title == QStringLiteral("DLC %1").arg(addon.id.mid(6));
        });
}

} // namespace

void CoreController::openExternalUrl(const QString& url)
{
    const QUrl parsed(url.trimmed());
    if (parsed.isValid())
        QDesktopServices::openUrl(parsed);
}

QString CoreController::applicationDataPath() const
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
}

bool CoreController::clearApplicationData()
{
    if (m_applicationDataCleared)
        return true;

    if (m_libraryFacade->runtimeSetupInProgress()) {
        m_libraryFacade->cancelRuntimeSetup();
        showNotice(tr("Runtime setup is stopping. Clear application data once it has stopped."));
        return false;
    }
    const QString dataDir = applicationDataPath();
    if (dataDir.isEmpty()
        || !dataDir.contains(QStringLiteral("Arachnel"), Qt::CaseInsensitive)) {
        showNotice(QCoreApplication::translate("Core", "Could not resolve application data folder"));
        return false;
    }

    if (m_quitRequested || m_prepareShutdownDone)
        return false;
    if (m_pluginCallsBlocked) {
        showNotice(tr("Wait for the plugin operation to finish before clearing application data."));
        return false;
    }
    m_pluginCallsBlocked = true;
    return finishClearApplicationData();
}

bool CoreController::finishClearApplicationData()
{
    if (m_quitRequested || m_prepareShutdownDone)
        return false;
    if (hasInFlightCatalogAddonEnrich()) {
        QTimer::singleShot(50, this, [this]() { finishClearApplicationData(); });
        return true;
    }
    if (m_libraryFacade->runtimeSetupInProgress()) {
        m_libraryFacade->cancelRuntimeSetup();
        m_pluginCallsBlocked = false;
        showNotice(tr("Runtime setup is stopping. Clear application data once it has stopped."));
        return false;
    }
    const QString dataDir = applicationDataPath();

    // Stop I/O without rewriting jobs/settings into AppData.
    if (m_launchController)
        m_launchController->stopRunningGame();

    if (m_catalogValidateLoader)
        m_catalogValidateLoader->cancelActive();
    if (m_jobOrchestrator)
        m_jobOrchestrator->shutdownDownloads();
    if (m_httpSession)
        m_httpSession->shutdown();
    if (m_torrentSession)
        m_torrentSession->shutdown();
    if (m_pluginHost)
        m_pluginHost->shutdownPlugins();

    QSettings appearanceSettings;
    appearanceSettings.clear();
    appearanceSettings.sync();

    if (QDir(dataDir).exists() && !QDir(dataDir).removeRecursively()) {
        m_pluginCallsBlocked = false;
        showNotice(QCoreApplication::translate("Core", "Failed to delete application data"));
        return false;
    }

    // Seed a minimal settings file so the next launch shows first-run onboarding.
    if (!QDir().mkpath(dataDir)) {
        m_pluginCallsBlocked = false;
        showNotice(QCoreApplication::translate("Core", "Failed to reset application data"));
        return false;
    }
    QFile settingsFile(dataDir + QStringLiteral("/settings.json"));
    if (settingsFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        QJsonObject obj;
        obj.insert(QStringLiteral("onboardingCompleted"), false);
        settingsFile.write(QJsonDocument(obj).toJson(QJsonDocument::Compact));
        settingsFile.close();
    }

    m_applicationDataCleared = true;
    showNotice(QCoreApplication::translate(
        "Core", "Application data deleted. Sprout will quit now."));
    QTimer::singleShot(400, qApp, []() { QCoreApplication::quit(); });
    return true;
}

QVariantList CoreController::installOffersForEntry(const QString& entryId) const
{
    if (!m_catalogController)
        return {};
    return m_catalogController->installOffersForEntry(entryId);
}

void CoreController::checkTorboxCache(const QString& entryId)
{
    if (!m_torboxCache)
        return;
    QStringList hashes;
    for (const auto& offer : installOffersForEntry(entryId))
        hashes.append(offer.toMap().value(QStringLiteral("cacheHash")).toString());
    m_torboxCache->check(hashes);
}

QString CoreController::torboxCacheStatus(const QString& hash) const
{
    return m_torboxCache ? m_torboxCache->status(hash) : QString();
}

void CoreController::installCatalogEntryFromSource(const QString& entryId, const QString& sourceId,
                                                   const QString& libraryId,
                                                   const QVariantList& addonIdsVariant,
                                                   const QString& installMode)
{
    if (!m_catalogController) {
        installCatalogEntry(entryId, libraryId, addonIdsVariant, installMode);
        return;
    }
    const auto offer = m_catalogController->resolveInstallOffer(entryId, sourceId);
    if (!offer) {
        showNotice(QCoreApplication::translate("Core", "Catalog entry not found: %1").arg(entryId));
        return;
    }
    installResolvedCatalogEntry(*offer, libraryId, addonIdsVariant, installMode);
}

void CoreController::installCatalogEntry(const QString& entryId, const QString& libraryId,
                                         const QVariantList& addonIdsVariant,
                                         const QString& installMode)
{
    if (!ensureProtonReady())
        return;

    const std::optional<CatalogEntry> entryOpt = resolveCatalogEntry(entryId);
    if (!entryOpt) {
        if (const LibraryGame* game = m_libraryStore.gameById(entryId)) {
            if (!game->sourceId.isEmpty())
                if (m_catalogController)
                    m_catalogController->requestCatalogLoad(game->sourceId);
        }
        showNotice(QCoreApplication::translate("Core", "Catalog entry not found: %1").arg(entryId));
        return;
    }

    installResolvedCatalogEntry(*entryOpt, libraryId, addonIdsVariant, installMode);
}

QString CoreController::installResolvedCatalogEntry(const CatalogEntry& entryIn,
                                                    const QString& libraryId,
                                                    const QVariantList& addonIdsVariant,
                                                    const QString& installMode)
{
    if (!ensureProtonReady())
        return {};

    const QString entryId = entryIn.id;
    const bool owned = m_pluginHost && m_pluginHost->pluginOwnsDownload(entryIn.sourceId);
    if (entryIn.magnetUris.isEmpty() && (!owned || entryIn.steamAppId.isEmpty())) {
        showNotice(owned ? QCoreApplication::translate("Core", "No Steam App ID for %1").arg(entryIn.title)
                         : QCoreApplication::translate("Core", "No download link for %1").arg(entryIn.title));
        return {};
    }
    const QStringList addonIds = variantListToStringList(addonIdsVariant);
    const QString libId = libraryId.isEmpty() ? m_settings.defaultLibraryId() : libraryId;
    const CatalogEntry* live = nullptr;
    if (owned) {
        ensureCatalogAddons(entryId);
        live = findCatalogEntry(entryId);
    }
    const CatalogEntry& entry = live ? *live : entryIn;
    ISourcePlugin* plugin = owned ? m_pluginHost->plugin(entry.sourceId) : nullptr;
    if (owned && !plugin) {
        showNotice(QCoreApplication::translate("Core", "Plugin not loaded: %1").arg(entry.sourceId));
        return {};
    }
    const bool isUpdate = owned && installMode.compare(QStringLiteral("update"), Qt::CaseInsensitive) == 0;
    const QString jobId = owned ? startOwnedCatalogJob(entry, libId, isUpdate)
                                : m_jobOrchestrator->startCatalogDownload(entry, JobKind::Download, libId);
    if (jobId.isEmpty()) {
        if (!owned)
            showNotice(QCoreApplication::translate("Core", "Could not start download for %1").arg(entry.title));
        return {};
    }
    ensureLibraryPlaceholder(entry, libId, addonIds);
    pruneUnselectedAddonJobs(entryId, addonIds);
    // Record the selection even when empty so commit does not invent "all DLC".
    beginInstallSession(entryId, jobId, entry.sourceId, addonIds);
    startSelectedAddonDownloads(entry, addonIds, owned);
    if (owned)
        launchOwnedCatalogDownload(plugin, entry, libId, jobId, addonIds, installMode, isUpdate);
    return jobId;
}

void CoreController::startSelectedAddonDownloads(const CatalogEntry& entry, const QStringList& addonIds,
                                                bool owned)
{
    for (const QString& addonId : addonIds) {
        const CatalogComponent* addon = findCatalogAddon(entry, addonId);
        // Steam DLC rides inside an owned download.
        if (addon && (!owned || addonHasOwnDownload(*addon)))
            m_jobOrchestrator->startAddonDownload(entry, *addon);
    }
}

QString CoreController::startOwnedCatalogJob(const CatalogEntry& entry, const QString& libId, bool isUpdate)
{
    // startPluginOwnedDownload() hands back the running job for this game; going on
    // would start a second plugin worker writing into the same folder.
    for (const JobEntry& job : m_jobStore.jobs()) {
        if (job.entryId == entry.id && isJobInProgress(job.status)) {
            showNotice(QCoreApplication::translate("Core", "%1 is already downloading")
                           .arg(entry.title));
            return {};
        }
    }
    const JobKind kind = isUpdate ? JobKind::Update : JobKind::Download;
    const QString jobId = m_jobOrchestrator->startPluginOwnedDownload(entry, kind, libId);
    if (jobId.isEmpty())
        showNotice(isUpdate ? QCoreApplication::translate("Core", "Could not start update for %1").arg(entry.title)
                            : QCoreApplication::translate("Core", "Could not start download for %1").arg(entry.title));
    return jobId;
}

void CoreController::launchOwnedCatalogDownload(ISourcePlugin* plugin, const CatalogEntry& entry,
    const QString& libId, const QString& jobId, const QStringList& addonIds, const QString& installMode,
    bool isUpdate)
{
    const LibraryGame* existing = m_libraryStore.gameById(entry.id);
    InstallContext ctx;
    ctx.jobId = jobId;
    ctx.entryId = entry.id;
    ctx.sourceId = entry.sourceId;
    ctx.title = entry.title;
    ctx.targetPath =
        existing && !existing->installPath.isEmpty() && QDir(existing->installPath).exists()
            ? existing->installPath
            : m_settings.gameDirFor(libId, entry.id);
    ctx.downloadsPath = m_settings.resolvedDownloadsRoot(libId);
    ctx.downloadPath =
        ctx.downloadsPath + QLatin1Char('/')
        + (isUpdate ? QStringLiteral("update/") : QStringLiteral("install/")) + entry.id;
    ctx.magnetUri = entry.steamAppId;
    ctx.uploadDate = entry.uploadDate;
    ctx.version = entry.version;
    ctx.steamAppId = entry.steamAppId;
    ctx.installKind = entry.installKind;
    ctx.installMode = isUpdate ? QStringLiteral("update") : installMode;
    ctx.selectedAddonIds = ownedDownloadAddonIds(entry, existing, addonIds, isUpdate);
    m_jobOrchestrator->setJobAddonIds(jobId, ctx.selectedAddonIds);
    qInfo().noquote() << "[owns-download]" << entry.id
                      << "mode" << ctx.installMode
                      << "forceUpdate" << isUpdate
                      << "addons" << (ctx.selectedAddonIds.isEmpty()
                                          ? QStringLiteral("(none)")
                                          : ctx.selectedAddonIds.join(QLatin1Char(',')))
                      << "target" << ctx.targetPath;

    runOwnedDownload(plugin, ctx, QCoreApplication::translate("Core", "Install failed"));
}

bool CoreController::needsInstallLocationChoice() const
{
    return m_settings.storageLibraries()->count() > 1;
}

void CoreController::installCatalogAddon(const QString& entryId, const QString& addonId)
{
    const CatalogEntry* entry = findCatalogEntry(entryId);
    if (!entry) {
        showNotice(QCoreApplication::translate("Core", "Game not found: %1").arg(entryId));
        return;
    }

    const CatalogComponent* addon = findCatalogAddon(*entry, addonId);
    if (!addon) {
        showNotice(QCoreApplication::translate("Core", "Add-on not found"));
        return;
    }

    const QString jobId = m_jobOrchestrator->startAddonDownload(*entry, *addon);
    if (jobId.isEmpty()) {
        showNotice(QCoreApplication::translate("Core", "Could not start add-on download"));
        return;
    }
}

void CoreController::updateCatalogEntry(const QString& entryId)
{
    const CatalogEntry* entry = findCatalogEntry(entryId);
    if (!entry) {
        showNotice(QCoreApplication::translate("Core", "Entry not found: %1").arg(entryId));
        return;
    }

    const LibraryGame* game = m_libraryStore.gameById(entryId);
    const QString libId = game && !game->libraryId.isEmpty() ? game->libraryId
                                                            : m_settings.defaultLibraryId();

    if (m_pluginHost && m_pluginHost->pluginOwnsDownload(entry->sourceId)) {
        // The DLC fallback in installCatalogEntry() can only use DLC the catalog knows
        // about, and for a game installed from a repack that list is often still empty -
        // the plugin fetches it on demand. Ask for it before updating, so the fallback
        // has something to work with rather than silently updating the base game alone.
        if (!ensureCatalogAddons(entryId)) {
            // Disconnect only this update's handler: disconnecting every handler on the
            // signal dropped other games' updates that were waiting for their DLC lists.
            auto connection = std::make_shared<QMetaObject::Connection>();
            *connection = connect(this, &CoreController::catalogAddonsReady, this,
                                  [this, entryId, libId, connection](const QString& readyId) {
                                      if (readyId != entryId)
                                          return;
                                      disconnect(*connection);
                                      // The DLC warning was decided before this list existed.
                                      // If it now finds unavailable DLC, stop: pressing Update
                                      // again shows the warning, and auto-update skips it.
                                      if (catalogUpdateHasDlcRisk(entryId)) {
                                          const LibraryGame* g = m_libraryStore.gameById(entryId);
                                          showNotice(QCoreApplication::translate(
                                                         "Core",
                                                         "Update for %1 paused: some of its DLC is "
                                                         "not available from the source yet")
                                                         .arg(g ? g->title : entryId));
                                          return;
                                      }
                                      startOwnedUpdate(entryId, libId);
                                  });
            return;
        }
        startOwnedUpdate(entryId, libId);
        return;
    }

    const QString jobId = m_jobOrchestrator->startCatalogDownload(*entry, JobKind::Update, libId);
    if (jobId.isEmpty()) {
        showNotice(QCoreApplication::translate("Core", "Could not start update for %1").arg(entry->title));
        return;
    }
}

/**
 * DLC an owns_download job carries: the ones asked for, else the ones installed.
 *
 * An update that carries no DLC leaves any the repack bundled at their old build
 * while the base game moves on, and the game then fails its own integrity check:
 * Cities: Skylines II quit with "Data is corrupted in UrbanPromenades database"
 * because that folder was still four weeks older than everything around it.
 * Arachnel only knows about DLC it installed itself, and a repack's DLC never
 * went through it - components and the marker's selectedDlc are both empty - so
 * on an update fall back to every DLC the catalog knows for this game.
 *
 * A resumed update goes through here too, so a restart mid-update does not finish
 * the base depot alone and leave the DLC depots at the old build.
 */
QStringList CoreController::ownedDownloadAddonIds(const CatalogEntry& entry,
                                                  const LibraryGame* existing,
                                                  const QStringList& requested, bool isUpdate)
{
    QStringList ids = requested;
    if (ids.isEmpty() && existing)
        ids = installedAddonIds(*existing);
    if (isUpdate && ids.isEmpty()) {
        for (const auto& addon : entry.addons)
            ids.append(addon.id);
        if (!ids.isEmpty()) {
            qInfo().noquote() << "[owns-download]" << entry.id << "update carrying"
                              << ids.size() << "catalog DLC the install does not track";
        }
    }
    return ids;
}

void CoreController::startOwnedUpdate(const QString& entryId, const QString& libraryId)
{
    QVariantList addonIds;
    if (const LibraryGame* game = m_libraryStore.gameById(entryId)) {
        for (const QString& id : installedAddonIds(*game))
            addonIds.append(id);
    }
    installCatalogEntry(entryId, libraryId, addonIds, QStringLiteral("update"));
}

bool CoreController::ensureCatalogAddons(const QString& entryId)
{
    if (entryId.isEmpty() || !m_pluginHost) {
        emit catalogAddonsReady(entryId);
        return true;
    }

    const QString resolved = repairCatalogEntryId(entryId);
    const auto cacheIt = m_catalogIdToCacheIndex.constFind(resolved);
    if (cacheIt == m_catalogIdToCacheIndex.cend()) {
        // FreeTP (and other non-showcase) rows are not in the merged index. Their addons
        // already live on the offer / bySource snapshot - nothing async to fetch.
        emit catalogAddonsReady(resolved);
        return true;
    }
    const int idx = cacheIt.value();

    QString sourceId;
    bool ready;
    {
        QWriteLocker locker(&m_catalogCacheLock);
        if (idx < 0 || idx >= m_catalogCache.size()) {
            emit catalogAddonsReady(resolved);
            return true;
        }
        CatalogEntry& entry = m_catalogCache[idx];
        sourceId = entry.sourceId;
        ready = cachedAddonsReady(entry);
    }
    // A finished lookup is the answer even when the list still looks incomplete;
    // asking again would never settle.
    if (ready || m_catalogAddonsLookedUp.contains(resolved) || m_pluginCallsBlocked) {
        emit catalogAddonsReady(resolved);
        return true;
    }
    if (m_catalogAddonEnrichInFlight.contains(resolved))
        return false;

    if (!m_pluginHost->pluginCatalogEntryLayoutTrusted(sourceId) || !m_pluginHost->plugin(sourceId)) {
        emit catalogAddonsReady(resolved);
        return true;
    }

    fetchCatalogAddons(sourceId, resolved);
    return false;
}

void CoreController::fetchCatalogAddons(const QString& sourceId, const QString& resolved)
{
    m_catalogAddonEnrichInFlight.insert(resolved);
    // Resolve the source by ID so cache rebuilds cannot invalidate the worker's lookup.
    m_catalogAddonEnrichFutures.removeIf([](const QFuture<void>& future) {
        return future.isFinished();
    });
    QFuture<void> future = QtConcurrent::run([this, sourceId, resolved]() {
        QVector<CatalogComponent> addons;
        bool hasWorkshop = false;
        if (ISourcePlugin* plugin = m_pluginHost ? m_pluginHost->plugin(sourceId) : nullptr) {
            if (m_pluginHost->pluginCatalogEntryLayoutTrusted(sourceId)) {
                if (const auto enriched = plugin->entryById(resolved)) {
                    addons = enriched->addons;
                    hasWorkshop = enriched->hasWorkshop;
                }
            }
        }

        QMetaObject::invokeMethod(
            this,
            [this, resolved, addons, hasWorkshop]() {
                // A listener can process events before returning to this callback.
                const QScopedValueRollback<bool> callbackActive(m_catalogAddonEnrichCallbackActive,
                                                                 true);
                m_catalogAddonEnrichInFlight.remove(resolved);
                m_catalogAddonsLookedUp.insert(resolved);
                {
                    QWriteLocker locker(&m_catalogCacheLock);
                    const int idx = m_catalogIdToCacheIndex.value(resolved, -1);
                    if (idx >= 0 && idx < m_catalogCache.size() && m_catalogCache.at(idx).id == resolved) {
                        auto& entry = m_catalogCache[idx];
                        entry.addons = addons;
                        entry.hasWorkshop = hasWorkshop;
                        const auto count = std::count_if(addons.cbegin(), addons.cend(), [](const auto& addon) {
                            return isSteamStoreDlcId(addon.id);
                        });
                        if (count > 0)
                            entry.dlcCount = count;
                    }
                }
                m_catalog.notifyEntryChanged(resolved);
                emit catalogAddonsReady(resolved);
            },
            Qt::QueuedConnection);
    });
    m_catalogAddonEnrichFutures.append(future);
}

bool CoreController::hasInFlightCatalogAddonEnrich() const
{
    if (m_catalogAddonEnrichCallbackActive || !m_catalogAddonEnrichInFlight.isEmpty())
        return true;
    for (const QFuture<void>& future : m_catalogAddonEnrichFutures) {
        if (!future.isFinished())
            return true;
    }
    return false;
}

void CoreController::reportIncompatiblePlugins()
{
    if (!m_pluginHost)
        return;
    const auto bad = m_pluginHost->incompatibleDiskPlugins();
    if (bad.isEmpty())
        return;
    QStringList lines;
    lines.reserve(bad.size());
    for (const auto& item : bad)
        lines.append(item.second);
    showNotice(lines.join(QStringLiteral("\n")));
}

bool CoreController::catalogUpdateHasDlcRisk(const QString& entryId) const
{
    // Local-only: never call plugin HTTP from the UI thread.
    const LibraryGame* game = m_libraryStore.gameById(entryId);
    if (!game || !game->hasUpdate)
        return false;

    const CatalogEntry* entry = findCatalogEntry(entryId);
    if (!entry || entry->sourceId != game->sourceId || entry->addons.isEmpty())
        return false;

    for (const QString& id : installedAddonIds(*game)) {
        const CatalogComponent* addon = findCatalogAddon(*entry, id);
        if (addon && !addon->contentAvailable)
            return true;
    }
    return false;
}

void CoreController::requestQuit()
{
    if (m_quitRequested) return;
    m_quitRequested = true;
    m_pluginCallsBlocked = true;
    m_libraryFacade->cancelRuntimeSetup();
    if (m_jobOrchestrator) m_jobOrchestrator->flushPersistence();
    if (m_pluginHost) m_pluginHost->requestOwnedDownloadStop();
    auto* timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, [this, timer, deadline = QDeadlineTimer(5000)] {
        if (!deadline.hasExpired()
            && ((m_pluginHost && m_pluginHost->hasInFlightPluginWorkers()) || m_libraryFacade->runtimeSetupInProgress()))
            return;
        timer->stop();
        timer->deleteLater();
        // Not quit(): in Qt 6 a GUI app's quit() first asks every visible window to close,
        // and AppWindow refuses its close event. A window shown again during this wait
        // (a second launch raising it) vetoed the quit and left the process alive with
        // plugin calls blocked for good. exit() cannot be refused.
        QCoreApplication::exit(0);
    });
    timer->start(50);
}

void CoreController::prepareShutdown()
{
    if (m_applicationDataCleared)
        return;
    if (m_prepareShutdownDone)
        return;
    m_prepareShutdownDone = true;
    m_pluginCallsBlocked = true;
    m_libraryFacade->cancelRuntimeSetup();
    if (m_pluginHost) m_pluginHost->requestOwnedDownloadStop();

    if (m_socialController)
        m_socialController->goOffline();

    if (m_launchController)
        m_launchController->stopRunningGame();

    if (m_catalogValidateLoader)
        m_catalogValidateLoader->cancelActive();

    if (m_jobOrchestrator) {
        m_jobOrchestrator->flushPersistence();
        m_jobOrchestrator->shutdownDownloads();
    }
    if (m_httpSession)
        m_httpSession->shutdown();
    if (m_torrentSession)
        m_torrentSession->shutdown();
    // The event loop is over. Leave a busy module mapped until main's _Exit;
    // neither blocking forever nor unloading under a running worker is safe.
    if (m_pluginHost && !m_pluginHost->hasInFlightPluginWorkers()
        && !hasInFlightCatalogAddonEnrich()
        && (!m_catalogController || (!m_catalogController->hasInFlightPluginCatalogLoads()
                                     && !m_catalogController->hasDrainingPluginCatalogLoads())))
        m_pluginHost->shutdownPlugins();
}

} // namespace arachnel::core
