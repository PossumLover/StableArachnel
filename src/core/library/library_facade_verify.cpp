#include "refix_install.h"
#include "core_controller_impl.h"

#include "online_fix_overlay.h"
#include "steam_api_mode.h"

#include <QJsonArray>

namespace arachnel::core {

QStringList InstallFacade::installedAddonIds(const LibraryGame& game)
{
    QStringList ids;
    for (const InstalledComponent& component : game.components) {
        if (component.installed && !ids.contains(component.id))
            ids.append(component.id);
    }
    // steamidra records its DLC selection in its own marker, which can know DLC the
    // library row does not. Leaving one out would verify without that DLC's depots and
    // rewrite the Online Fix unlocks without it.
    if (game.sourceId != QStringLiteral("steamidra") || game.installPath.isEmpty())
        return ids;

    QFile marker(game.installPath + QStringLiteral("/.arachnel-steamidra"));
    if (marker.open(QIODevice::ReadOnly)) {
        const QJsonArray selected = QJsonDocument::fromJson(marker.readAll())
                                        .object()
                                        .value(QStringLiteral("selectedDlc"))
                                        .toArray();
        for (const QJsonValue& value : selected) {
            QString id = value.toVariant().toString().trimmed();
            if (!id.startsWith(QLatin1String("steam-")))
                id.prepend(QLatin1String("steam-"));
            if (isSteamStoreDlcId(id) && !ids.contains(id))
                ids.append(id);
        }
    }
    return ids;
}

bool InstallFacade::canVerifyGameFiles(const QString& entryId) const
{
    const LibraryGame* game = m_services.libraryStore.gameById(entryId);
    if (!game || game->installPath.isEmpty() || !QFileInfo::exists(game->installPath))
        return false;
    if (inspectReFix(*game).present() || installedSteamApiMode(game->installPath) != SteamApiMode::Original)
        return false;
    // Only a plugin that downloads the game itself has a file list to check against.
    // Torrent installs come from archives and installers, and the payload is deleted
    // once the game is installed.
    return m_services.pluginHost && m_services.pluginHost->pluginOwnsDownload(game->sourceId);
}

bool InstallFacade::canForceUpdate(const QString& entryId) const
{
    // A forced update runs the same installed-file replacement path as Verify files, so it
    // needs the same prerequisites: an existing install, no ReFix, original Steam API files,
    // and a plugin that owns the download and can check files it already has.
    return canVerifyGameFiles(entryId);
}

bool InstallFacade::isVerifyingGameFiles(const QString& entryId) const
{
    for (const JobEntry& job : m_services.jobStore.jobs()) {
        if (job.entryId == entryId && job.kind == JobKind::Verify && isJobInProgress(job.status))
            return true;
    }
    return false;
}

CatalogEntry InstallFacade::entryForVerify(const LibraryGame& game) const
{
    // The offer from the game's own source: its version markers describe what the
    // plugin is about to check against, and the commit records them.
    std::optional<CatalogEntry> offer;
    if (m_services.catalogController)
        offer = m_services.catalogController->resolveInstallOffer(game.id, game.sourceId);
    CatalogEntry entry;
    if (offer && offer->id == game.id) {
        entry = *offer;
    } else {
        entry.id = game.id;
        entry.sourceId = game.sourceId;
        entry.version = game.version;
        entry.uploadDate = game.uploadDate;
        if (!game.magnetUri.isEmpty())
            entry.magnetUris.append(game.magnetUri);
    }
    if (entry.title.isEmpty())
        entry.title = game.title;
    if (entry.coverUrl.isEmpty())
        entry.coverUrl = game.coverUrl;
    if (entry.sizeLabel.isEmpty())
        entry.sizeLabel = game.sizeLabel;
    if (entry.steamAppId.isEmpty())
        entry.steamAppId = game.steamAppId;
    return entry;
}

QString InstallFacade::gameFileJobError(const QString& entryId, JobKind kind,
                                        const QString& ownJobId) const
{
    const auto* game = m_services.libraryStore.gameById(entryId);
    const bool verify = kind == JobKind::Verify;
    if (verify && (!game || game->installPath.isEmpty() || !QDir(game->installPath).exists()))
        return QCoreApplication::translate("Core", "Install the game first");
    if (game && inspectReFix(*game).present())
        return reFixRemovalNotice();
    if (verify && installedSteamApiMode(game->installPath) != SteamApiMode::Original)
        return QCoreApplication::translate("OfflineMode", "Select Original files before verifying game files.");

    const auto title = game ? game->title : entryId;
    const auto* library = m_services.libraryFacade;
    if (library->runningGameId() == entryId
        || (library->runtimeSetupInProgress() && library->runtimeSetupGameId() == entryId))
        return (verify ? QCoreApplication::translate("Core", "Close %1 before verifying its files")
                       : QCoreApplication::translate("Core", "Close %1 before updating its files")).arg(title);
    for (const auto& job : m_services.jobStore.jobs()) {
        if (job.id != ownJobId && isJobInProgress(job.status)
            && (job.entryId == entryId || (verify && job.parentEntryId == entryId)))
            return QCoreApplication::translate("Core", "%1 is busy - wait for its current task to finish").arg(title);
    }
    return {};
}

/**
 * Steam's "verify integrity of game files", for sources that download the game
 * themselves. The plugin runs its own download again into the existing install in
 * "update" mode, which checks every file against the source's manifests and fetches
 * only the ones that are missing or differ. The manifests are the source's current
 * ones, so a pending update is installed along the way.
 */
void InstallFacade::verifyGameFiles(const QString& entryId)
{
    const auto error = gameFileJobError(entryId, JobKind::Verify);
    if (!error.isEmpty()) {
        emit noticeRequested(error);
        return;
    }
    const LibraryGame game = *m_services.libraryStore.gameById(entryId);

    ISourcePlugin* plugin = m_services.pluginHost ? m_services.pluginHost->plugin(game.sourceId) : nullptr;
    if (!plugin) {
        emit noticeRequested(QCoreApplication::translate("Core", "Plugin not loaded: %1").arg(game.sourceId));
        return;
    }
    if (!m_services.pluginHost->pluginOwnsDownload(game.sourceId)) {
        emit noticeRequested(QCoreApplication::translate("Core", "This source can't verify game files"));
        return;
    }

    const CatalogEntry entry = entryForVerify(game);
    QString sourceRef = entry.steamAppId.isEmpty() ? entry.magnetUris.value(0) : entry.steamAppId;
    if (sourceRef.startsWith(QStringLiteral("steam://app/")))
        sourceRef = sourceRef.mid(QStringLiteral("steam://app/").size());
    if (sourceRef.isEmpty()) {
        emit noticeRequested(QCoreApplication::translate("Core", "No Steam App ID for %1").arg(game.title));
        return;
    }

    const QString libId = game.libraryId.isEmpty() ? m_services.settings.defaultLibraryId() : game.libraryId;
    const QString jobId = m_services.jobOrchestrator->startPluginOwnedDownload(entry, JobKind::Verify, libId);
    if (jobId.isEmpty()) {
        emit noticeRequested(QCoreApplication::translate("Core", "Could not start verifying %1")
                       .arg(game.title));
        return;
    }

    InstallContext ctx;
    ctx.jobId = jobId;
    ctx.entryId = game.id;
    ctx.sourceId = game.sourceId;
    ctx.title = entry.title;
    ctx.targetPath = game.installPath;
    ctx.downloadsPath = m_services.settings.resolvedDownloadsRoot(libId);
    const JobEntry* job = m_services.jobStore.jobById(jobId);
    ctx.downloadPath = job && !job->savePath.isEmpty()
                           ? job->savePath
                           : ctx.downloadsPath + QStringLiteral("/verify/") + game.id;
    ctx.magnetUri = sourceRef;
    ctx.uploadDate = entry.uploadDate;
    ctx.version = entry.version;
    ctx.steamAppId = entry.steamAppId;
    ctx.installKind = game.installKind;
    // "update" is the mode that has an owns_download plugin re-check files it already has.
    ctx.installMode = QStringLiteral("update");
    prepareGameFilesVerify(jobId, game, ctx);

    qInfo().noquote() << "[verify]" << game.id << "source" << game.sourceId << "addons"
                      << (ctx.selectedAddonIds.isEmpty()
                              ? QStringLiteral("(none)")
                              : ctx.selectedAddonIds.join(QLatin1Char(',')))
                      << "target" << ctx.targetPath;

    runOwnedDownload(plugin, ctx,
                     QCoreApplication::translate("Core", "Could not verify game files"));
}

void InstallFacade::runOwnedDownload(ISourcePlugin* plugin, const InstallContext& ctx,
                                      const QString& failText)
{
    const QString jobId = ctx.jobId;
    const QString entryId = ctx.entryId;
    m_services.pluginHost->runOwnedDownloadAsync(
        plugin, ctx,
        [this, jobId](const OwnedDownloadProgress& progress) {
            m_services.jobOrchestrator->reportPluginProgress(jobId, progress);
        },
        [this, jobId, entryId, failText](const InstallResult& result) {
            if (result.success) {
                // Depot downloads land Windows manifest paths as literal file names
                // ("Cities2_Data\foo"). Split them into real folders while they are fresh.
                if (!result.installPath.isEmpty())
                    healWindowsInstallLayout(result.installPath);
                m_services.jobOrchestrator->completePluginDownload(jobId, result.installPath);
                return;
            }
            restoreOnlineFixAfterVerify(jobId, entryId);
            m_services.jobOrchestrator->failPluginDownload(jobId,
                                                  result.error.isEmpty() ? failText : result.error);
        });
}

void InstallFacade::prepareGameFilesVerify(const QString& jobId, const LibraryGame& game,
                                            InstallContext& ctx)
{
    ctx.selectedAddonIds = installedAddonIds(game);
    // The plugin only re-embeds Online Fix once its run is done, so on a resume the files
    // still show how the user left it.
    const OnlineFixOverlayState fix = detectOnlineFixOverlay(game.installPath);
    if (fix.present && !fix.enabled)
        m_verifyKeepsOnlineFixOff.insert(jobId);
}

void InstallFacade::beginGameFilesVerifyCommit(const QString& jobId, const QString& entryId,
                                                const QString& sourceId)
{
    const LibraryGame* game = m_services.libraryStore.gameById(entryId);
    if (!game)
        return;
    // The commit rebuilds the DLC list from the catalog plus the session's selection.
    // Without one, DLC the catalog has not listed yet would be dropped from the library.
    m_services.installSessionService->beginInstallSession(entryId, jobId, sourceId, installedAddonIds(*game));
}

void InstallFacade::restoreOnlineFixAfterVerify(const QString& jobId, const QString& entryId)
{
    if (!m_verifyKeepsOnlineFixOff.remove(jobId))
        return;
    // The plugin embeds Online Fix again at the end of its run. Turn it back off if that
    // is how the user had it.
    const LibraryGame* game = m_services.libraryStore.gameById(entryId);
    if (game && detectOnlineFixOverlay(game->installPath).enabled)
        m_services.libraryFacade->setGameOnlineFixEnabled(entryId, false);
}

void InstallFacade::finishGameFilesVerify(const QString& jobId, const QString& entryId)
{
    // The session only carried the DLC selection into the commit. It is left open when
    // the catalog has no row for the game, so close it here.
    m_services.installSessionService->cancelEntry(entryId);
    restoreOnlineFixAfterVerify(jobId, entryId);
    m_services.libraryFacade->queueLibraryHealthRefresh(entryId);
    const LibraryGame* game = m_services.libraryStore.gameById(entryId);
    if (!game)
        return;
    const QString title = game->title;
    m_services.jobOrchestrator->setJobPhase(jobId, QStringLiteral("completed"),
                                   QStringLiteral("Files verified"));
    emit noticeRequested(QCoreApplication::translate("Core", "Files verified: %1").arg(title));
}

} // namespace arachnel::core
