#include "core_controller_impl.h"

#include <algorithm>

namespace arachnel::core {

namespace {

// Retry-install and manual-install both act on files that are already on disk.
// A download that finished leaves the job "completed"; if the install step then
// failed the job is "failed" with an install-failure detail - the downloaded
// files are still there either way. Gating these on "completed" alone is what
// made the folder button impossible to reach after a failed install, which is
// exactly when offerManualInstallForJob() tells the user to press it (#77).
bool jobHasInstallableFiles(const JobEntry& job)
{
    if (job.status == QStringLiteral("completed"))
        return true;
    return job.status == QStringLiteral("failed") && isJobInstallFailed(job.detail);
}

} // namespace

void InstallFacade::retryInstall(const QString& jobId)
{
    if (jobId.isEmpty())
        return;

    const JobEntry* job = m_services.jobStore.jobById(jobId);
    if (!job) {
        emit noticeRequested(QCoreApplication::translate("Core", "Download not found"));
        return;
    }
    if (!jobHasInstallableFiles(*job)) {
        emit noticeRequested(QCoreApplication::translate("Core", "Installation is only available for completed downloads"));
        return;
    }

    if (!job->parentEntryId.isEmpty()) {
        installDownloadedCatalogAddon(job->parentEntryId, job->entryId);
        return;
    }

    // A downloaded update is for a game that is already installed and playable: the
    // checks below would find nothing to do and return without applying it.
    if (!gameNeedsInstall(job->entryId) && job->kind != JobKind::Update) {
        for (const JobEntry& addonJob : m_services.jobStore.jobs()) {
            if (addonJob.parentEntryId != job->entryId)
                continue;
            if (isCatalogAddonInstalled(job->entryId, addonJob.entryId))
                continue;
            if (resolveAddonArtifactPath(job->entryId, addonJob.entryId).isEmpty())
                continue;
            installDownloadedCatalogAddon(job->entryId, addonJob.entryId);
            return;
        }

        const CatalogEntry* parent = m_services.catalogFacade.findCatalogEntry(job->entryId);
        if (parent) {
            for (const auto& addon : parent->addons) {
                if (isCatalogAddonInstalled(job->entryId, addon.id))
                    continue;
                if (!resolveAddonArtifactPath(job->entryId, addon.id).isEmpty()) {
                    installDownloadedCatalogAddon(job->entryId, addon.id);
                    return;
                }
            }

            bool pendingAddon = false;
            for (const auto& addon : parent->addons) {
                if (!isCatalogAddonInstalled(job->entryId, addon.id)) {
                    pendingAddon = true;
                    break;
                }
            }
            if (pendingAddon) {
                emit noticeRequested(QCoreApplication::translate("Core", "Add-on file not found"));
                return;
            }
        }

        if (m_services.libraryFacade->isEntryPlayable(job->entryId))
            return;

        // Install folder exists but launch is not ready — allow base game reinstall.
    }

    if (job->savePath.isEmpty() || !QDir(job->savePath).exists()) {
        emit noticeRequested(QCoreApplication::translate("Core", "Download files not found"));
        return;
    }

    const auto entry = resolveCatalogEntry(job->entryId, job->sourceId, job);
    if (!entry) {
        emit noticeRequested(QCoreApplication::translate("Core", "Could not find game to install"));
        return;
    }

    if (!hasInstallHandlerForPath(job->sourceId, job->savePath)) {
        offerManualInstallForJob(*job);
        return;
    }

    m_services.installSessionService->startPluginInstall(*entry, job->sourceId, job->savePath, job->kind, job->libraryId, job->id);
}

bool InstallFacade::canRetryJobInstall(const QString& jobId) const
{
    const JobEntry* job = m_services.jobStore.jobById(jobId);
    if (!job || !jobHasInstallableFiles(*job))
        return false;

    const auto addonReady = [this](const QString& gameId, const QString& addonId) {
        return !isCatalogAddonInstalled(gameId, addonId)
               && !resolveAddonArtifactPath(gameId, addonId).isEmpty();
    };
    if (!job->parentEntryId.isEmpty())
        return addonReady(job->parentEntryId, job->entryId);
    if (gameNeedsInstall(job->entryId) || job->kind == JobKind::Update)
        return !job->savePath.isEmpty() && QDir(job->savePath).exists();

    // The game itself is installed: retry only if an add-on is downloaded but not applied.
    if (isJobInstallFailed(job->detail)) {
        const QVector<JobEntry>& jobs = m_services.jobStore.jobs();
        return std::any_of(jobs.cbegin(), jobs.cend(), [&](const JobEntry& addonJob) {
            return addonJob.parentEntryId == job->entryId
                   && addonReady(job->entryId, addonJob.entryId);
        });
    }
    const CatalogEntry* parent = m_services.catalogFacade.findCatalogEntry(job->entryId);
    return parent
           && std::any_of(parent->addons.cbegin(), parent->addons.cend(),
                          [&](const CatalogComponent& addon) {
                              return addonReady(job->entryId, addon.id);
                          });
}

bool InstallFacade::canManualInstallJob(const QString& jobId) const
{
    const JobEntry* job = m_services.jobStore.jobById(jobId);
    if (!job || !jobHasInstallableFiles(*job))
        return false;
    if (!job->parentEntryId.isEmpty())
        return false;
    // An update no installer took is left in the downloads folder for the user to apply;
    // the game itself is installed, so gameNeedsInstall() alone would hide the way out.
    if (!gameNeedsInstall(job->entryId) && job->kind != JobKind::Update)
        return false;
    return !job->savePath.isEmpty() && QDir(job->savePath).exists();
}

// canManualInstallJob() stays a permanent escape hatch on the downloads list, but
// the game page should only push the user towards it when Arachnel genuinely has
// no way to install the download itself: no installer plugin claims the files, or
// the plugin that did claim them failed.
bool InstallFacade::jobNeedsManualInstall(const QString& jobId) const
{
    if (!canManualInstallJob(jobId))
        return false;
    const JobEntry* job = m_services.jobStore.jobById(jobId);
    if (!job)
        return false;
    if (isJobInstallFailed(job->detail) || job->status == QStringLiteral("failed"))
        return true;
    return !hasInstallHandlerForPath(job->sourceId, job->savePath);
}

void InstallFacade::openJobDownloadFolder(const QString& jobId)
{
    const JobEntry* job = m_services.jobStore.jobById(jobId);
    if (!job || job->savePath.isEmpty())
        return;
    QDesktopServices::openUrl(QUrl::fromLocalFile(job->savePath));
}

QString InstallFacade::browseInstallFolder(const QString& startPath)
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
        dialog->SetTitle(L"Choose game install folder");

