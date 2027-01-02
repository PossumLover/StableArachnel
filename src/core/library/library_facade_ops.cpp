#include "refix_install.h"
#include "catalog_facade.h"
#include "library_facade.h"
#include "steam_api_mode.h"
#include "compatibility_plan.h"

#include "job_store.h"
#include "desktop_shortcut_service.h"
#include "game_launch_target.h"
#include "game_update_service.h"
#include "launch_controller.h"
#include "launch_resolver.h"
#include "library_controller.h"
#include "library_store.h"
#include "online_fix_overlay.h"
#include "online_fix_package.h"
#include "plugin_host.h"
#include "runtime_dependency_service.h"
#include "settings_store.h"
#include "source_plugin_model.h"
#include "steam_shortcut_service.h"
#include "vr_service.h"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QStandardPaths>
#include <QtConcurrent>
#include <optional>
#if defined(Q_OS_WIN)
#include <objbase.h>
#include <shobjidl.h>
#else
#include <QFileDialog>
#endif

namespace arachnel::core {

namespace {

QString scanSummary(int added, const LibraryController::ScanReport& report)
{
    QStringList lines;
    if (added > 0)
        lines << QCoreApplication::translate("Core", "Found %1 game(s) on disk").arg(added);
    else if (report.scanned > 0)
        lines << QCoreApplication::translate("Core", "No new games found on disk");
    else if (!report.inaccessible)
        lines << QCoreApplication::translate("Core", "Add a drive in Settings → Storage first.");
    if (report.skipped)
        lines << QCoreApplication::translate("Core", "Already in your library: %1").arg(report.skipped);
    if (report.inaccessible)
        lines << QCoreApplication::translate("Core", "Could not access %1 storage location(s).")
                     .arg(report.inaccessible);
    if (report.unavailable)
        lines << QCoreApplication::translate("Core", "Game folder or executable unavailable: %1")
                     .arg(report.unavailable);
    return lines.join(QStringLiteral(" · "));
}

std::optional<SteamApiMode> requestedMode(const QString& mode, const QUrl& dll)
{
    if (!dll.isEmpty() && (mode != QStringLiteral("offline") || !dll.isLocalFile()))
        return std::nullopt;
    if (mode == QStringLiteral("uc-online2"))
        return SteamApiMode::UcOnline2;
    if (mode == QStringLiteral("offline"))
        return SteamApiMode::Offline;
    if (mode == QStringLiteral("original") || mode == QStringLiteral("online-fix"))
        return SteamApiMode::Original;
    return std::nullopt;
}

QString resolveBrowseStartDir(const QString& currentPath, const QString& preferredDir)
{
    const auto existingDir = [](const QString& path) -> QString {
        if (path.isEmpty())
            return {};
        const QFileInfo fi(path);
        if (fi.isDir() && fi.exists())
            return QDir::toNativeSeparators(fi.absoluteFilePath());
        if (fi.isFile() && fi.exists())
            return QDir::toNativeSeparators(fi.absolutePath());
        const QString parent = QDir::toNativeSeparators(fi.absolutePath());
        if (!parent.isEmpty() && QFileInfo(parent).isDir())
            return parent;
        return {};
    };

    if (const QString fromCurrent = existingDir(currentPath); !fromCurrent.isEmpty())
        return fromCurrent;
    if (const QString fromPreferred = existingDir(preferredDir); !fromPreferred.isEmpty())
        return fromPreferred;
    return {};
}

#if defined(Q_OS_WIN)
void setDialogStartFolder(IFileDialog* dialog, const QString& folderPath)
{
    if (!dialog || folderPath.isEmpty())
        return;
    IShellItem* folder = nullptr;
    if (FAILED(SHCreateItemFromParsingName(reinterpret_cast<LPCWSTR>(folderPath.utf16()),
                                           nullptr, IID_PPV_ARGS(&folder)))) {
        return;
    }
    // Both: SetDefaultFolder alone loses to the last-used folder; SetFolder forces it.
    dialog->SetDefaultFolder(folder);
    dialog->SetFolder(folder);
    folder->Release();
}
#endif

} // namespace

void LibraryFacade::setGamePlayStatus(const QString& gameId, const QString& status)
{
    m_services.libraryStore.setPlayStatus(gameId, status);
    if (const auto* game = m_services.libraryStore.gameById(gameId))
        m_services.library.replaceGame(*game);
}

QString LibraryFacade::browseGameExecutable(const QString& currentPath,
                                             const QString& preferredDir)
{
    const QString startDir = resolveBrowseStartDir(currentPath, preferredDir);
#if defined(Q_OS_WIN)
    QString path;
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    const bool comOwned = hr == S_OK;

    IFileOpenDialog* dialog = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_ALL,
                                   IID_PPV_ARGS(&dialog)))) {
        const COMDLG_FILTERSPEC filters[] = {
            {L"Executables (*.exe)", L"*.exe"},
            {L"All files (*.*)", L"*.*"},
        };
        dialog->SetFileTypes(2, filters);
        dialog->SetTitle(L"Choose game executable");
        setDialogStartFolder(dialog, startDir);

        const QFileInfo currentInfo(currentPath);
        if (currentInfo.isFile() && currentInfo.exists())
            dialog->SetFileName(reinterpret_cast<LPCWSTR>(currentInfo.fileName().utf16()));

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
    const QString start =
        !startDir.isEmpty()
            ? startDir
            : QStandardPaths::writableLocation(QStandardPaths::HomeLocation);
    return QFileDialog::getOpenFileName(
        nullptr, QCoreApplication::translate("Core", "Choose game executable"), start,
        QCoreApplication::translate("Core", "Executables (*.exe *.sh *.x86_64);;All files (*)"));
#endif
}

