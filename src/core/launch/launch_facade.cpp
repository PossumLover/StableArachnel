#include "catalog_facade.h"
#include "library_facade.h"

#include "achievement_service.h"
#include "game_metadata_service.h"
#include "launch_controller.h"
#include "launch_resolver.h"
#include "library_controller.h"
#include "library_store.h"
#include "proton_manager.h"
#include "runtime_dependency_service.h"
#include "settings_store.h"

#include <QClipboard>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QHash>
#include <QStandardPaths>
#include <QTimer>
#include <QtConcurrent>
#if defined(Q_OS_WIN)
#include <objbase.h>
#include <shobjidl.h>
#else
#include <QFileDialog>
#endif

namespace arachnel::core {
namespace {

QVariantList launchOptionList(const QVector<GameLaunchOption>& options)
{
    QVariantList out;
    out.reserve(options.size());
    for (const auto& opt : options) {
        out.append(QVariantMap{
            {QStringLiteral("id"), opt.id},
            {QStringLiteral("title"), opt.title},
            {QStringLiteral("executable"), opt.executable},
            {QStringLiteral("workingDirectory"), opt.workingDirectory},
            {QStringLiteral("arguments"), opt.arguments},
            {QStringLiteral("type"), opt.type},
            {QStringLiteral("isDefault"), opt.isDefault},
        });
    }
    return out;
}

} // namespace

void LibraryFacade::touchLastPlayed(const QString& gameId)
{
    if (gameId.isEmpty())
        return;

    const LibraryGame* existing = m_services.libraryStore.gameById(gameId);
    if (!existing)
        return;

    LibraryGame game = *existing;
    game.lastPlayedAt = QDateTime::currentDateTime().toString(Qt::ISODate);
    m_services.libraryStore.upsertGame(game);
    enrichLibraryGameCover(game);
    // Do not beginResetModel() here - launch/stop run from QML Button onClicked.
    if (!m_services.library.replaceGame(game))
        syncLibraryFromStore();
}

bool LibraryFacade::launchPendingForMods() const
{
    return m_services.launchController && m_services.launchController->launchPending();
}

void LibraryFacade::launchGame(const QString& gameId, const QString& optionId)
{
    const auto* game = m_services.libraryStore.gameById(gameId);
    if (game && m_hooks.sourceUpdating(game->sourceId)) {
        emit noticeRequested(QCoreApplication::translate("Core", "This game's source is updating. Try Play again in a moment."));
        return;
    }
    if (m_services.launchController)
        m_services.launchController->launchGame(gameId, optionId);
}

void LibraryFacade::refreshGameAchievements(const QString& gameId, bool force)
{
    refreshGameAchievementsForSession(gameId, force, gameRunning() && runningGameId() == gameId);
}

void LibraryFacade::refreshGameAchievementsForSession(const QString& gameId, bool force, bool notifyUnlocks)
{
    const auto* game = m_services.libraryStore.gameById(gameId);
    if (!game || !m_achievements || game->installPath.isEmpty())
        return;
    // The stored id (or steam-<id>) covers Steam installs. entryDetails() is only the
    // fallback: it rebuilds the whole details map, probing the install for Online Fix,
    // Unsteam and Steamless and resolving the executable, and its 4 s probe cache never
    // survives the 15 s gap between polls - so every poll, and the final refresh when
    // a game exits, re-walked the install on the GUI thread (a visible freeze from an HDD).
    QString appId = realSteamAppId(*game);
    if (appId.isEmpty()) {
        // Games without a stored id (FreeTP and other non-Steam sources) would still pay
        // for entryDetails() on every poll. Their id comes from the catalog and does not
        // change while Sprout runs, so look it up once per game.
        const auto cached = m_achievementFallbackIds.constFind(gameId);
        if (cached != m_achievementFallbackIds.constEnd()) {
            appId = cached.value();
        } else {
            appId = m_services.libraryController->entryDetails(gameId).value(QStringLiteral("steamAppId")).toString();
            m_achievementFallbackIds.insert(gameId, appId);
        }
    }
    AchievementLocations locations;
    locations.installPath = game->installPath;
#ifdef Q_OS_WIN
    locations.roamingPath = qEnvironmentVariable("APPDATA");
    const QString publicPath = qEnvironmentVariable("PUBLIC");
    if (!publicPath.isEmpty())
        locations.publicDocumentsPath = publicPath + QStringLiteral("/Documents");
#else
    if (m_services.protonManager)
        locations.prefixPath = m_services.protonManager->compatDataRoot() + QLatin1Char('/') + game->id + QStringLiteral("/pfx");
#endif
    m_achievements->refresh(game->id, appId, m_services.settings.uiLanguage(), locations, force,
        m_services.settings.achievementNotifications() && notifyUnlocks);
}

QVariantMap LibraryFacade::gameAchievements(const QString& gameId) const
{
    const auto* game = m_services.libraryStore.gameById(gameId);
    return m_achievements && game ? m_achievements->info(game->id) : QVariantMap();
}

void LibraryFacade::launchGameWithOption(const QString& gameId, const QString& optionId, bool rememberChoice)
{
    if (rememberChoice && m_services.launchController)
        m_services.launchController->setGameSelectedLaunchOption(gameId, optionId);
    launchGame(gameId, optionId);
}

QVariantList LibraryFacade::gameLaunchOptions(const QString& gameId) const
{
    if (!m_services.launchController)
        return {};
    return launchOptionList(m_services.launchController->availableLaunchOptions(gameId));
}

void LibraryFacade::setGameSelectedLaunchOption(const QString& gameId, const QString& optionId)
{
    if (m_services.launchController)
        m_services.launchController->setGameSelectedLaunchOption(gameId, optionId);
}

void LibraryFacade::stopRunningGame()
{
    if (m_services.launchController)
        m_services.launchController->stopRunningGame();
}

QString LibraryFacade::gameLaunchLog() const
{
    return m_services.launchController ? m_services.launchController->launchLogText() : QString();
}

QString LibraryFacade::gameLaunchLog(const QString& gameId) const
{
    return m_services.launchController ? m_services.launchController->launchLogText(gameId) : QString();
}

QString LibraryFacade::gameLaunchLogHeadline(const QString& gameId) const
{
    return m_services.launchController ? m_services.launchController->launchLogHeadline(gameId) : QString();
}

bool LibraryFacade::hasGameLaunchLog(const QString& gameId) const
{
    return m_services.launchController && m_services.launchController->hasLaunchLog(gameId);
}

void LibraryFacade::copyGameLaunchLog()
{
    copyGameLaunchLog(QString());
}

void LibraryFacade::copyGameLaunchLog(const QString& gameId)
{
    const QString text = gameId.isEmpty() ? gameLaunchLog() : gameLaunchLog(gameId);
    if (QGuiApplication* gui = qobject_cast<QGuiApplication*>(QCoreApplication::instance())) {
        if (QClipboard* clipboard = gui->clipboard())
            clipboard->setText(text);
    }
    emit noticeRequested(QCoreApplication::translate("Core", "Launch log copied"));
}

void LibraryFacade::copyGameLaunchLogForIssue(const QString& gameId)
{
    const QString text = gameLaunchLog(gameId);
    if (text.isEmpty())
        return;
    QString title = gameId;
    QString id = gameId;
    if (const LibraryGame* game = m_services.libraryStore.gameById(gameId)) {
        title = game->title;
        id = game->id;
    }
    const QString body =
        QStringLiteral("### Launch log - %1 (`%2`)\n\n```text\n%3\n```\n")
            .arg(title, id, text);
    if (QGuiApplication* gui = qobject_cast<QGuiApplication*>(QCoreApplication::instance())) {
        if (QClipboard* clipboard = gui->clipboard())
            clipboard->setText(body);
    }
    emit noticeRequested(QCoreApplication::translate("Core", "Copied for a GitHub issue"));
}

void LibraryFacade::saveGameLaunchLog()
{
    saveGameLaunchLog(QString());
}

void LibraryFacade::saveGameLaunchLog(const QString& gameId)
{
    const QString text = gameId.isEmpty() ? gameLaunchLog() : gameLaunchLog(gameId);
    if (text.isEmpty()
        || text == QCoreApplication::translate("Core", "No launch has been attempted for this game yet."))
        return;
    const QString defaultPath =
        QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)
        + QStringLiteral("/log.txt");

