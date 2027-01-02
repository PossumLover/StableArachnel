#include "refix_install.h"
#include "clear_launcher_data.h"
#include "core_controller_impl.h"
#include "mods/mod_manager.h"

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

    if (mods::ModManager::instance().busy()) {
        showNotice(QCoreApplication::translate("Mods", "Wait for the mod operation to finish before clearing application data."));
        return false;
    }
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
    if (m_catalogFacade->hasInFlightCatalogAddonEnrich()) {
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

    const auto overlaps = [&](const QString& path) { return insideLauncherData(dataDir, path); };
    const auto refuseReset = [this]() {
        m_pluginCallsBlocked = false;
        showNotice(tr("Move game libraries and downloads outside the app data folder before resetting."));
        return false;
    };
    if (overlaps(m_settings.resolvedLibraryRoot()) || overlaps(m_settings.resolvedDownloadsRoot()))
        return refuseReset();
    for (const auto& library : m_settings.storageLibraries()->libraries()) {
        if (overlaps(library.path))
            return refuseReset();
    }
    for (const auto& game : m_libraryStore.games()) {
        if (overlaps(game.installPath) || overlaps(game.downloadPath))
            return refuseReset();
    }
    for (const auto& job : m_jobStore.jobs()) {
        if (overlaps(job.savePath) || overlaps(job.artifactPath))
            return refuseReset();
    }

    // Stop I/O without rewriting jobs/settings into AppData.
    if (m_launchController)
        m_launchController->stopRunningGame();

    m_catalogFacade->cancelValidation();
    if (m_jobOrchestrator)
        m_jobOrchestrator->shutdownDownloads();
    if (m_httpSession)
        m_httpSession->shutdown();
    if (m_torrentSession)
        m_torrentSession->shutdown();
    if (m_pluginHost)
        m_pluginHost->shutdownPlugins();

    // Shutdown is irreversible. Keep pending saves and window-close handlers
    // from recreating the old library and queue, even if deletion fails.
    m_libraryStore.stopForDataClear();
    m_jobStore.stopForDataClear();
    m_applicationDataCleared = true;
    const auto failed = [this]() {
        showNotice(tr("Could not finish resetting application data. Sprout will quit. Restart and try again."));
        QTimer::singleShot(2500, qApp, []() { QCoreApplication::exit(1); });
        return false;
    };
    if (!clearLauncherData(dataDir) || !QDir().mkpath(dataDir))
        return failed();

    QSettings appearanceSettings;
    appearanceSettings.clear();
    appearanceSettings.sync();

    // Seed a minimal settings file so the next launch shows first-run onboarding.
    QFile settingsFile(dataDir + QStringLiteral("/settings.json"));
    const QByteArray data = QJsonDocument(QJsonObject{{QStringLiteral("onboardingCompleted"), false}})
                                .toJson(QJsonDocument::Compact);
    if (!settingsFile.open(QIODevice::WriteOnly | QIODevice::Truncate)
        || settingsFile.write(data) != data.size() || !settingsFile.flush()
        || appearanceSettings.status() != QSettings::NoError)
        return failed();

    showNotice(QCoreApplication::translate(
        "Core", "Application data deleted. Sprout will quit now."));
    QTimer::singleShot(400, qApp, []() { QCoreApplication::exit(0); });
    return true;
}

QVariantList InstallFacade::installOffersForEntry(const QString& entryId) const
{
    if (!m_services.catalogController)
        return {};
    return m_services.catalogController->installOffersForEntry(entryId);
}

void InstallFacade::checkTorboxCache(const QString& entryId)
{
    if (!m_torboxCache)
        return;
    QStringList hashes;
    for (const auto& offer : installOffersForEntry(entryId))
        hashes.append(offer.toMap().value(QStringLiteral("cacheHash")).toString());
    m_torboxCache->check(hashes);
}

QString InstallFacade::torboxCacheStatus(const QString& hash) const
{
    return m_torboxCache ? m_torboxCache->status(hash) : QString();
}