void LibraryFacade::openGameFolder(const QString& gameId)
{
    const LibraryGame* game = m_services.libraryStore.gameById(gameId);
    if (!game) {
        emit noticeRequested(QCoreApplication::translate("Core", "Game not found"));
        return;
    }
    const QFileInfo folder(game->installPath);
    if (game->installPath.isEmpty() || !folder.isDir()) {
        emit noticeRequested(QCoreApplication::translate("Core", "Game folder not found"));
        return;
    }
    if (!QDesktopServices::openUrl(QUrl::fromLocalFile(folder.absoluteFilePath())))
        emit noticeRequested(QCoreApplication::translate("Core", "Could not open game folder"));
}

void LibraryFacade::removeGame(const QString& gameId, bool deleteFiles)
{
    if (m_services.libraryController)
        m_services.libraryController->removeGame(gameId, deleteFiles);
}

void LibraryFacade::scanInstalledGames()
{
    if (m_scanningInstalledGames)
        return;
    auto* controller = m_services.libraryController;
    auto input = controller ? controller->scanInput() : LibraryController::ScanInput{};
    if (!input.report) {
        const QString message = controller
            ? QCoreApplication::translate("Core", "Startup scan in progress. Try again shortly.")
            : QCoreApplication::translate("Core", "Library scan unavailable.");
        emit installedGamesScanFinished(0, 0, 0, message);
        emit noticeRequested(message);
        return;
    }

    m_scanningInstalledGames = true;
    emit installedGamesScanStarted();
    using Candidates = QVector<LibraryController::ScanCandidate>;
    auto* watcher = new QFutureWatcher<Candidates>(this);
    connect(watcher, &QFutureWatcher<Candidates>::finished, this,
            [this, watcher, report = input.report]() mutable {
        watcher->deleteLater();
        int added = 0;
        QString message;
        if (watcher->isCanceled() || !m_services.libraryController) {
            message = QCoreApplication::translate("Core", "Could not complete the library scan.");
        } else {
            added = m_services.libraryController->commitScanCandidates(watcher->result(), report.get());
            if (added > 0 && m_services.gameUpdates)
                m_services.gameUpdates->recalculateLibraryUpdates(false);
            message = scanSummary(added, *report);
        }
        const auto summary = *report;
        report.reset();
        m_scanningInstalledGames = false;
        emit installedGamesScanFinished(added, summary.skipped, summary.inaccessible, message);
        emit noticeRequested(message);
    });
    watcher->setFuture(QtConcurrent::run(&LibraryController::discoverInstallCandidates, std::move(input)));
}

