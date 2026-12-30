#include "core_controller_impl.h"

#include <QTimer>
#include <algorithm>
#include <QRegularExpression>

namespace arachnel::core {

namespace {

void fillIfEmpty(QString& field, const QString& value)
{
    if (field.isEmpty())
        field = value;
}

void enrichFromLibraryAndJob(CatalogEntry& entry, const LibraryGame* game, const QString& sourceId,
                             const JobEntry* jobHint)
{
    if (game) {
        fillIfEmpty(entry.version, game->version);
        fillIfEmpty(entry.uploadDate, game->uploadDate);
        fillIfEmpty(entry.steamAppId, game->steamAppId);
        fillIfEmpty(entry.sourceId, game->sourceId);
        fillIfEmpty(entry.title, game->title);
        fillIfEmpty(entry.coverUrl, game->coverUrl);
        if (entry.magnetUris.isEmpty() && !game->magnetUri.isEmpty())
            entry.magnetUris.append(game->magnetUri);
        fillIfEmpty(entry.sizeLabel, game->sizeLabel);
    }
    if (!jobHint)
        return;
    fillIfEmpty(entry.version, jobHint->expectedVersion);
    fillIfEmpty(entry.uploadDate, jobHint->expectedUploadDate);
    fillIfEmpty(entry.steamAppId, jobHint->expectedSteamAppId);
    fillIfEmpty(entry.coverUrl, jobHint->coverUrl);
    fillIfEmpty(entry.sourceId, sourceId.isEmpty() ? jobHint->sourceId : sourceId);
}

} // namespace

void InstallFacade::markCatalogAddonInstalled(const QString& parentEntryId,
                                               const QString& addonId, const QString& uploadDate)
{
    const LibraryGame* existing = m_services.libraryStore.gameById(parentEntryId);
    if (!existing)
        return;

    QString resolvedUploadDate = uploadDate;
    if (const CatalogEntry* parent = m_services.catalogFacade.findCatalogEntry(parentEntryId)) {
        if (const CatalogComponent* remoteAddon = m_services.catalogFacade.findCatalogAddon(*parent, addonId)) {
            if (!remoteAddon->uploadDate.isEmpty())
                resolvedUploadDate = remoteAddon->uploadDate;
        }
    }

    LibraryGame game = *existing;
    bool found = false;
    for (auto& component : game.components) {
        if (component.id != addonId)
            continue;
        component.installed = true;
        if (!resolvedUploadDate.isEmpty())
            component.uploadDate = resolvedUploadDate;
        found = true;
        break;
    }

    if (!found) {
        InstalledComponent component;
        component.id = addonId;
        component.installed = true;
        component.enabled = true;
        component.uploadDate = resolvedUploadDate;
        game.components.append(component);
    }

    m_services.libraryStore.upsertGame(game);
    m_services.libraryFacade->syncLibraryFromStore();
    m_services.libraryFacade->queueLibraryHealthRefresh(parentEntryId);
    if (m_services.gameUpdates && !m_services.catalogCache.isEmpty())
        m_services.gameUpdates->recalculateLibraryUpdates(false);
}

QString InstallFacade::resolveAddonArtifactPath(const QString& parentEntryId,
                                                 const QString& addonId) const
{
    const JobEntry* latest = nullptr;
    for (const JobEntry& job : m_services.jobStore.jobs()) {
        if (job.entryId != addonId || job.parentEntryId != parentEntryId)
            continue;
        if (job.status != QStringLiteral("completed"))
            continue;
        if (!latest || job.completedAt > latest->completedAt)
            latest = &job;
    }
    if (!latest)
        return {};

    if (!latest->artifactPath.isEmpty() && QFileInfo::exists(latest->artifactPath))
        return latest->artifactPath;

    if (!latest->savePath.isEmpty() && QFileInfo::exists(latest->savePath))
        return latest->savePath;

    return {};
}

bool InstallFacade::isCatalogAddonInstalled(const QString& entryId,
                                             const QString& addonId) const
{
    const LibraryGame* game = m_services.libraryStore.gameById(entryId);
    if (!game)
        return false;
    for (const auto& component : game->components) {
        if (component.id == addonId)
            return component.installed;
    }
    return false;
}

void InstallFacade::installDownloadedCatalogAddon(const QString& entryId, const QString& addonId)
{
    const CatalogEntry* parent = m_services.catalogFacade.findCatalogEntry(entryId);
    if (!parent) {
        emit noticeRequested(QCoreApplication::translate("Core", "Game not found"));
        return;
    }

    const CatalogComponent* addon = m_services.catalogFacade.findCatalogAddon(*parent, addonId);
    if (!addon) {
        emit noticeRequested(QCoreApplication::translate("Core", "Add-on not found"));
        return;
    }

    const QString artifactPath = resolveAddonArtifactPath(entryId, addonId);
    if (artifactPath.isEmpty()) {
        emit noticeRequested(QCoreApplication::translate("Core", "Download the add-on first"));
        return;
    }

    const QVariantMap jobMap = m_services.jobs.jobForAddon(entryId, addonId);
    const QString jobId = jobMap.value(QStringLiteral("jobId")).toString();
    m_services.installSessionService->startPluginAddonInstall(*parent, *addon, parent->sourceId, artifactPath, jobId);
}

std::optional<CatalogEntry> InstallFacade::resolveCatalogEntry(const QString& entryId,
                                                                const QString& sourceId,
                                                                const JobEntry* jobHint) const
{
    if (const CatalogEntry* cached = m_services.catalogFacade.findCatalogEntry(entryId)) {
        CatalogEntry entry = *cached;
        // The job's expected markers describe its payload, even if the catalog has moved on.
        if (jobHint) {
            if (!jobHint->expectedVersion.isEmpty())
                entry.version = jobHint->expectedVersion;
            if (!jobHint->expectedUploadDate.isEmpty())
                entry.uploadDate = jobHint->expectedUploadDate;
            if (entry.steamAppId.isEmpty() && !jobHint->expectedSteamAppId.isEmpty())
                entry.steamAppId = jobHint->expectedSteamAppId;
        }
        enrichFromLibraryAndJob(entry, m_services.libraryStore.gameById(entryId), sourceId, jobHint);
        return entry;
    }

    // Avoid plugin->entryById: CatalogEntry still crosses the DLL on API 4.
    // Prefer job/library synthetic entry below when the merged cache missed the id.

    if (!jobHint)
        return std::nullopt;

    CatalogEntry synthetic;
    synthetic.id = entryId;
    synthetic.sourceId = sourceId;
    synthetic.title = jobHint->title;
    if (synthetic.title.startsWith(QStringLiteral("Downloading ")))
        synthetic.title = synthetic.title.mid(12);
    else if (synthetic.title.startsWith(QStringLiteral("Загрузка ")))
        synthetic.title = synthetic.title.mid(9);
    else if (synthetic.title.startsWith(QStringLiteral("Updating ")))
        synthetic.title = synthetic.title.mid(9);
    else if (synthetic.title.startsWith(QStringLiteral("Обновление ")))
        synthetic.title = synthetic.title.mid(11);
    else if (synthetic.title.startsWith(QStringLiteral("Verifying ")))
        synthetic.title = synthetic.title.mid(10);
    if (!jobHint->magnetUri.isEmpty())
        synthetic.magnetUris.append(jobHint->magnetUri);
    synthetic.coverUrl = jobHint->coverUrl;
    synthetic.version = jobHint->expectedVersion;
    synthetic.uploadDate = jobHint->expectedUploadDate;
    synthetic.steamAppId = jobHint->expectedSteamAppId;
    enrichFromLibraryAndJob(synthetic, m_services.libraryStore.gameById(entryId), sourceId, jobHint);
    return synthetic;
}

bool InstallFacade::gameNeedsInstall(const QString& entryId) const
{
    const LibraryGame* game = m_services.libraryStore.gameById(entryId);
    if (!game || game->installPath.isEmpty())
        return true;
    return !QFileInfo::exists(game->installPath);
}

bool InstallFacade::isEntryDownloadComplete(const QString& entryId) const
{
    return m_services.libraryController && m_services.libraryController->isEntryDownloadComplete(entryId);
}

bool InstallFacade::entryDownloadFilesExist(const QString& entryId) const
{
    return m_services.libraryController && m_services.libraryController->entryDownloadFilesExist(entryId);
}

void InstallFacade::reconcileJobInstallState()
{
    for (const JobEntry& job : m_services.jobStore.jobs()) {
        if (!job.parentEntryId.isEmpty())
            reconcileAddonJob(job);
        else
            reconcileGameJob(job);
    }
}

void InstallFacade::reconcileAddonJob(const JobEntry& job)
{
    if (job.status != QStringLiteral("installing"))
        return;
    if (isCatalogAddonInstalled(job.parentEntryId, job.entryId))
        m_services.jobOrchestrator->setJobPhase(job.id, QStringLiteral("completed"), QStringLiteral("Installed"));
    else if (!resolveAddonArtifactPath(job.parentEntryId, job.entryId).isEmpty())
        m_services.jobOrchestrator->setJobPhase(job.id, QStringLiteral("completed"), QStringLiteral("Download complete"));
}

void InstallFacade::reconcileGameJob(const JobEntry& job)
{
    const bool onDisk = !gameNeedsInstall(job.entryId);
    // Stuck "installing" after the game is on disk (addon phase never finished).
    if (job.status == QStringLiteral("installing") && onDisk) {
        const QVector<JobEntry>& jobs = m_services.jobStore.jobs();
        const bool childActive = std::any_of(jobs.cbegin(), jobs.cend(), [&](const JobEntry& child) {
            return child.parentEntryId == job.entryId && !isJobTerminal(child.status);
        });
        if (!childActive)
            m_services.jobOrchestrator->setJobPhase(job.id, QStringLiteral("completed"), QStringLiteral("Installed"));
        return;
    }
    if (job.status != QStringLiteral("completed"))
        return;
    const bool saysNeedsInstall = job.detail == QStringLiteral("Installation required")
                                  || job.detail == QStringLiteral("Требуется установка");
    const bool saysInstalled = job.detail == QStringLiteral("Installed") || job.detail == QStringLiteral("Установлено");
    if (onDisk && saysNeedsInstall)
        m_services.jobOrchestrator->setJobPhase(job.id, QStringLiteral("completed"), QStringLiteral("Installed"));
    else if (!onDisk && saysInstalled)
        m_services.jobOrchestrator->setJobPhase(job.id, QStringLiteral("completed"), QStringLiteral("Installation required"));
}

void InstallFacade::pruneUnselectedAddonJobs(const QString& parentEntryId,
                                              const QStringList& selectedAddonIds)
{
    if (parentEntryId.isEmpty())
        return;

    const QSet<QString> keep(selectedAddonIds.cbegin(), selectedAddonIds.cend());
    QVector<QString> removeIds;
    for (const JobEntry& job : m_services.jobStore.jobs()) {
        if (job.parentEntryId != parentEntryId)
            continue;
        if (keep.contains(job.entryId))
            continue;
        removeIds.append(job.id);
    }

    for (const QString& jobId : removeIds)
        m_services.jobOrchestrator->removeJob(jobId);
}

void InstallFacade::pruneCancelledAddonJobs()
{
    QVector<QString> removeIds;
    for (const JobEntry& job : m_services.jobStore.jobs()) {
        if (job.parentEntryId.isEmpty())
            continue;
        if (job.status == QStringLiteral("cancelled"))
            removeIds.append(job.id);
    }

    for (const QString& jobId : removeIds)
        m_services.jobOrchestrator->removeJob(jobId);
}

/**
 * FreeTP keeps several versions of the same fix in its catalog and retires the older
 * ones: Machine Party's "multiplayer-fix-online" (id 19827) answers "Access denied"
 * while "multiplayer-fix-online-v1" (id 19943) serves the real 1.5 MB installer. Picking
 * the dead one left the game with no usable fix, so when a fix addon is refused, try a
 * sibling that differs only by its version suffix before giving up.
 */
bool InstallFacade::retryAddonWithSiblingVersion(const QString& jobId, const QString& error)
{
    const JobEntry* failed = m_services.jobStore.jobById(jobId);
    if (!failed || failed->parentEntryId.isEmpty())
        return false;

    // "…-multiplayer-fix-online-v1-4" and "…-multiplayer-fix-online" share this base.
    static const QRegularExpression versionSuffix(
        QStringLiteral("-v\\d+(?:[-.]\\d+)*$"), QRegularExpression::CaseInsensitiveOption);
    const QString base = QString(failed->entryId).remove(versionSuffix);
    if (base.isEmpty())
        return false;

    const CatalogEntry* parent = m_services.catalogFacade.findCatalogEntry(failed->parentEntryId);
    if (!parent)
        return false;

    QString best;
    for (const auto& addon : parent->addons) {
        if (addon.id == failed->entryId)
            continue;
        if (QString(addon.id).remove(versionSuffix) != base)
            continue;
        // Skip anything already attempted, so a run of dead versions cannot loop.
        bool tried = false;
        for (const JobEntry& job : m_services.jobStore.jobs()) {
            if (job.entryId == addon.id && job.parentEntryId == failed->parentEntryId) {
                tried = true;
                break;
            }
        }
        if (!tried && addon.id > best)
            best = addon.id;  // ids sort with the newer version last
    }
    if (best.isEmpty())
        return false;

    emit noticeRequested(QCoreApplication::translate("Core", "%1 - trying another version of this fix")
                   .arg(error));
    installCatalogAddon(failed->parentEntryId, best);
    return true;
}

void InstallFacade::removeJobsForEntry(const QString& entryId)
{
    QVector<QString> jobIds;
    for (const JobEntry& job : m_services.jobStore.jobs()) {
        if ((job.parentEntryId.isEmpty() ? job.entryId : job.parentEntryId) != entryId)
            continue;
        jobIds.append(job.id);
        // removeJob() only drops the row: a plugin worker (download, update or verify)
        // would keep writing into the folder that is about to be deleted.
        if (job.pluginDownload && m_services.pluginHost && m_services.pluginHost->ownedDownloadPending(job.id)) {
            m_services.pluginHost->cancelOwnedDownload(job.sourceId, job.id);
        } else if (job.pluginDownload && m_services.pluginHost && m_services.pluginHost->ownedDownloadRunning(job.id)) {
            m_services.pluginHost->cancelOwnedDownload(job.sourceId, job.id);
            m_stoppingOwnedJobs.insert(job.id);
        }
    }
    for (const QString& jobId : jobIds)
        m_services.jobOrchestrator->removeJob(jobId);
}

void InstallFacade::retryPendingInstalls()
{
    // Starting an install may update the job store synchronously.
    const auto jobs = m_services.jobStore.jobs();
    for (const JobEntry& job : jobs) {
        if (!job.parentEntryId.isEmpty())
            continue;
        if (job.status != QStringLiteral("completed"))
            continue;
        if (job.kind != JobKind::Download && job.kind != JobKind::Update)
            continue;
        if (!gameNeedsInstall(job.entryId))
            continue;
        const QString source = job.installSourcePath();
        if (source.isEmpty() || !QFileInfo::exists(source))
            continue;
        if (!hasInstallHandlerForPath(job.sourceId, source))
            continue;

        const auto entry = resolveCatalogEntry(job.entryId, job.sourceId, &job);
        if (!entry)
            continue;

        m_services.installSessionService->startPluginInstall(*entry, job.sourceId, source, job.kind, job.libraryId, job.id);
    }
}

void InstallFacade::cancelJob(const QString& jobId)
{
    const JobEntry* job = m_services.jobStore.jobById(jobId);
    if (job && job->kind == JobKind::Move) {
        emit noticeRequested(QCoreApplication::translate("Core", "Can't cancel a move in progress"));
        return;
    }
    if (job && !job->parentEntryId.isEmpty()) {
        m_services.jobOrchestrator->removeJob(jobId);
        return;
    }

    if (job && job->pluginDownload && m_services.pluginHost)
        m_services.pluginHost->cancelOwnedDownload(job->sourceId, jobId);

    const QString entryId = job ? job->entryId : QString();
    m_services.jobOrchestrator->cancelJob(jobId);

    if (entryId.isEmpty())
        return;

    m_services.installSessionService->cancelEntry(entryId);

    QVector<QString> staleJobIds;
    for (const JobEntry& stored : m_services.jobStore.jobs()) {
        if (stored.entryId != entryId || !stored.parentEntryId.isEmpty())
            continue;
        if (stored.status == QStringLiteral("cancelled")
            || stored.status == QStringLiteral("failed"))
            staleJobIds.append(stored.id);
    }
    for (const QString& staleId : staleJobIds)
        m_services.jobOrchestrator->removeJob(staleId);
}

void InstallFacade::toggleJobPause(const QString& jobId)
{
    if (jobId.isEmpty())
        return;
    const JobEntry* job = m_services.jobStore.jobById(jobId);
    if (job && isJobPaused(job->status)
        && (job->kind == JobKind::Update || job->kind == JobKind::Verify)) {
        const auto error = gameFileJobError(job->entryId, job->kind, jobId);
        if (!error.isEmpty()) {
            emit noticeRequested(error);
            return;
        }
    }
    if (job && job->pluginDownload) {
        if (isJobTerminal(job->status))
            return;
        const bool pause = job->status != QStringLiteral("paused");
        if (m_services.pluginHost && m_services.pluginHost->ownedDownloadPending(jobId)) {
            const QString sourceId = job->sourceId;
            m_services.jobOrchestrator->setPluginDownloadPaused(jobId, pause);
            m_services.pluginHost->setOwnedDownloadPaused(sourceId, jobId, pause);
            return;
        }
        // A job paused before a restart has no worker: resuming must start one, or the
        // row shows "downloading" while nothing downloads.
        if (!pause && m_services.pluginHost && !m_services.pluginHost->ownedDownloadRunning(jobId)) {
            // A worker that just ended has already queued its completion; let it land
            // first, then start a new worker only if the row is still waiting for one.
            QTimer::singleShot(0, this, [this, jobId]() {
                const JobEntry* current = m_services.jobStore.jobById(jobId);
                if (!current || isJobTerminal(current->status)
                    || m_services.pluginHost->ownedDownloadRunning(jobId))
                    return;
                restartPluginOwnedDownload(jobId);
            });
            return;
        }
        if (m_services.pluginHost)
            m_services.pluginHost->setOwnedDownloadPaused(job->sourceId, jobId, pause);
        m_services.jobOrchestrator->setPluginDownloadPaused(jobId, pause);
        return;
    }
    m_services.jobOrchestrator->toggleJobPause(jobId);
}

void InstallFacade::removeJob(const QString& jobId)
{
    if (jobId.isEmpty())
        return;
    if (m_services.pluginHost && m_services.pluginHost->ownedDownloadPending(jobId)) {
        cancelJob(jobId);
        return;
    }
    m_services.jobOrchestrator->removeJob(jobId);
}

void InstallFacade::retryJob(const QString& jobId)
{
    if (jobId.isEmpty())
        return;
    // Plugin retries also pass through restartPluginOwnedDownload on startup.
    const auto* job = m_services.jobStore.jobById(jobId);
    if (job && !job->pluginDownload && job->kind == JobKind::Update) {
        const auto error = gameFileJobError(job->entryId, job->kind, jobId);
        if (!error.isEmpty()) {
            emit noticeRequested(error);
            return;
        }
    }
    m_services.jobOrchestrator->retryJob(jobId);
}

} // namespace arachnel::core