        if (!startPath.isEmpty()) {
            IShellItem* folder = nullptr;
            QString folderPath = QFileInfo(startPath).isDir() ? startPath
                                                              : QFileInfo(startPath).absolutePath();
            folderPath = QDir::toNativeSeparators(folderPath);
            if (QDir(folderPath).exists()
                && SUCCEEDED(SHCreateItemFromParsingName(
                    reinterpret_cast<LPCWSTR>(folderPath.utf16()), nullptr,
                    IID_PPV_ARGS(&folder)))) {
                dialog->SetFolder(folder);
                folder->Release();
            }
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
        nullptr, QCoreApplication::translate("Core", "Choose game install folder"), startPath);
#endif
}

void InstallFacade::offerManualInstallForJob(const JobEntry& job)
{
    openJobDownloadFolder(job.id);
    emit noticeRequested(QCoreApplication::translate(
        "Core",
        "Automatic install is unavailable. Run the installer from the download folder that just "
        "opened, then press the folder button on this download (in Downloads, or on the game's "
        "page) and pick the folder you installed it into."));
}

void InstallFacade::confirmManualInstall(const QString& jobId)
{
    const JobEntry* job = m_services.jobStore.jobById(jobId);
    if (!job)
        return;

    if (job->savePath.isEmpty() || !QDir(job->savePath).exists()) {
        emit noticeRequested(QCoreApplication::translate("Core", "Download files not found"));
        return;
    }

    const QString installFolder = browseInstallFolder(job->savePath);
    if (installFolder.isEmpty())
        return;

    const QString executable = findGameExecutableInTree(installFolder);
    if (executable.isEmpty()) {
        emit noticeRequested(QCoreApplication::translate(
            "Core", "No game executable found in %1").arg(installFolder));
        return;
    }

    const auto entry = resolveCatalogEntry(job->entryId, job->sourceId, job);
    if (!entry) {
        emit noticeRequested(QCoreApplication::translate("Core", "Could not find game to install"));
        return;
    }

    const InstallKind kind = detectInstallKindForEntry(job->sourceId, job->savePath);
    m_services.installSessionService->commitInstalledCatalogGame(*entry, job->sourceId, job->savePath, job->libraryId, installFolder,
                               kind, jobId);
    m_services.libraryFacade->setGameExecutableOverride(job->entryId, executable);
    m_services.jobOrchestrator->setJobPhase(jobId, QStringLiteral("completed"),
                                   QCoreApplication::translate("Core", "Installed"));
    emit noticeRequested(QCoreApplication::translate("Core", "Manual install complete for %1").arg(entry->title));
}

void InstallFacade::clearFinishedJobs()
{
    m_services.jobOrchestrator->clearFinishedJobs();
}

} // namespace arachnel::core