GameLaunchTarget LibraryFacade::resolveShortcutTarget(const LibraryGame& game) const
{
    LaunchInfo info;
    if (m_services.pluginHost) {
        if (ISourcePlugin* plugin = m_services.pluginHost->plugin(game.sourceId))
            info = plugin->launchInfo(game);
    }
    return resolveGameLaunchTarget(game, info, m_services.settings);
}

void LibraryFacade::createGameDesktopShortcut(const QString& gameId)
{
#if !defined(Q_OS_WIN) && !defined(Q_OS_LINUX)
    emit noticeRequested(QCoreApplication::translate("Core", "Shortcuts are not supported on this platform"));
    return;
#else
    const LibraryGame* game = m_services.libraryStore.gameById(gameId);
    if (!game) {
        emit noticeRequested(QCoreApplication::translate("Core", "Game not found"));
        return;
    }
    const GameLaunchTarget target = resolveShortcutTarget(*game);
    if (target.executable.isEmpty()) {
        emit noticeRequested(QCoreApplication::translate("Core", "Executable not found for %1").arg(game->title));
        return;
    }
    const QString desktop = QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
    if (desktop.isEmpty()) {
        emit noticeRequested(QCoreApplication::translate("Core", "Desktop folder not found"));
        return;
    }
#if defined(Q_OS_WIN)
    const QString ext = QStringLiteral(".lnk");
#else
    const QString ext = QStringLiteral(".desktop");
#endif
    const QString linkPath =
        desktop + QLatin1Char('/') + sanitizeShortcutFileName(target.title) + ext;
    QString error;
    if (!createOsShortcut(linkPath, target, &error)) {
        emit noticeRequested(error.isEmpty()
                       ? QCoreApplication::translate("Core", "Failed to create desktop shortcut")
                       : error);
        return;
    }
    emit noticeRequested(QCoreApplication::translate("Core", "Desktop shortcut created"));
#endif
}

void LibraryFacade::createGameStartMenuShortcut(const QString& gameId)
{
#if !defined(Q_OS_WIN) && !defined(Q_OS_LINUX)
    emit noticeRequested(QCoreApplication::translate("Core", "Shortcuts are not supported on this platform"));
    return;
#else
    const LibraryGame* game = m_services.libraryStore.gameById(gameId);
    if (!game) {
        emit noticeRequested(QCoreApplication::translate("Core", "Game not found"));
        return;
    }
    const GameLaunchTarget target = resolveShortcutTarget(*game);
    if (target.executable.isEmpty()) {
        emit noticeRequested(QCoreApplication::translate("Core", "Executable not found for %1").arg(game->title));
        return;
    }
    const QString startMenu =
        QStandardPaths::writableLocation(QStandardPaths::ApplicationsLocation)
        + QStringLiteral("/Arachnel Games");
#if defined(Q_OS_WIN)
    const QString ext = QStringLiteral(".lnk");
#else
    const QString ext = QStringLiteral(".desktop");
#endif
    const QString linkPath =
        startMenu + QLatin1Char('/') + sanitizeShortcutFileName(target.title) + ext;
    QString error;
    if (!createOsShortcut(linkPath, target, &error)) {
        emit noticeRequested(error.isEmpty()
                       ? QCoreApplication::translate("Core", "Failed to create Start menu shortcut")
                       : error);
        return;
    }
    emit noticeRequested(QCoreApplication::translate("Core", "Start menu shortcut created"));
#endif
}