    QString target;
#if defined(Q_OS_WIN)
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    const bool comOwned = hr == S_OK;

    IFileSaveDialog* dialog = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_ALL,
                                   IID_PPV_ARGS(&dialog)))) {
        const COMDLG_FILTERSPEC filters[] = {
            {L"Text files (*.txt)", L"*.txt"},
            {L"All files (*.*)", L"*.*"},
        };
        dialog->SetFileTypes(2, filters);
        dialog->SetDefaultExtension(L"txt");
        const QString title = QCoreApplication::translate("Core", "Save launch log");
        dialog->SetTitle(reinterpret_cast<LPCWSTR>(title.utf16()));

        const QFileInfo info(defaultPath);
        const QString folderPath = info.absolutePath();
        const QString fileName = info.fileName();
        IShellItem* folder = nullptr;
        if (SUCCEEDED(SHCreateItemFromParsingName(reinterpret_cast<LPCWSTR>(folderPath.utf16()),
                                                  nullptr, IID_PPV_ARGS(&folder)))) {
            dialog->SetDefaultFolder(folder);
            dialog->SetFolder(folder);
            folder->Release();
        }
        dialog->SetFileName(reinterpret_cast<LPCWSTR>(fileName.utf16()));

        if (SUCCEEDED(dialog->Show(nullptr))) {
            IShellItem* item = nullptr;
            if (SUCCEEDED(dialog->GetResult(&item))) {
                PWSTR widePath = nullptr;
                if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &widePath))) {
                    target = QString::fromWCharArray(widePath);
                    CoTaskMemFree(widePath);
                }
                item->Release();
            }
        }
        dialog->Release();
    }

    if (comOwned)
        CoUninitialize();