void InstallFacade::installCatalogEntryFromSource(const QString& entryId, const QString& sourceId,
                                                   const QString& libraryId,
                                                   const QVariantList& addonIdsVariant,
                                                   const QString& installMode)
{
    if (!m_services.catalogController) {
        installCatalogEntry(entryId, libraryId, addonIdsVariant, installMode);
        return;
    }
    const auto offer = m_services.catalogController->resolveInstallOffer(entryId, sourceId);
    if (!offer) {
        emit noticeRequested(QCoreApplication::translate("Core", "Catalog entry not found: %1").arg(entryId));
        return;
    }
    installResolvedCatalogEntry(*offer, libraryId, addonIdsVariant, installMode);
}

void InstallFacade::installCatalogEntry(const QString& entryId, const QString& libraryId,
                                         const QVariantList& addonIdsVariant,
                                         const QString& installMode)
{
    if (const QString message = protonInstallRequirement(m_services.settings, m_services.protonManager); !message.isEmpty()) {
        emit noticeRequested(message);
        return;
    }

    const std::optional<CatalogEntry> entryOpt = resolveCatalogEntry(entryId);
    if (!entryOpt) {
        if (const LibraryGame* game = m_services.libraryStore.gameById(entryId)) {
            if (!game->sourceId.isEmpty())
                if (m_services.catalogController)
                    m_services.catalogController->requestCatalogLoad(game->sourceId);
        }
        emit noticeRequested(QCoreApplication::translate("Core", "Catalog entry not found: %1").arg(entryId));
        return;
    }

    installResolvedCatalogEntry(*entryOpt, libraryId, addonIdsVariant, installMode);
}

QString InstallFacade::installResolvedCatalogEntry(const CatalogEntry& entryIn,
                                                    const QString& libraryId,
                                                    const QVariantList& addonIdsVariant,
                                                    const QString& installMode)
{
    if (const QString message = protonInstallRequirement(m_services.settings, m_services.protonManager); !message.isEmpty()) {
        emit noticeRequested(message);
        return {};
    }

    const QString entryId = entryIn.id;
    const bool owned = m_services.pluginHost && m_services.pluginHost->pluginOwnsDownload(entryIn.sourceId);
    if (entryIn.magnetUris.isEmpty() && (!owned || entryIn.steamAppId.isEmpty())) {
        emit noticeRequested(owned ? QCoreApplication::translate("Core", "No Steam App ID for %1").arg(entryIn.title)
                         : QCoreApplication::translate("Core", "No download link for %1").arg(entryIn.title));
        return {};
    }
    const QStringList addonIds = variantListToStringList(addonIdsVariant);
    const QString libId = libraryId.isEmpty() ? m_services.settings.defaultLibraryId() : libraryId;
    const CatalogEntry* live = nullptr;
    if (owned) {
        m_services.catalogFacade.ensureCatalogAddons(entryId);
        live = m_services.catalogFacade.findCatalogEntry(entryId);
    }
    const CatalogEntry& entry = live ? *live : entryIn;
    ISourcePlugin* plugin = owned ? m_services.pluginHost->plugin(entry.sourceId) : nullptr;
    if (owned && !plugin) {
        emit noticeRequested(QCoreApplication::translate("Core", "Plugin not loaded: %1").arg(entry.sourceId));
        return {};
    }
    const bool isUpdate = owned && installMode.compare(QStringLiteral("update"), Qt::CaseInsensitive) == 0;
    if (isUpdate) {
        // Recheck after asynchronous DLC discovery and for direct source installs.
        const auto error = gameFileJobError(entryId, JobKind::Update);
        if (!error.isEmpty()) {
            emit noticeRequested(error);
            return {};
        }
    }
    const QString jobId = owned ? startOwnedCatalogJob(entry, libId, isUpdate)
                                : m_services.jobOrchestrator->startCatalogDownload(entry, JobKind::Download, libId);
    if (jobId.isEmpty()) {
        if (!owned)
            emit noticeRequested(QCoreApplication::translate("Core", "Could not start download for %1").arg(entry.title));
        return {};
    }
    ensureLibraryPlaceholder(entry, libId, addonIds);
    pruneUnselectedAddonJobs(entryId, addonIds);
    // Record the selection even when empty so commit does not invent "all DLC".
    m_services.installSessionService->beginInstallSession(entryId, jobId, entry.sourceId, addonIds);
    startSelectedAddonDownloads(entry, addonIds, owned);
    if (owned)
        launchOwnedCatalogDownload(plugin, entry, libId, jobId, addonIds, installMode, isUpdate);
    return jobId;
}