void LibraryFacade::addGameToSteam(const QString& gameId)
{
#if !defined(Q_OS_WIN) && !defined(Q_OS_LINUX)
    emit noticeRequested(QCoreApplication::translate("Core", "Adding to Steam is not supported on this platform"));
    return;
#else
    const LibraryGame* game = m_services.libraryStore.gameById(gameId);
    if (!game) {
        emit noticeRequested(QCoreApplication::translate("Core", "Game not found"));
        return;
    }
    const GameLaunchTarget target = resolveShortcutTarget(*game);
    if (target.executable.isEmpty()) {
        emit noticeRequested(QCoreApplication::translate("Core", "Executable not found for %1").arg(game->title));
        return;
    }

    SteamShortcutRequest req;
    req.target = target;
    req.steamAppId = game->steamAppId;
    const auto options = m_services.launchController ? m_services.launchController->availableLaunchOptions(game->id) : QVector<GameLaunchOption>{};
    const auto vrDetection = detectVrGame(game->installPath, target.executable, game->genres, game->title, options, game->selectedLaunchOptionId, target.arguments);
    req.openVr = vrDetection.isCurrentLaunchVr || (vrDetection.vrMode == VrMode::VrOnly);
    if (game->coverUrl.startsWith(QStringLiteral("file:")))
        req.coverFileUrl = game->coverUrl;

    const SteamShortcutResult result = addOrUpdateSteamShortcut(req);
    if (!result.ok) {
        QString message = result.error;
        if (message == QLatin1String("Steam userdata not found"))
            message = QCoreApplication::translate("Core", "Steam userdata not found");
        else if (message == QLatin1String("Executable not found"))
            message = QCoreApplication::translate("Core", "Executable not found for %1").arg(game->title);
        else if (message == QLatin1String("Could not parse shortcuts.vdf"))
            message = QCoreApplication::translate("Core", "Could not parse Steam shortcuts.vdf");
        else if (message == QLatin1String("Could not read shortcuts.vdf"))
            message = QCoreApplication::translate("Core", "Could not read Steam shortcuts.vdf");
        else if (message == QLatin1String("Could not write shortcuts.vdf"))
            message = QCoreApplication::translate("Core", "Could not write Steam shortcuts.vdf");
        emit noticeRequested(message);
        return;
    }
    emit noticeRequested(QCoreApplication::translate(
        "Core", "Added to Steam. Restart Steam to see the game and artwork."));
#endif
}

QVariantMap LibraryFacade::gameRuntimeContainerInfo(const QString& gameId) const
{
#if !defined(Q_OS_LINUX)
    (void)gameId;
    return {};
#else
    if (gameId.trimmed().isEmpty() || !m_runtimeDependencyService)
        return {};

    RuntimeEnsureRequest request;
    request.gameId = gameId;
    if (const LibraryGame* game = m_services.library.gameById(gameId)) {
        request.steamAppId = game->steamAppId;
        request.title = game->title;
        request.installPath = game->installPath;
        request.protonId = game->protonId;
    }
    if (request.steamAppId.isEmpty()) {
        if (const CatalogEntry* entry = m_services.catalogFacade.findCatalogEntry(gameId))
            request.steamAppId = entry->steamAppId;
    }
    return m_runtimeDependencyService->containerInfoForGame(request);
#endif
}

void LibraryFacade::openGameRuntimeContainer(const QString& gameId)
{
#if !defined(Q_OS_LINUX)
    (void)gameId;
#else
    if (gameId.trimmed().isEmpty() || !m_runtimeDependencyService)
        return;
    RuntimeEnsureRequest request;
    request.gameId = gameId;
    if (const LibraryGame* game = m_services.library.gameById(gameId)) {
        request.steamAppId = game->steamAppId;
        request.title = game->title;
        request.installPath = game->installPath;
        request.protonId = game->protonId;
    }
    const QVariantMap info = m_runtimeDependencyService->containerInfoForGame(request);
    const QString path = info.value(QStringLiteral("containerPath")).toString();
    if (path.isEmpty())
        return;
    QDir().mkpath(path);
    QDesktopServices::openUrl(QUrl::fromLocalFile(path));
#endif
}

