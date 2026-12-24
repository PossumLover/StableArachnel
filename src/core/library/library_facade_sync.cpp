#include "core_controller_impl.h"

#include "file_utils.h"
#include "install_heuristics.h"

#include <QFileInfo>
#include <QRegularExpression>

namespace arachnel::core {

void CoreController::migratePollutedEntryIds()
{
    bool libraryDirty = false;
    QVector<LibraryGame> games = m_libraryStore.games();
    QSet<QString> seen;
    QVector<LibraryGame> unique;
    unique.reserve(games.size());

    for (auto& game : games) {
        const QString beforeId = game.id;
        game.id = repairCatalogEntryId(game.id);
        const QString beforeDownload = game.downloadPath;
        const QString beforeInstall = game.installPath;
        game.downloadPath.replace(QStringLiteral("count:"), QString());
        game.installPath.replace(QStringLiteral("count:"), QString());

        if (game.id != beforeId || game.downloadPath != beforeDownload
            || game.installPath != beforeInstall)
            libraryDirty = true;

        if (seen.contains(game.id))
            continue;
        seen.insert(game.id);
        unique.append(game);
    }

    if (libraryDirty) {
        m_libraryStore.setGames(unique);
        m_libraryStore.save();
    }

    bool jobsDirty = false;
    QVector<JobEntry> jobs = m_jobStore.jobs();
    for (auto& job : jobs) {
        const QString entryBefore = job.entryId;
        const QString parentBefore = job.parentEntryId;
        const QString pathBefore = job.savePath;
        job.entryId = repairCatalogEntryId(job.entryId);
        job.parentEntryId = repairCatalogEntryId(job.parentEntryId);
        job.savePath.replace(QStringLiteral("count:"), QString());

        if (job.entryId != entryBefore || job.parentEntryId != parentBefore
            || job.savePath != pathBefore)
            jobsDirty = true;
    }

    if (jobsDirty) {
        m_jobStore.setJobs(jobs);
        m_jobStore.save();
    }
}

void InstallFacade::ensureLibraryPlaceholder(const CatalogEntry& entry, const QString& libraryId,
                                              const QStringList& selectedAddonIds)
{
    const LibraryGame* existing = m_services.libraryStore.gameById(entry.id);
    // An installed game on a disconnected drive is not a download placeholder.
    if (existing && !existing->installPath.isEmpty())
        return;

    const QString libId = libraryId.isEmpty() ? m_services.settings.defaultLibraryId() : libraryId;

    LibraryGame game;
    if (existing)
        game = *existing;

    game.id = entry.id;
    game.title = entry.title;
    game.coverUrl = entry.coverUrl;
    game.sourceId = entry.sourceId;
    game.sourceName = m_services.sources.nameForId(entry.sourceId);
    game.version = entry.version;
    game.description = entry.description;
    game.genres = entry.genres;
    if (entry.hasDrm)
        game.drmFlagged = true;
    game.sizeLabel = entry.sizeLabel;
    game.installKind = entry.installKind;
    game.uploadDate = entry.uploadDate;
    game.magnetUri = entry.magnetUris.value(0);
    game.libraryId = libId;
    game.hasUpdate = false;
    game.installPath = QString();
    if (!entry.steamAppId.isEmpty())
        game.steamAppId = entry.steamAppId;

    QSet<QString> selectedAddons(selectedAddonIds.cbegin(), selectedAddonIds.cend());
    QVector<InstalledComponent> components;
    components.reserve(entry.addons.size());
    for (const auto& addon : entry.addons) {
        // Empty selection = no DLC this install. Do not invent "all addons enabled".
        if (!selectedAddons.contains(addon.id))
            continue;

        bool installed = false;
        bool enabled = true;
        if (existing) {
            for (const auto& component : existing->components) {
                if (component.id == addon.id) {
                    installed = component.installed;
                    enabled = component.enabled;
                    break;
                }
            }
        }

        InstalledComponent component;
        component.id = addon.id;
        component.title = addon.title;
        component.uploadDate = addon.uploadDate;
        component.installed = installed;
        component.enabled = enabled;
        components.append(component);
    }
    // Keep previously installed DLC rows that were not in this selection.
    if (existing) {
        QSet<QString> have;
        for (const InstalledComponent& c : components)
            have.insert(c.id);
        for (const InstalledComponent& c : existing->components) {
            if (!c.installed || have.contains(c.id))
                continue;
            components.append(c);
            have.insert(c.id);
        }
    }
    game.components = components;

    m_services.libraryStore.upsertGame(game);
    m_services.libraryFacade->syncLibraryFromStore();

    if (!entry.coverUrl.isEmpty())
        m_services.catalogCovers->ensureDiskCover(entry.id, entry.coverUrl);
}

bool InstallFacade::restartPluginOwnedDownload(const QString& jobId)
{
    const JobEntry* jobPtr = m_services.jobStore.jobById(jobId);
    if (!jobPtr || !jobPtr->pluginDownload || !m_services.pluginHost || !m_services.jobOrchestrator)
        return false;

    // A job that cannot restart must not stay "starting": with no worker behind it the
    // game counts as busy forever (no health checks, no updates, no new download).
    // Fail it instead, so Retry is offered once the plugin or catalog is back.
    ISourcePlugin* plugin = m_services.pluginHost->plugin(jobPtr->sourceId);
    if (!plugin)
        return failOwnedRestart(jobId, QCoreApplication::translate("Core", "Plugin not loaded: %1").arg(jobPtr->sourceId));
    const auto entry = resolveCatalogEntry(jobPtr->entryId, jobPtr->sourceId, jobPtr);
    if (!entry)
        return failOwnedRestart(jobId, QCoreApplication::translate("Core", "Catalog entry not found: %1").arg(jobPtr->entryId));
    const JobEntry job = *jobPtr;
    const bool isVerify = job.kind == JobKind::Verify;

    if (isVerify || job.kind == JobKind::Update) {
        const auto error = gameFileJobError(entry->id, job.kind, jobId);
        if (!error.isEmpty())
            return failOwnedRestart(jobId, error);
    }
    m_services.jobOrchestrator->preparePluginJobResume(jobId);

    const LibraryGame* existing = m_services.libraryStore.gameById(entry->id);
    const bool hasInstall = existing && !existing->installPath.isEmpty() && QDir(existing->installPath).exists();
    InstallContext ctx = ownedResumeContext(job, *entry, hasInstall ? existing->installPath : QString());
    restoreDownloadAddons(job, *entry, existing, ctx);

    runOwnedDownload(plugin, ctx,
                     isVerify ? QCoreApplication::translate("Core", "Could not verify game files")
                              : QCoreApplication::translate("Core", "Install failed"));
    return true;
}

bool InstallFacade::failOwnedRestart(const QString& jobId, const QString& why)
{
    // Failing the download already tells the user why ("Download error: ...").
    m_services.jobOrchestrator->failPluginDownload(jobId, why);
    return false;
}

InstallContext InstallFacade::ownedResumeContext(const JobEntry& job, const CatalogEntry& entry,
                                                 const QString& installPath) const
{
    const QString libId = job.libraryId.isEmpty() ? m_services.settings.defaultLibraryId() : job.libraryId;
    const bool isUpdate = job.kind == JobKind::Update;
    const bool isVerify = job.kind == JobKind::Verify;
    InstallContext ctx;
    ctx.jobId = job.id;
    ctx.entryId = entry.id;
    ctx.sourceId = entry.sourceId;
    ctx.title = entry.title;
    ctx.targetPath = installPath.isEmpty() ? m_services.settings.gameDirFor(libId, entry.id) : installPath;
    ctx.downloadsPath = m_services.settings.resolvedDownloadsRoot(libId);
    const QString folder = isUpdate ? QStringLiteral("update/") : isVerify ? QStringLiteral("verify/") : QStringLiteral("install/");
    ctx.downloadPath = job.savePath.isEmpty() ? ctx.downloadsPath + QLatin1Char('/') + folder + entry.id : job.savePath;
    ctx.magnetUri = entry.steamAppId.isEmpty() ? job.magnetUri : entry.steamAppId;
    if (ctx.magnetUri.startsWith(QStringLiteral("steam://app/")))
        ctx.magnetUri = ctx.magnetUri.mid(QStringLiteral("steam://app/").size());
    ctx.uploadDate = entry.uploadDate;
    ctx.version = entry.version;
    ctx.steamAppId = entry.steamAppId;
    ctx.installKind = entry.installKind;
    // Empty = resume/continue; "update" forces verify. Never treat retry as brand-new skip.
    ctx.installMode = isUpdate || isVerify ? QStringLiteral("update") : QString();
    return ctx;
}

void InstallFacade::restoreDownloadAddons(const JobEntry& job, const CatalogEntry& entry,
                                         const LibraryGame* existing, InstallContext& ctx)
{
    if (job.kind == JobKind::Verify) {
        prepareGameFilesVerify(job.id, *existing, ctx);
    } else if (job.addonIdsRecorded) {
        // The set the job started with. Rebuilding it here is unreliable: the catalog may
        // not be loaded yet at startup, and placeholders get rebuilt before resume.
        ctx.selectedAddonIds = job.addonIds;
    } else {
        // Jobs from before addonIds were recorded.
        // The placeholder of an unfinished first install lists the DLC the user picked
        // with installed = false: carry those too, not only the installed ones.
        QStringList requested;
        if (existing) {
            for (const InstalledComponent& c : existing->components) {
                if (!requested.contains(c.id))
                    requested.append(c.id);
            }
        }
        ctx.selectedAddonIds = ownedDownloadAddonIds(entry, existing, requested, job.kind == JobKind::Update);
    }
}

void InstallFacade::resumePluginOwnedDownloads()
{
    if (!m_services.jobOrchestrator)
        return;
    const QVector<QString> ids = m_services.jobOrchestrator->pluginJobsNeedingResume();
    for (const QString& jobId : ids)
        restartPluginOwnedDownload(jobId);
}

void InstallFacade::restoreLibraryPlaceholders()
{
    for (const JobEntry& job : m_services.jobStore.jobs()) {
        if (!job.parentEntryId.isEmpty())
            continue;
        if (!isJobInProgress(job.status))
            continue;

        const auto entry = resolveCatalogEntry(job.entryId, job.sourceId, &job);
        if (!entry)
            continue;

        QStringList selected;
        if (const LibraryGame* g = m_services.libraryStore.gameById(entry->id)) {
            for (const InstalledComponent& c : g->components)
                selected.append(c.id);
        }
        ensureLibraryPlaceholder(*entry, job.libraryId, selected);
    }
}

void CoreController::pruneAddonLibraryEntries()
{
    QSet<QString> addonIds;
    for (const JobEntry& job : m_jobStore.jobs()) {
        if (!job.parentEntryId.isEmpty())
            addonIds.insert(job.entryId);
    }
    for (const auto& entry : m_catalogCache) {
        for (const auto& addon : entry.addons)
            addonIds.insert(addon.id);
    }

    bool changed = false;
    for (const QString& id : addonIds) {
        if (!m_libraryStore.gameById(id))
            continue;
        m_libraryStore.removeGame(id);
        changed = true;
    }

    if (changed) {
        m_libraryStore.save();
        m_libraryFacade->syncLibraryFromStore();
    }
}

bool CoreController::isRemoteUploadDateNewer(const QString& remote, const QString& local) const
{
    if (remote.isEmpty() || local.isEmpty())
        return false;
    if (remote == local)
        return false;

    const QDateTime remoteDate = QDateTime::fromString(remote, Qt::ISODate);
    const QDateTime localDate = QDateTime::fromString(local, Qt::ISODate);
    if (remoteDate.isValid() && localDate.isValid())
        return remoteDate > localDate;

    const QDate remoteDay = QDate::fromString(remote.left(10), Qt::ISODate);
    const QDate localDay = QDate::fromString(local.left(10), Qt::ISODate);
    if (remoteDay.isValid() && localDay.isValid())
        return remoteDay > localDay;

    return remote > local;
}

bool CoreController::gameHasUpdate(const LibraryGame& game, const CatalogEntry& remote) const
{
    if (m_gameUpdates)
        return m_gameUpdates->gameHasUpdate(game, remote);
    return false;
}

int CoreController::recalculateLibraryUpdates(bool notify)
{
    return m_gameUpdates ? m_gameUpdates->recalculateLibraryUpdates(notify) : 0;
}

void CoreController::repairLibraryTitles()
{
    // Games found by "Scan for installed games" are named after their folder (the Steam app id).
    // Once the catalog knows them, show the real name everywhere.
    static const QRegularExpression digitsOnly(QStringLiteral("^[0-9]+$"));
    bool changed = false;
    for (const LibraryGame& game : m_libraryStore.games()) {
        if (!digitsOnly.match(game.title.trimmed()).hasMatch())
            continue;
        const CatalogEntry* entry = m_catalogFacade->findCatalogEntry(game.id);
        if (!entry || entry->title.trimmed().isEmpty() || entry->title == game.title)
            continue;
        LibraryGame fixed = game;
        fixed.title = entry->title;
        m_libraryStore.upsertGame(fixed);
        changed = true;
    }
    if (changed)
        m_libraryFacade->syncLibraryFromStore();
}

void CoreController::syncLibraryDrmFlags()
{
    bool changed = false;
    for (const LibraryGame& game : m_libraryStore.games()) {
        const LibraryGame* current = m_libraryStore.gameById(game.id);
        if (!current || !m_catalogFacade)
            continue;
        const CatalogEntry* entry = m_catalogFacade->findCatalogEntry(game.id);
        if (!entry || current->drmFlagged == entry->hasDrm)
            continue;
        LibraryGame fixed = *current;
        fixed.drmFlagged = entry->hasDrm;
        m_libraryStore.upsertGame(fixed);
        changed = true;
    }
    if (changed)
        m_libraryFacade->syncLibraryFromStore();
}

void CoreController::onCatalogReady()
{
    repairLibraryTitles();
    syncLibraryDrmFlags();
    const int updates = recalculateLibraryUpdates(false);
    m_catalogFacade->refreshDiscovery();

    // Recalc on every catalog ready (source switch), but notify / auto-install only once per session.
    if (m_startupLibraryUpdatesHandled)
        return;
    m_startupLibraryUpdatesHandled = true;

    if (m_settings.autoCheckUpdates() && updates > 0)
        showNotice(QCoreApplication::translate("Core", "%1 update(s) available").arg(updates));

    runAutoInstallUpdates();
}

void CoreController::runAutoInstallUpdates()
{
    if (m_gameUpdates)
        m_gameUpdates->runAutoInstallUpdates();
}

void InstallFacade::healInstalledAddons(const QString& entryId)
{
    if (m_services.libraryController)
        m_services.libraryController->healInstalledAddons(entryId);
}

QString InstallFacade::browseStorageFolder()
{
#if defined(Q_OS_WIN)
    QString path;
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    const bool comOwned = SUCCEEDED(hr);

    IFileOpenDialog* dialog = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_ALL,
                                   IID_PPV_ARGS(&dialog)))) {
        DWORD options = 0;
        if (SUCCEEDED(dialog->GetOptions(&options)))
            dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
        {
            const QString title =
                QCoreApplication::translate("Core", "Choose library folder");
            dialog->SetTitle(reinterpret_cast<LPCWSTR>(title.utf16()));
        }

        if (SUCCEEDED(dialog->Show(nullptr))) {
            IShellItem* item = nullptr;
            if (SUCCEEDED(dialog->GetResult(&item))) {
                PWSTR widePath = nullptr;
                if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &widePath))) {
                    path = QString::fromWCharArray(widePath);
                    CoTaskMemFree(widePath);
                }
                item->Release();
            }
        }
        dialog->Release();
    }

    if (comOwned)
        CoUninitialize();
    return path;