void InstallFacade::startSelectedAddonDownloads(const CatalogEntry& entry, const QStringList& addonIds,
                                                bool owned)
{
    for (const QString& addonId : addonIds) {
        const CatalogComponent* addon = m_services.catalogFacade.findCatalogAddon(entry, addonId);
        // Steam DLC rides inside an owned download.
        if (addon && (!owned || addonHasOwnDownload(*addon)))
            m_services.jobOrchestrator->startAddonDownload(entry, *addon);
    }
}

QString InstallFacade::startOwnedCatalogJob(const CatalogEntry& entry, const QString& libId, bool isUpdate)
{
    // startPluginOwnedDownload() hands back the running job for this game; going on
    // would start a second plugin worker writing into the same folder.
    for (const JobEntry& job : m_services.jobStore.jobs()) {
        if (job.entryId == entry.id && isJobInProgress(job.status)) {
            emit noticeRequested(QCoreApplication::translate("Core", "%1 is already downloading")
                           .arg(entry.title));
            return {};
        }
    }
    const JobKind kind = isUpdate ? JobKind::Update : JobKind::Download;
    const QString jobId = m_services.jobOrchestrator->startPluginOwnedDownload(entry, kind, libId);
    if (jobId.isEmpty())
        emit noticeRequested(isUpdate ? QCoreApplication::translate("Core", "Could not start update for %1").arg(entry.title)
                            : QCoreApplication::translate("Core", "Could not start download for %1").arg(entry.title));
    return jobId;
}

void InstallFacade::launchOwnedCatalogDownload(ISourcePlugin* plugin, const CatalogEntry& entry,
    const QString& libId, const QString& jobId, const QStringList& addonIds, const QString& installMode,
    bool isUpdate)
{
    const LibraryGame* existing = m_services.libraryStore.gameById(entry.id);
    InstallContext ctx;
    ctx.jobId = jobId;
    ctx.entryId = entry.id;
    ctx.sourceId = entry.sourceId;
    ctx.title = entry.title;
    ctx.targetPath =
        existing && !existing->installPath.isEmpty() && QDir(existing->installPath).exists()
            ? existing->installPath
            : m_services.settings.gameDirFor(libId, entry.id);
    ctx.downloadsPath = m_services.settings.resolvedDownloadsRoot(libId);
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
    m_services.jobOrchestrator->setJobAddonIds(jobId, ctx.selectedAddonIds);
    qInfo().noquote() << "[owns-download]" << entry.id
                      << "mode" << ctx.installMode
                      << "forceUpdate" << isUpdate
                      << "addons" << (ctx.selectedAddonIds.isEmpty()
                                          ? QStringLiteral("(none)")
                                          : ctx.selectedAddonIds.join(QLatin1Char(',')))
                      << "target" << ctx.targetPath;

    runOwnedDownload(plugin, ctx, QCoreApplication::translate("Core", "Install failed"));
}

bool InstallFacade::needsInstallLocationChoice() const
{
    return m_services.settings.storageLibraries()->count() > 1;
}

void InstallFacade::installCatalogAddon(const QString& entryId, const QString& addonId)
{
    const CatalogEntry* entry = m_services.catalogFacade.findCatalogEntry(entryId);
    if (!entry) {
        emit noticeRequested(QCoreApplication::translate("Core", "Game not found: %1").arg(entryId));
        return;
    }

    const CatalogComponent* addon = m_services.catalogFacade.findCatalogAddon(*entry, addonId);
    if (!addon) {
        emit noticeRequested(QCoreApplication::translate("Core", "Add-on not found"));
        return;
    }

    const QString jobId = m_services.jobOrchestrator->startAddonDownload(*entry, *addon);
    if (jobId.isEmpty()) {
        emit noticeRequested(QCoreApplication::translate("Core", "Could not start add-on download"));
        return;
    }
}