void LibraryFacade::toggleBookmark(const QString& entryId)
{
    const QString id = entryId.trimmed();
    if (id.isEmpty())
        return;
    const QVariantMap info = m_services.libraryController ? m_services.libraryController->entryDetails(id) : QVariantMap{};
    const QString title = info.value(QStringLiteral("title")).toString();
    const QString coverUrl = info.value(QStringLiteral("coverUrl")).toString();
    QString sourceName = info.value(QStringLiteral("sourceName")).toString();
    if (sourceName.isEmpty())
        sourceName = info.value(QStringLiteral("sourceId")).toString();
    m_services.settings.toggleBookmark(id, title, coverUrl, sourceName);
}

bool LibraryFacade::isEntryPlayable(const QString& entryId) const
{
    return m_services.libraryController && m_services.libraryController->isEntryPlayable(entryId);
}

void LibraryFacade::setGameAutoUpdate(const QString& entryId, bool enabled)
{
    if (m_services.libraryController)
        m_services.libraryController->setGameAutoUpdate(entryId, enabled);
}

void LibraryFacade::setGameForceVrFloor(const QString& entryId, bool enabled)
{
    if (m_services.libraryController)
        m_services.libraryController->setGameForceVrFloor(entryId, enabled);
}

void LibraryFacade::setGameLaunchArgs(const QString& entryId, const QString& args)
{
    if (m_services.libraryController)
        m_services.libraryController->setGameLaunchArgs(entryId, args);
}

void LibraryFacade::setGameExecutableOverride(const QString& entryId, const QString& path)
{
    if (m_services.libraryController)
        m_services.libraryController->setGameExecutableOverride(entryId, path);
}

void LibraryFacade::setGameProtonId(const QString& entryId, const QString& protonId)
{
    const QString normalized = protonId.trimmed();

    const LibraryGame* existing = m_services.libraryStore.gameById(entryId);
    if (existing) {
        LibraryGame game = *existing;
        if (game.protonId == normalized)
            return;
        game.protonId = normalized;
        m_services.libraryStore.upsertGame(game);
        syncLibraryFromStore();
        return;
    }

    const CatalogEntry* catalogEntry = m_services.catalogFacade.findCatalogEntry(entryId);
    if (!catalogEntry)
        return;

    LibraryGame game;
    game.id = catalogEntry->id;
    game.title = catalogEntry->title;
    game.coverUrl = catalogEntry->coverUrl;
    game.sourceId = catalogEntry->sourceId;
    game.sourceName = m_services.sources.nameForId(catalogEntry->sourceId);
    game.version = catalogEntry->version;
    game.description = catalogEntry->description;
    game.genres = catalogEntry->genres;
    game.drmFlagged = catalogEntry->hasDrm;
    game.sizeLabel = catalogEntry->sizeLabel;
    game.installKind = catalogEntry->installKind;
    game.uploadDate = catalogEntry->uploadDate;
    game.magnetUri = catalogEntry->magnetUris.value(0);
    game.libraryId = m_services.settings.defaultLibraryId();
    game.protonId = normalized;
    m_services.libraryStore.upsertGame(game);
    syncLibraryFromStore();
}

void LibraryFacade::setGameArtituxMode(const QString& entryId, const QString& mode)
{
    if (m_services.libraryController)
        m_services.libraryController->setGameArtituxMode(entryId, mode);
}

void LibraryFacade::setGameUnsteamEnabled(const QString& entryId, bool enabled)
{
    if (m_services.libraryController) {
        m_services.libraryController->setGameUnsteamEnabled(entryId, enabled);
        queueLibraryHealthRefresh(entryId);
    }
}