#else
    return QFileDialog::getExistingDirectory(
        nullptr,
        QCoreApplication::translate("Core", "Choose library folder"),
        QStandardPaths::writableLocation(QStandardPaths::HomeLocation));
#endif
}

void InstallFacade::removeEntry(const QString& entryId, bool deleteFiles)
{
    if (m_services.libraryController)
        m_services.libraryController->removeEntry(entryId, deleteFiles);
}

void InstallFacade::moveGame(const QString& gameId, const QString& targetLibraryId)
{
    if (m_services.libraryFacade->runningGameId() == gameId
        || (m_services.libraryFacade->runtimeSetupInProgress() && m_services.libraryFacade->runtimeSetupGameId() == gameId)) {
        emit noticeRequested(QCoreApplication::translate("arachnel::core::CoreController", "Stop the game before moving its files."));
        return;
    }
    if (m_services.libraryController)
        m_services.libraryController->moveGame(gameId, targetLibraryId);
}

QVariantList InstallFacade::gamesOnLibrary(const QString& libraryId) const
{
    return m_services.libraryController ? m_services.libraryController->gamesOnLibrary(libraryId) : QVariantList();
}

bool InstallFacade::removeStorageLibrary(const QString& libraryId, bool force)
{
    return m_services.libraryController && m_services.libraryController->removeStorageLibrary(libraryId, force);
}

void InstallFacade::checkUpdates()
{
    if (m_services.gameUpdates)
        m_services.gameUpdates->checkUpdates(!m_services.catalogCache.isEmpty());
}

} // namespace arachnel::core