void InstallFacade::updateCatalogEntry(const QString& entryId)
{
    updateCatalogEntryInternal(entryId, false);
}

void InstallFacade::forceUpdateCatalogEntry(const QString& entryId)
{
    updateCatalogEntryInternal(entryId, true);
}

void InstallFacade::updateCatalogEntryInternal(const QString& entryId, bool force)
{
    const CatalogEntry* entry = m_services.catalogFacade.findCatalogEntry(entryId);
    if (!entry) {
        emit noticeRequested(QCoreApplication::translate("Core", "Entry not found: %1").arg(entryId));
        return;
    }

    const LibraryGame* game = m_services.libraryStore.gameById(entryId);
    const auto error = gameFileJobError(entryId, JobKind::Update);
    if (!error.isEmpty()) {
        emit noticeRequested(error);
        return;
    }
    const QString libId = game && !game->libraryId.isEmpty() ? game->libraryId
                                                            : m_services.settings.defaultLibraryId();

    if (m_services.pluginHost && m_services.pluginHost->pluginOwnsDownload(entry->sourceId)) {
        // The DLC fallback in installCatalogEntry() can only use DLC the catalog knows
        // about, and for a game installed from a repack that list is often still empty -
        // the plugin fetches it on demand. Ask for it before updating, so the fallback
        // has something to work with rather than silently updating the base game alone.
        if (!m_services.catalogFacade.ensureCatalogAddons(entryId)) {
            // Disconnect only this update's handler: disconnecting every handler on the
            // signal dropped other games' updates that were waiting for their DLC lists.
            auto connection = std::make_shared<QMetaObject::Connection>();
            *connection = connect(&m_services.catalogFacade, &CatalogFacade::catalogAddonsReady, this,
                                  [this, entryId, libId, force, connection](const QString& readyId) {
                                      if (readyId != entryId)
                                          return;
                                      disconnect(*connection);
                                      // The DLC warning was decided before this list existed.
                                      // If it now finds unavailable DLC, stop: pressing Update
                                      // again shows the warning, and auto-update skips it.
                                      const bool risk = force ? forceUpdateDlcRisk(entryId)
                                                              : catalogUpdateHasDlcRisk(entryId);
                                      if (risk) {
                                          const LibraryGame* g = m_services.libraryStore.gameById(entryId);
                                          emit noticeRequested(QCoreApplication::translate(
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

    const QString jobId = m_services.jobOrchestrator->startCatalogDownload(*entry, JobKind::Update, libId);
    if (jobId.isEmpty()) {
        emit noticeRequested(QCoreApplication::translate("Core", "Could not start update for %1").arg(entry->title));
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
QStringList InstallFacade::ownedDownloadAddonIds(const CatalogEntry& entry,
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

// Snapshot the selection when the panel opens or a job changes phase. Reading the
// marker on every transfer tick would put the game drive back on the UI hot path.
QVariantList InstallFacade::gameDlc(const QString& entryId) const
{
    const LibraryGame* game = m_services.libraryStore.gameById(entryId);
    if (!game || game->sourceId != QStringLiteral("steamidra") || game->installPath.isEmpty())
        return {};

    const QStringList installed = installedAddonIds(*game);
    QStringList requested;
    for (const auto& job : m_services.jobStore.jobs()) {
        if (job.entryId == entryId && job.pluginDownload && isJobInProgress(job.status)
            && job.addonIdsRecorded) {
            requested = job.addonIds;
            break;
        }
    }

    QMap<QString, QString> titles;
    QSet<QString> available;
    for (const auto& component : game->components) {
        if (component.installed)
            titles.insert(component.id, component.title);
    }
    if (const auto* entry = m_services.catalogFacade.findCatalogEntry(entryId);
        entry && entry->sourceId == game->sourceId) {
        for (const auto& addon : selectableCatalogAddons(*entry)) {
            if (!titles.contains(addon.id) || (!addon.title.isEmpty()
                && addon.title != QStringLiteral("DLC %1").arg(addon.id.mid(6))))
                titles.insert(addon.id, addon.title);
            if (addon.contentAvailable)
                available.insert(addon.id);
        }
    }
    for (const QString& id : installed + requested) {
        if (!titles.contains(id))
            titles.insert(id, QString());
    }

    QVariantList rows;
    for (auto it = titles.cbegin(); it != titles.cend(); ++it) {
        const auto& id = it.key();
        if (!isSteamStoreDlcId(id))
            continue;
        rows.append(QVariantMap{{QStringLiteral("id"), id}, {QStringLiteral("title"), it.value()},
                                {QStringLiteral("installed"), installed.contains(id)},
                                {QStringLiteral("requested"), requested.contains(id)},
                                {QStringLiteral("available"), available.contains(id)}});
    }
    return rows;
}

QString InstallFacade::installGameDlc(const QString& entryId, const QStringList& ids)
{
    const auto* game = m_services.libraryStore.gameById(entryId);
    if (!game || game->sourceId != QStringLiteral("steamidra") || game->installPath.isEmpty()
        || !QDir(game->installPath).exists() || !m_services.pluginHost
        || !m_services.pluginHost->pluginOwnsDownload(game->sourceId)) {
        emit noticeRequested(tr("The game folder or download plugin is unavailable."));
        return {};
    }
    if (catalogUpdateHasDlcRisk(entryId)) {
        emit noticeRequested(tr("Some installed DLC is unavailable. Review the game update first."));
        return {};
    }
    // Recheck the selected IDs against the current offer, even if the catalog
    // changed while the picker was open. Never pass an empty update selection.
    QStringList additions;
    for (const auto& row : gameDlc(entryId)) {
        const auto item = row.toMap();
        const auto id = item.value(QStringLiteral("id")).toString();
        if (ids.contains(id) && item.value(QStringLiteral("available")).toBool()
            && !item.value(QStringLiteral("installed")).toBool())
            additions.append(id);
    }
    if (additions.isEmpty() || additions.size() != ids.size()) {
        emit noticeRequested(tr("The DLC selection has changed. Reopen the list and try again."));
        return {};
    }
    // The existing install path checks for running games and competing jobs.
    return addDlcToInstalledGame(entryId, additions);
}

void InstallFacade::startOwnedUpdate(const QString& entryId, const QString& libraryId)
{
    QVariantList addonIds;
    if (const LibraryGame* game = m_services.libraryStore.gameById(entryId)) {
        for (const QString& id : installedAddonIds(*game))
            addonIds.append(id);
    }
    installCatalogEntry(entryId, libraryId, addonIds, QStringLiteral("update"));
}

bool CatalogFacade::ensureCatalogAddons(const QString& entryId)
{
    if (entryId.isEmpty() || !m_services.pluginHost) {
        emit catalogAddonsReady(entryId);
        return true;
    }

    const QString resolved = repairCatalogEntryId(entryId);
    const auto cacheIt = m_services.catalogIdToCacheIndex.constFind(resolved);
    if (cacheIt == m_services.catalogIdToCacheIndex.cend()) {
        // FreeTP (and other non-showcase) rows are not in the merged index. Their addons
        // already live on the offer / bySource snapshot - nothing async to fetch.
        emit catalogAddonsReady(resolved);
        return true;
    }
    const int idx = cacheIt.value();

    QString sourceId;
    bool ready;
    {
        QWriteLocker locker(&m_services.catalogCacheLock);
        if (idx < 0 || idx >= m_services.catalogCache.size()) {
            emit catalogAddonsReady(resolved);
            return true;
        }
        CatalogEntry& entry = m_services.catalogCache[idx];
        sourceId = entry.sourceId;
        ready = cachedAddonsReady(entry);
    }
    // A finished lookup is the answer even when the list still looks incomplete;
    // asking again would never settle.
    if (ready || m_catalogAddonsLookedUp.contains(resolved) || m_services.pluginCallsBlocked) {
        emit catalogAddonsReady(resolved);
        return true;
    }
    if (m_catalogAddonEnrichInFlight.contains(resolved))
        return false;

    if (!m_services.pluginHost->pluginCatalogEntryLayoutTrusted(sourceId) || !m_services.pluginHost->plugin(sourceId)) {
        emit catalogAddonsReady(resolved);
        return true;
    }

    fetchCatalogAddons(sourceId, resolved);
    return false;
}

void CatalogFacade::fetchCatalogAddons(const QString& sourceId, const QString& resolved)
{
    m_catalogAddonEnrichInFlight.insert(resolved);
    // Resolve the source by ID so cache rebuilds cannot invalidate the worker's lookup.
    m_catalogAddonEnrichFutures.removeIf([](const QFuture<void>& future) {
        return future.isFinished();
    });
    QFuture<void> future = QtConcurrent::run([this, sourceId, resolved]() {
        QVector<CatalogComponent> addons;
        bool hasWorkshop = false;
        if (ISourcePlugin* plugin = m_services.pluginHost ? m_services.pluginHost->plugin(sourceId) : nullptr) {
            if (m_services.pluginHost->pluginCatalogEntryLayoutTrusted(sourceId)) {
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
                    QWriteLocker locker(&m_services.catalogCacheLock);
                    const int idx = m_services.catalogIdToCacheIndex.value(resolved, -1);
                    if (idx >= 0 && idx < m_services.catalogCache.size() && m_services.catalogCache.at(idx).id == resolved) {
                        auto& entry = m_services.catalogCache[idx];
                        entry.addons = addons;
                        entry.hasWorkshop = hasWorkshop;
                        const auto count = std::count_if(addons.cbegin(), addons.cend(), [](const auto& addon) {
                            return isSteamStoreDlcId(addon.id);
                        });
                        if (count > 0)
                            entry.dlcCount = count;
                    }
                }
                m_services.catalog.notifyEntryChanged(resolved);
                emit catalogAddonsReady(resolved);
            },
            Qt::QueuedConnection);
    });
    m_catalogAddonEnrichFutures.append(future);
}

bool CatalogFacade::hasInFlightCatalogAddonEnrich() const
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

bool InstallFacade::catalogUpdateHasDlcRisk(const QString& entryId) const
{
    return dlcRiskForEntry(entryId, true);
}

bool InstallFacade::forceUpdateDlcRisk(const QString& entryId) const
{
    return dlcRiskForEntry(entryId, false);
}

bool InstallFacade::dlcRiskForEntry(const QString& entryId, bool requireUpdateFlag) const
{
    // Local-only: never call plugin HTTP from the UI thread.
    const LibraryGame* game = m_services.libraryStore.gameById(entryId);
    if (!game || (requireUpdateFlag && !game->hasUpdate))
        return false;

    const CatalogEntry* entry = m_services.catalogFacade.findCatalogEntry(entryId);
    if (!entry || entry->sourceId != game->sourceId || entry->addons.isEmpty())
        return false;

    for (const QString& id : installedAddonIds(*game)) {
        const CatalogComponent* addon = m_services.catalogFacade.findCatalogAddon(*entry, id);
        if (addon && !addon->contentAvailable)
            return true;
    }
    return false;
}

void CoreController::requestQuit()
{
    if (m_applicationDataCleared || m_quitRequested) return;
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
    mods::ModManager::instance().finishWrites();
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

    m_catalogFacade->cancelValidation();

    m_installFacade->shutdownDownloads();
    // The event loop is over. Leave a busy module mapped until main's leaveProcess();
    // neither blocking forever nor unloading under a running worker is safe.
    if (m_pluginHost && !m_pluginHost->hasInFlightPluginWorkers()
        && !m_catalogFacade->hasInFlightCatalogAddonEnrich()
        && (!m_catalogController || (!m_catalogController->hasInFlightPluginCatalogLoads()
                                     && !m_catalogController->hasDrainingPluginCatalogLoads())))
        m_pluginHost->shutdownPlugins();
}

} // namespace arachnel::core