void LibraryFacade::setGameCompatibilityMode(const QString& entryId, const QString& mode, const QUrl& dll)
{
    if (!m_services.libraryController)
        return;
    m_services.libraryController->invalidateInstallProbe(entryId);
    const auto details = m_services.libraryController->entryDetails(entryId);
    if (applyCompatibility(entryId, mode, dll, details))
        rememberAutomaticMode(entryId, mode == "automatic");
}

bool LibraryFacade::prepareAutomaticCompatibility(const QString& entryId, QString& summary)
{
    const auto* game = m_services.libraryStore.gameById(entryId);
    if (!game || !m_services.libraryController || realSteamAppId(*game).isEmpty())
        return true;
    m_services.libraryController->invalidateInstallProbe(entryId);
    const auto details = m_services.libraryController->entryDetails(entryId);
    if (!details.value("automaticMode").toBool())
        return true;
    const auto target = details.value("automaticTarget").toString();
    const auto reason = details.value("automaticReason").toString();
    if (reason == "exhausted") {
        summary = QCoreApplication::translate("CompatibilityAdvice",
            "All available modes were marked as failed. Select a mode manually or reset a test result.");
        emit noticeRequested(summary);
        return false;
    }
    if (!applyCompatibility(entryId, QStringLiteral("automatic"), {}, details)) {
        summary = QStringLiteral("[Compatibility files] ") + QCoreApplication::translate("CompatibilityAdvice",
            "Automatic setup failed. Check the selected executable and compatibility files in Game settings.");
        return false;
    }
    rememberAutomaticMode(entryId, true);
    summary = QStringLiteral("Automatic: %1 (%2)").arg(target, reason);
    return true;
}

bool LibraryFacade::applyCompatibility(const QString& entryId, const QString& selection, const QUrl& dll,
                                       const QVariantMap& details)
{
    const auto* game = m_services.libraryStore.gameById(entryId);
    if (!game)
        return false;
    if (inspectReFix(*game).present()) {
        emit noticeRequested(reFixRemovalNotice());
        return false;
    }
    const auto mode = selection == "automatic" ? details.value("automaticTarget").toString() : selection;
    const auto target = requestedMode(mode, dll);
    if (!target)
        return false;
    if (runningGameId() == entryId || runtimeSetupGameId() == entryId
        || m_services.jobStore.entryHasActiveJob(entryId)) {
        emit noticeRequested(QCoreApplication::translate("arachnel::core::CoreController",
            "Close the game and wait for its current task to finish."));
        return false;
    }
    if (details.value(QStringLiteral("compatibilityMode")).toString() == mode && dll.isEmpty())
        return true;
    const QString installPath = game->installPath;
    QString executable = game->executableOverride.isEmpty()
        ? details.value(QStringLiteral("defaultExecutable")).toString() : game->executableOverride;
    if (!executable.isEmpty() && QDir::isRelativePath(executable))
        executable = QDir(installPath).filePath(executable);
    const QString replacement = dll.isEmpty() ? bundledSteamApiDll(*target, executable) : dll.toLocalFile();
    const auto previousPhoton = m_services.libraryStore.photonConfig(*game);
    auto photon = previousPhoton;
    const auto installedOptions = ucOptions(installPath);
    if (installedOptions && (!ucPhotonConfigEmpty(previousPhoton) || !ucPhotonConfigEmpty(installedOptions->photon)))
        photon = ucPhotonPreferenceForInstall(previousPhoton, installedOptions->photon);
    const QString error = changeSteamApiMode(installPath, executable, realSteamAppId(*game),
                                             replacement, *target, m_services.libraryStore.eosConfig(*game),
                                             photon);
    if (error.isEmpty() && installedOptions && photon != previousPhoton)
        m_services.libraryStore.setPhotonConfig(*game, photon);
    if (error.isEmpty() && *target == SteamApiMode::Original) {
        const auto overlay = detectOnlineFixOverlay(installPath);
        const bool enableOnlineFix = mode == QStringLiteral("online-fix");
        if (overlay.present && overlay.enabled != enableOnlineFix)
            m_services.libraryController->setGameOnlineFixEnabled(entryId, enableOnlineFix);
    }
    m_services.libraryController->invalidateInstallProbe(entryId);
    queueLibraryHealthRefresh(entryId);
    if (!error.isEmpty()) {
        emit noticeRequested(error);
        return false;
    }
    const auto actual = m_services.libraryController->entryDetails(entryId).value("compatibilityMode");
    if (actual.toString() == mode)
        return true;
    emit noticeRequested(QCoreApplication::translate("CompatibilityAdvice",
        "Sprout could not activate the selected mode. Check the installed files."));
    return false;
}

