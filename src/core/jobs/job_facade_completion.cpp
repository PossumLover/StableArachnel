#include "core_controller_impl.h"

namespace arachnel::core {

void InstallFacade::onDownloadCompleted(const QString& jobId, const QString& entryId,
                                         const QString& sourceId, const QString& artifactPath,
                                         JobKind kind, const QString& libraryId)
{
    const JobEntry* job = m_services.jobStore.jobById(jobId);
    const bool owned = job && job->pluginDownload;
    if (!owned && job && !job->parentEntryId.isEmpty()) {
        completeAddonDownload(job->parentEntryId, entryId);
        return;
    }

    auto entry = resolveCatalogEntry(entryId, sourceId, job);
    if (!entry) {
        emit noticeRequested(QCoreApplication::translate("Core", "Could not find game to install: %1")
                          .arg(entryId));
        return;
    }

    if (owned)
        completeOwnedDownload(*entry, *job, jobId, entryId, sourceId, artifactPath, kind, libraryId);
    else
        completeExternalDownload(*entry, jobId, entryId, sourceId, artifactPath, kind, libraryId);
}

void InstallFacade::applyOwnedUpdateMarkers(CatalogEntry& entry, const JobEntry& job,
                                             const QString& entryId, const QString& sourceId)
{
    // Prefer job expected markers / merged cache over plugin->entryById
    // (CatalogEntry still crosses the DLL on API 4).
    if (!job.expectedVersion.isEmpty()
        && (entry.version.isEmpty() || job.expectedVersion > entry.version))
        entry.version = job.expectedVersion;
    if (!job.expectedUploadDate.isEmpty()
        && (entry.uploadDate.isEmpty() || job.expectedUploadDate > entry.uploadDate))
        entry.uploadDate = job.expectedUploadDate;
    if (entry.steamAppId.isEmpty() && !job.expectedSteamAppId.isEmpty())
        entry.steamAppId = job.expectedSteamAppId;

    const bool weakMarkers = entry.uploadDate.isEmpty() && entry.version.isEmpty();
    if (weakMarkers) {
        qWarning().noquote()
            << "[update-commit] weak remote markers for" << entryId
            << "source" << sourceId
            << "- committing without advancing version/uploadDate";
        emit noticeRequested(QCoreApplication::translate(
            "Core",
            "Update finished, but version info is incomplete. "
            "Refresh the catalog and update again if the chip stays."));
        if (m_services.catalogController && !sourceId.isEmpty())
            m_services.catalogController->requestCatalogLoad(sourceId);
    } else {
        qInfo().noquote()
            << "[update-commit]" << entryId
            << "version" << entry.version
            << "uploadDate" << entry.uploadDate;
    }
}

void InstallFacade::completeOwnedDownload(CatalogEntry& entry, const JobEntry& job,
                                           const QString& jobId, const QString& entryId,
                                           const QString& sourceId, const QString& artifactPath,
                                           JobKind kind, const QString& libraryId)
{
    if (kind == JobKind::Update)
        applyOwnedUpdateMarkers(entry, job, entryId, sourceId);

    if (kind == JobKind::Verify)
        beginGameFilesVerifyCommit(jobId, entryId, sourceId);
    m_services.installSessionService->completePluginDownload(
        entry, sourceId, job.savePath, libraryId, artifactPath, jobId);
    if (kind == JobKind::Verify)
        finishGameFilesVerify(jobId, entryId);
}

void InstallFacade::completeAddonDownload(const QString& parentEntryId, const QString& entryId)
{
    const CatalogEntry* parent = m_services.catalogFacade.findCatalogEntry(parentEntryId);
    if (!parent) {
        emit noticeRequested(QCoreApplication::translate("Core", "Game not found for add-on"));
        return;
    }
    if (!m_services.catalogFacade.findCatalogAddon(*parent, entryId)) {
        emit noticeRequested(QCoreApplication::translate("Core", "Add-on not found in catalog"));
        return;
    }
    m_services.installSessionService->advanceInstallSession(parentEntryId);
}

namespace {

bool artifactLandedInGame(const QString& artifact, const QString& root)
{
    if (artifact.isEmpty() || root.isEmpty())
        return false;
    const auto resolved = [](const QString& path) {
        const QFileInfo info(path);
        const QString canonical = info.canonicalFilePath();
        return QDir::cleanPath(canonical.isEmpty() ? info.absoluteFilePath() : canonical);
    };
#ifdef Q_OS_WIN
    constexpr Qt::CaseSensitivity cs = Qt::CaseInsensitive;
#else
    constexpr Qt::CaseSensitivity cs = Qt::CaseSensitive;
#endif
    const QString artifactPath = resolved(artifact);
    const QString rootPath = resolved(root);
    return artifactPath.compare(rootPath, cs) == 0
        || artifactPath.startsWith(rootPath + QLatin1Char('/'), cs);
}

} // namespace

void InstallFacade::completeExternalDownload(const CatalogEntry& entry, const QString& jobId,
                                              const QString& entryId, const QString& sourceId,
                                              const QString& artifactPath, JobKind kind,
                                              const QString& libraryId)
{
    InstallContext probeCtx;
    probeCtx.sourceId = sourceId;
    probeCtx.downloadPath = artifactPath;
    if (m_services.installAnalyzer
        && m_services.installAnalyzer->resolveDownload(probeCtx).installerPlugin) {
        const InstallKind detectedKind =
            detectInstallKindForEntry(sourceId, artifactPath);
        emit installKindDetected(entryId, detectedKind);
        m_services.installSessionService->startPluginInstall(entry, sourceId, artifactPath, kind, libraryId, jobId);
        return;
    }

    const LibraryGame* existing = m_services.libraryStore.gameById(entryId);
    const QString installPath =
        existing && !existing->installPath.isEmpty() ? existing->installPath
                                                     : QString();
    // Only a download that landed in the game folder is already applied. One in
    // the downloads folder that no installer took was never copied in: committing
    // it recorded the new version over the old files and then deleted the payload.
    // Treat it like a fresh install with no installer - offer a manual install.
    if (artifactLandedInGame(artifactPath, installPath)) {
        m_services.installSessionService->commitInstalledCatalogGame(entry, sourceId, artifactPath, libraryId, installPath,
                                   entry.installKind, jobId);
        return;
    }

    ensureLibraryPlaceholder(entry, libraryId);
    m_services.jobOrchestrator->setJobPhase(
        jobId, QStringLiteral("completed"),
        QCoreApplication::translate("Core", "Download complete - install manually"));
}

void InstallFacade::onDownloadFailed(const QString& jobId, const QString& error)
{
    if (retryAddonWithSiblingVersion(jobId, error))
        return;
    if (const JobEntry* job = m_services.jobStore.jobById(jobId); job && job->pluginDownload)
        m_services.libraryFacade->queueLibraryHealthRefresh(job->entryId);
    emit noticeRequested(QCoreApplication::translate("Core", "Download error: %1").arg(error));
}

} // namespace arachnel::core