#else
    target = QFileDialog::getSaveFileName(
        nullptr, QCoreApplication::translate("Core", "Save launch log"), defaultPath,
        QCoreApplication::translate("Core", "Text files (*.txt);;All files (*)"));
#endif
    if (target.isEmpty())
        return;

    QFile file(target);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        emit noticeRequested(QCoreApplication::translate("Core", "Could not save log: %1")
                       .arg(file.errorString()));
        return;
    }
    file.write(text.toUtf8());
    file.close();
    emit noticeRequested(QCoreApplication::translate("Core", "Launch log saved to %1").arg(target));
}

bool LibraryFacade::gameRunning() const
{
    return m_services.launchController && m_services.launchController->gameRunning();
}

QString LibraryFacade::runningGameId() const
{
    return m_services.launchController ? m_services.launchController->runningGameId() : QString();
}

QString LibraryFacade::runningGameTitle() const
{
    return m_services.launchController ? m_services.launchController->runningGameTitle() : QString();
}

QString LibraryFacade::runningGameCoverUrl() const
{
    return m_services.launchController ? m_services.launchController->runningGameCoverUrl() : QString();
}

void LibraryFacade::wireLaunchSignals()
{
    auto* launch = m_services.launchController;
    connect(launch, &LaunchController::runningGameChanged, this,
            &LibraryFacade::runningGameChanged);
    connect(launch, &LaunchController::launchSessionEnded, this,
            &LibraryFacade::launchSessionEnded);
    connect(launch, &LaunchController::launchSessionEnded, this,
            [this](const QString& gameId, qint64, bool) { refreshGameAchievementsForSession(gameId, false, true); });
    connect(launch, &LaunchController::launchOptionSelectionRequested, this,
            [this](const QString& gameId, const QVector<GameLaunchOption>& options) {
                emit launchOptionSelectionRequested(gameId, launchOptionList(options));
            });
}

void LibraryFacade::wireAchievements()
{
    m_achievements = new AchievementService(this);
    connect(m_achievements, &AchievementService::changed, this, &LibraryFacade::gameAchievementsChanged);
    connect(m_achievements, &AchievementService::unlocked, this,
        [this](const QString& gameId, const QString&, const QString& title) {
            if (!m_services.settings.achievementNotifications())
                return;
            const auto* game = m_services.libraryStore.gameById(gameId);
            if (game)
                emit noticeRequested(QCoreApplication::translate("Core", "Achievement unlocked: %1 - %2").arg(game->title, title));
        });
    auto* achievementTimer = new QTimer(this);
    achievementTimer->setInterval(15000);
    connect(achievementTimer, &QTimer::timeout, this, [this]() {
        if (gameRunning())
            refreshGameAchievements(runningGameId());
    });
    connect(this, &LibraryFacade::runningGameChanged, achievementTimer, [this, achievementTimer]() {
        if (gameRunning())
            achievementTimer->start();
        else
            achievementTimer->stop();
    });
}

