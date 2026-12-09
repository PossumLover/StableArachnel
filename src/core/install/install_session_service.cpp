#include "install_session_service.h"

#include "install_analyzer.h"
#include "job_model.h"
#include "job_orchestrator.h"
#include "job_status.h"
#include "job_store.h"
#include "plugin_host.h"
#include "proton_manager.h"
#include "settings_store.h"

#include <QCoreApplication>
#include <QDir>
#include <algorithm>

namespace arachnel::core {

InstallSessionService::InstallSessionService(
    SettingsStore* settings, LibraryStore* libraryStore, JobStore* jobStore, JobModel* jobs,
    JobOrchestrator* jobOrchestrator, PluginHost* pluginHost, InstallAnalyzer* installAnalyzer,
    ProtonManager* protonManager, SteamlessService* steamless, Hooks hooks, QObject* parent)
    : QObject(parent)
    , m_settings(settings)
    , m_libraryStore(libraryStore)
    , m_jobStore(jobStore)
    , m_jobs(jobs)
    , m_jobOrchestrator(jobOrchestrator)
    , m_pluginHost(pluginHost)
    , m_installAnalyzer(installAnalyzer)
    , m_protonManager(protonManager)
    , m_steamless(steamless)
    , m_hooks(std::move(hooks))
{
}

void InstallSessionService::startPluginInstall(const CatalogEntry& entry, const QString& sourceId,
                                               const QString& savePath, JobKind kind,
                                               const QString& libraryId, const QString& jobId)
{
    if (m_installingEntries.contains(entry.id)) {
        m_hooks.showNotice(QCoreApplication::translate("Core", "Installation of %1 is already in progress")
                               .arg(entry.title),
                           true);
        return;
    }

    const QString libId = libraryId.isEmpty() ? m_settings->defaultLibraryId() : libraryId;
    InstallContext ctx;
    ctx.jobId = jobId;
    ctx.entryId = entry.id;
    ctx.sourceId = sourceId;
    ctx.title = entry.title;
    const LibraryGame* existing = m_libraryStore->gameById(entry.id);
    ctx.targetPath = existing && !existing->installPath.isEmpty() && QDir(existing->installPath).exists()
                         ? existing->installPath
                         : m_settings->gameDirFor(libId, entry.id);
    ctx.downloadsPath = m_settings->resolvedDownloadsRoot(libId);
    ctx.downloadPath = savePath;
    ctx.magnetUri = entry.magnetUris.value(0);
    ctx.uploadDate = entry.uploadDate;
    ctx.version = entry.version;
    ctx.steamAppId = entry.steamAppId;
    m_hooks.fillProtonInstallFields(
        ctx.entryId, m_settings->resolvedProtonId(QString(), *m_protonManager),
        &ctx.protonExecutable, &ctx.compatDataPath, &ctx.steamCompatClientPath);

    const InstallPlan plan = m_installAnalyzer ? m_installAnalyzer->resolveDownload(ctx) : InstallPlan{};
    if (!plan.installerPlugin) {
        if (!jobId.isEmpty())
            offerManualInstall(jobId);
        else
            m_hooks.showNotice(
                QCoreApplication::translate("Core", "Can't install %1 - install a plugin for this source")
                    .arg(entry.title), true);
        return;
    }

    const quint64 generation = ++m_nextInstallGeneration;
    m_installingEntries.insert(entry.id, generation);
    const InstallKind detectedKind = plan.analysis.kind;
    m_hooks.syncCatalogInstallKind(entry.id, detectedKind);
    ctx.installKind = detectedKind;
    if (!jobId.isEmpty()) {
        if (m_installSessions.contains(entry.id))
            syncInstallSessionPhase(entry.id);
        else
            m_jobOrchestrator->setJobPhase(jobId, QStringLiteral("installing"),
                                           QStringLiteral("Installing…"));
    }

    m_pluginHost->runInstallAsync(
        plan.installerPlugin, ctx,
        [this, entry, sourceId, savePath, kind, libId, jobId, detectedKind,
         generation](const InstallResult& result) {
            if (m_installingEntries.value(entry.id) != generation)
                return;
            m_installingEntries.remove(entry.id);
            if (!result.success) {
                failGameInstall(entry, jobId, result.error);
                return;
            }

            commitInstalledCatalogGame(entry, sourceId, savePath, libId, result.installPath,
                                       detectedKind, jobId);
            if (!advanceAfterGameCommit(entry.id))
                installDownloadedAddons(entry, sourceId, jobId);
            m_hooks.reconcileJobInstallState();
            m_hooks.showNotice(kind == JobKind::Update
                                   ? QCoreApplication::translate("Core", "Update installed: %1").arg(entry.title)
                                   : QCoreApplication::translate("Core", "Installed: %1").arg(entry.title),
                               true);
        });
}

void InstallSessionService::beginInstallSession(const QString& entryId, const QString& gameJobId,
                                                const QString& sourceId, const QStringList& addonIds)
{
    m_installSessions.insert(
        entryId, {gameJobId, sourceId, addonIds, 1, 1 + static_cast<int>(addonIds.size()), false});
    m_installSelectedAddons.insert(entryId, addonIds);
}

QString InstallSessionService::installFailureDetail(const QString& error)
{
    return error.isEmpty() ? QStringLiteral("Install failed") : QStringLiteral("Install failed: %1").arg(error);
}

void InstallSessionService::failGameInstall(const CatalogEntry& entry, const QString& jobId, const QString& error)
{
    if (!jobId.isEmpty())
        m_jobOrchestrator->setJobPhase(jobId, QStringLiteral("failed"), installFailureDetail(error));
    clearSession(entry.id);
    m_hooks.showNotice(QCoreApplication::translate("Core", "Install failed for %1: %2").arg(entry.title, error), true);
    if (!jobId.isEmpty())
        offerManualInstall(jobId);
}

void InstallSessionService::offerManualInstall(const QString& jobId)
{
    if (const JobEntry* job = m_jobStore->jobById(jobId))
        m_hooks.offerManualInstall(*job);
}

void InstallSessionService::installDownloadedAddons(const CatalogEntry& entry, const QString& sourceId,
                                                    const QString& jobId)
{
    for (const auto& addon : entry.addons) {
        if (m_hooks.isAddonInstalled(entry.id, addon.id))
            continue;
        const QString path = m_hooks.addonArtifactPath(entry.id, addon.id);
        if (!path.isEmpty())
            startPluginAddonInstall(entry, addon, sourceId, path, jobId);
    }
    if (!jobId.isEmpty())
        m_jobOrchestrator->setJobPhase(jobId, QStringLiteral("completed"), QStringLiteral("Installed"));
}

void InstallSessionService::syncInstallSessionPhase(const QString& entryId, const QString& stepTitle)
{
    const auto it = m_installSessions.constFind(entryId);
    if (it == m_installSessions.cend() || it->gameJobId.isEmpty())
        return;
    QString title = stepTitle;
    if (title.isEmpty()) {
        if (const CatalogEntry* entry = m_hooks.findCatalogEntry(entryId))
            title = entry->title;
    }
    const int step = qMax(1, it->installStep);
    const int total = qMax(1, it->installTotal);
    const QString detail = title.isEmpty()
                               ? QStringLiteral("Installing (%1/%2)").arg(step).arg(total)
                               : QStringLiteral("Installing (%1/%2) - %3").arg(step).arg(total).arg(title);
    m_jobOrchestrator->setJobPhase(it->gameJobId, QStringLiteral("installing"), detail);
}

void InstallSessionService::advanceInstallSession(const QString& entryId)
{
    auto it = m_installSessions.find(entryId);
    if (it == m_installSessions.end() || !it->gameInstallDone)
        return;
    // Don't require isEntryPlayable here: job may still be settling, and Steam DLC
    // has no separate artifact - mark selected ids as soon as the game is committed.
    int installedCount = 1 + std::count_if(it->selectedAddonIds.cbegin(), it->selectedAddonIds.cend(),
        [&](const QString& id) { return m_hooks.isAddonInstalled(entryId, id); });
    const CatalogEntry* parent = nullptr;
    for (const QString& addonId : it->selectedAddonIds) {
        if (m_hooks.isAddonInstalled(entryId, addonId))
            continue;
        if (!parent) {
            parent = m_hooks.findCatalogEntry(entryId);
            if (!parent) {
                m_hooks.showNotice(QCoreApplication::translate(
                                       "Core", "Some add-ons could not be installed: game missing from catalog"),
                                   true);
                break;
            }
        }
        const CatalogComponent* addon = m_hooks.findCatalogAddon(*parent, addonId);
        it->installStep = installedCount + 1;
        const QString stepTitle =
            (addon && !addon->title.isEmpty()) ? addon->title : addonId;
        syncInstallSessionPhase(entryId, stepTitle);
        if (!addon || !addonHasOwnDownload(*addon)) {
            // Owns_download / Steam DLC (or catalog row missing): already on disk with the game.
            m_hooks.markAddonInstalled(entryId, addonId, addon ? addon->uploadDate : QString());
            ++installedCount;
            continue;
        }
        const QString artifactPath = m_hooks.addonArtifactPath(entryId, addonId);
        if (artifactPath.isEmpty()) {
            if (hasPendingAddonDownload(entryId, addonId))
                return;
            // Stalled addon (no file, no job): its download failed or was cancelled.
            // Skip it so the parent job can finish, but leave it uninstalled - its
            // installer never ran, and the add-on stays offered for install.
            continue;
        }
        startPluginAddonInstall(*parent, *addon, it->sourceId, artifactPath, it->gameJobId,
                                [this, entryId](bool success) {
                                    if (!success)
                                        clearSession(entryId);
                                    else
                                        advanceInstallSession(entryId);
                                });
        return;
    }
    m_jobOrchestrator->setJobPhase(it->gameJobId, QStringLiteral("completed"),
                                   QStringLiteral("Installed"));
    clearSession(entryId);
    m_hooks.reconcileJobInstallState();
}

void InstallSessionService::completePluginDownload(const CatalogEntry& entry, const QString& sourceId,
                                                   const QString& savePath, const QString& libraryId,
                                                   const QString& artifactPath, const QString& jobId)
{
    commitInstalledCatalogGame(entry, sourceId, savePath, libraryId, artifactPath, entry.installKind,
                               jobId);
    if (!advanceAfterGameCommit(entry.id))
        m_jobOrchestrator->setJobPhase(jobId, QStringLiteral("completed"), QStringLiteral("Installed"));
}

bool InstallSessionService::advanceAfterGameCommit(const QString& entryId)
{
    auto session = m_installSessions.find(entryId);
    if (session == m_installSessions.end())
        return false;
    session->gameInstallDone = true;
    session->installStep = 1;
    syncInstallSessionPhase(entryId);
    advanceInstallSession(entryId);
    return true;
}

bool InstallSessionService::hasPendingAddonDownload(const QString& entryId, const QString& addonId) const
{
    const auto& jobs = m_jobStore->jobs();
    return std::any_of(jobs.cbegin(), jobs.cend(), [&](const JobEntry& job) {
        return job.parentEntryId == entryId && job.entryId == addonId && !isJobTerminal(job.status);
    });
}

void InstallSessionService::cancelEntry(const QString& entryId)
{
    m_installingEntries.remove(entryId);
    clearSession(entryId);
}

void InstallSessionService::clearSession(const QString& entryId)
{
    m_installSessions.remove(entryId);
    m_installSelectedAddons.remove(entryId);
}

} // namespace arachnel::core