void LibraryFacade::setGameOnlineFixEnabled(const QString& entryId, bool enabled)
{
    if (m_services.libraryController) {
        m_services.libraryController->setGameOnlineFixEnabled(entryId, enabled);
        queueLibraryHealthRefresh(entryId);
    }
}

void LibraryFacade::importGameOnlineFixPackage(const QString& entryId, const QUrl& folder)
{
    if (!folder.isLocalFile()) {
        emit noticeRequested(QCoreApplication::translate("arachnel::core::CoreController", "Choose a local folder containing the extracted package."));
        return;
    }
    changeGameOnlineFixPackage(entryId, folder.toLocalFile(), false);
}

void LibraryFacade::restoreGameOnlineFixPackage(const QString& entryId)
{
    changeGameOnlineFixPackage(entryId, {}, true);
}

void LibraryFacade::changeGameOnlineFixPackage(const QString& entryId, const QString& folder,
                                               bool restore)
{
    const LibraryGame* game = m_services.libraryStore.gameById(entryId);
    if (game && inspectReFix(*game).present()) {
        emit noticeRequested(reFixRemovalNotice());
        return;
    }
    if (!game || game->installPath.isEmpty() || !QFileInfo(game->installPath).isDir()) {
        emit noticeRequested(QCoreApplication::translate("arachnel::core::CoreController", "The game installation is unavailable."));
        return;
    }
    if (runningGameId() == entryId || (m_runtimeSetupInProgress && runtimeSetupGameId() == entryId)
        || m_services.jobStore.entryHasActiveJob(entryId)) {
        emit noticeRequested(QCoreApplication::translate("arachnel::core::CoreController", "Close the game and wait for its current task to finish."));
        return;
    }
    if (installedSteamApiMode(game->installPath) != SteamApiMode::Original) {
        emit noticeRequested(QCoreApplication::translate("OfflineMode",
            "Select Original files before changing the Online Fix package."));
        return;
    }
    const QString result = restore ? restoreOnlineFixPackage(game->installPath)
        : importOnlineFixPackage(game->installPath, realSteamAppId(*game), folder);
    if (result.isEmpty())
        rememberAutomaticMode(entryId, false);
    m_services.libraryController->invalidateInstallProbe(entryId);
    queueLibraryHealthRefresh(entryId);
    emit noticeRequested(result.isEmpty() ? (restore ? QCoreApplication::translate("arachnel::core::CoreController", "Restored the files from before the import.")
                                           : QCoreApplication::translate("arachnel::core::CoreController", "Imported the Online Fix package."))
                                : result);
}

void LibraryFacade::switchGameToSteamFix(const QString& entryId)
{
    if (m_services.libraryController) {
        m_services.libraryController->switchGameToSteamFix(entryId);
        queueLibraryHealthRefresh(entryId);
    }
}

void LibraryFacade::setGameSteamOverlayForced(const QString& entryId, bool forced)
{
    if (runningGameId() == entryId || runtimeSetupGameId() == entryId
        || m_services.jobStore.entryHasActiveJob(entryId)) {
        emit noticeRequested(QCoreApplication::translate("arachnel::core::CoreController",
            "Close the game and wait for its current task to finish."));
        return;
    }
    if (m_services.libraryController)
        m_services.libraryController->setGameSteamOverlayForced(entryId, forced);
}