void LibraryFacade::ensureRuntimeDependenciesForGame(const LibraryGame& game, std::function<void(bool)> done)
{
#if !defined(Q_OS_LINUX)
    // Proton prefix / Wine redistributables are a Linux concern. On Windows the OS
    // already hosts native .exe games — do not block Play on runtime container setup.
    Q_UNUSED(game);
    done(!m_services.quitRequested);
#else
    if (m_runtimeSetupInProgress || m_services.quitRequested || !m_services.protonManager) {
        done(false);
        return;
    }

    QString steamAppId = game.steamAppId;
    if (steamAppId.isEmpty()) {
        if (const CatalogEntry* entry = m_services.catalogFacade.findCatalogEntry(game.id))
            steamAppId = entry->steamAppId;
    }
    if (steamAppId.isEmpty() && m_services.metadataService) {
        const GameMetadata metadata = m_services.metadataService->metadataForTitle(game.title);
        steamAppId = metadata.steamAppId;
    }

    RuntimeEnsureRequest request;
    request.gameId = game.id;
    request.steamAppId = steamAppId;
    request.title = game.title;
    request.installPath = game.installPath;
    request.protonId = game.protonId;
    RuntimeDependencyService::snapshotRunner(request, *m_services.protonManager, m_services.settings);
    request.cancelled = m_runtimeCancel = std::make_shared<std::atomic_bool>(false);

    setRuntimeSetupActive(game,
                          QCoreApplication::translate("Core", "Preparing runtime environment…"));

    auto* watcher = new QFutureWatcher<RuntimeEnsureResult>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, done = std::move(done)] {
        const auto result = watcher->result();
        watcher->deleteLater();
        const bool cancelled = m_runtimeCancel->load();
        m_runtimeCancel.reset();
        clearRuntimeSetup();
        if (!cancelled && !result.success)
            emit noticeRequested(result.error.isEmpty() ? QCoreApplication::translate("arachnel::core::CoreController", "Failed to prepare runtime") : result.error);
        done(!cancelled && result.success && !m_services.quitRequested);
    });
    watcher->setFuture(QtConcurrent::run([this, request] {
        RuntimeDependencyService worker;
        return worker.ensureInstalled(request, [this, token = request.cancelled](const QString& status) {
            QMetaObject::invokeMethod(this, [this, token, status] {
                if (token != m_runtimeCancel || token->load()) return;
                m_runtimeSetupStatus = status;
                emit runtimeSetupChanged();
            }, Qt::QueuedConnection);
        });
    }));
#endif
}

void LibraryFacade::cancelRuntimeSetup()
{
    if (m_runtimeCancel && !m_runtimeCancel->exchange(true)) {
        m_runtimeSetupStatus = QCoreApplication::translate("arachnel::core::CoreController", "Cancelling runtime setup…");
        emit runtimeSetupChanged();
    }
}

void LibraryFacade::setRuntimeSetupActive(const LibraryGame& game, const QString& status)
{
    m_runtimeSetupInProgress = true;
    m_runtimeSetupGameId = game.id;
    m_runtimeSetupTitle = game.title;
    m_runtimeSetupCoverUrl = game.coverUrl;
    m_runtimeSetupStatus = status;
    emit runtimeSetupChanged();
}

void LibraryFacade::clearRuntimeSetup()
{
    if (!m_runtimeSetupInProgress && m_runtimeSetupGameId.isEmpty())
        return;
    m_runtimeSetupInProgress = false;
    m_runtimeSetupGameId.clear();
    m_runtimeSetupTitle.clear();
    m_runtimeSetupCoverUrl.clear();
    m_runtimeSetupStatus.clear();
    emit runtimeSetupChanged();
}

} // namespace arachnel::core