bool LibraryFacade::setGameUcSettings(const QString& entryId, const QVariantMap& config)
{
    if (runningGameId() == entryId || runtimeSetupGameId() == entryId
        || m_services.jobStore.entryHasActiveJob(entryId)) {
        emit noticeRequested(QCoreApplication::translate("arachnel::core::CoreController",
            "Close the game and wait for its current task to finish."));
        return false;
    }
    if (!m_services.libraryController)
        return false;
    const auto* game = m_services.libraryStore.gameById(entryId);
    if (!game || inspectReFix(*game).present())
        return false;
    if (config.contains(QStringLiteral("realFriendGame"))) {
        if (!setUcRealFriendGame(game->installPath, config.value(QStringLiteral("realFriendGame")).toBool())) {
            emit noticeRequested(QCoreApplication::translate("Core", "Could not update RealFriendGame."));
            return false;
        }
        m_services.libraryController->invalidateInstallProbe(entryId);
        return true;
    }
    if (config.contains(QStringLiteral("listInstalledDlc"))) {
        if (!setUcInstalledDlc(*game, config.value(QStringLiteral("listInstalledDlc")).toBool())) {
            emit noticeRequested(QCoreApplication::translate("Core", "Could not update the installed DLC list."));
            return false;
        }
        m_services.libraryController->invalidateInstallProbe(entryId);
        return true;
    }
    if (config.contains(QStringLiteral("photon"))
        || config.contains(QStringLiteral("realtimeAppId"))
        || config.contains(QStringLiteral("voiceAppId"))
        || config.contains(QStringLiteral("fusionAppId"))
        || config.contains(QStringLiteral("nickname"))
        || config.contains(QStringLiteral("localMode"))
        || config.contains(QStringLiteral("boltKeepGameApp"))
        || config.contains(QStringLiteral("mode"))) {
        const auto photon = ucPhotonConfigFromMap(config);
        if (config.contains(QStringLiteral("mode")) && !photon.mode) {
            emit noticeRequested(QCoreApplication::translate("Core", "Invalid Photon mode."));
            return false;
        }
        const auto error = ucPhotonValidationError(photon);
        if (!error.isEmpty()) {
            emit noticeRequested(error);
            return false;
        }
        return m_services.libraryController->setGameUcPhotonConfig(entryId, photon);
    }
    auto eos = ucEosConfigFromMap(config);
    const auto savedEos = m_services.libraryStore.eosConfig(*game);
    const auto installedOptions = ucOptions(game->installPath);
    if (!config.contains(QStringLiteral("clientSecret"))) {
        eos.clientSecret = installedOptions && !installedOptions->eos.clientSecret.isEmpty()
            ? installedOptions->eos.clientSecret : savedEos.clientSecret;
    }
    if (!config.contains(QStringLiteral("steamAccounts"))) {
        eos.steamAccounts = installedOptions && installedOptions->eos.disableSteamAccounts
            ? false : savedEos.steamAccounts || (installedOptions && installedOptions->eos.steamAccounts);
    }
    if (!config.contains(QStringLiteral("anonAuth")))
        eos.anonAuth = installedOptions ? installedOptions->eos.anonAuth : savedEos.anonAuth;
    const auto error = ucEosLengthError(eos);
    if (!error.isEmpty()) {
        emit noticeRequested(error);
        return false;
    }
    return m_services.libraryController->setGameUcEosConfig(entryId, eos);
}

void LibraryFacade::setGameAddonEnabled(const QString& entryId, const QString& addonId,
                                         bool enabled)
{
    if (m_services.libraryController)
        m_services.libraryController->setGameAddonEnabled(entryId, addonId, enabled);
}

} // namespace arachnel::core
