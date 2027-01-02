#include "refix_install.h"
#include "library_controller.h"
#include "steam_api_mode.h"
#include "uc_plugins.h"
#include "game_detection.h"
#include "compatibility_plan.h"

#include "catalog_genre_normalize.h"
#include "catalog_model.h"
#include "catalog_types.h"
#include "file_utils.h"
#include "game_metadata_service.h"
#include "install_heuristics.h"
#include "install_kind.h"
#include "install_marker.h"
#include "job_kind.h"
#include "job_status.h"
#include "job_store.h"
#include "library_store.h"
#include "launch_plan.h"
#include "launch_resolver.h"
#include "online_fix_overlay.h"
#include "online_fix_package.h"
#include "unsteam_overlay.h"
#include <QRegularExpression>
#include "plugin_host.h"
#include "plugin_interface.h"
#include "settings_store.h"
#include "source_plugin_model.h"
#include "steamless_service.h"
#include "storage_library.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>

namespace arachnel::core {

LibraryController::LibraryController(LibraryModel* library, CatalogModel* catalog,
                                     LibraryStore* store, JobStore* jobs,
                                     SettingsStore* settings, PluginHost* plugins,
                                     GameMetadataService* metadata, Hooks hooks)
    : m_library(library), m_catalog(catalog), m_store(store), m_jobs(jobs), m_settings(settings),
      m_plugins(plugins), m_metadata(metadata), m_hooks(std::move(hooks))
{}

void LibraryController::sync() const
{
    m_fsProbe.clear();
    m_exeProbe.clear();
    if (m_hooks.syncLibrary)
        m_hooks.syncLibrary();
}

bool LibraryController::isEntryPlayable(const QString& entryId) const
{
    const LibraryGame* game = m_store->gameById(entryId);
    for (const JobEntry& job : m_jobs->jobs()) {
        if (job.entryId != entryId || isJobTerminal(job.status))
            continue;
        // Parent job goes back to "installing" for optional addons after the game is committed.
        if (job.status == QStringLiteral("installing") && game && !game->installPath.isEmpty()
            && QFileInfo::exists(game->installPath))
            continue;
        return false;
    }
    if (!game || game->installPath.isEmpty() || !QFileInfo::exists(game->installPath))
        return false;

    // Never call plugin->launchInfo here. QML binds isEntryPlayable / entryDetails on every
    // frame; steamidra launchInfo walks the install tree and repairs Online Fix - UI hangs.
    QString overridePath = game->executableOverride.trimmed();
    if (!overridePath.isEmpty()
        && isExcludedGameExecutable(QFileInfo(overridePath).fileName())) {
        overridePath.clear();
    }
    if (!overridePath.isEmpty())
        return QFileInfo::exists(overridePath);

    // Steamidra depot installs must have a local Windows exe. Do not treat
    // steamAppId alone as playable - that used to enable Play and fall back to
    // steam://rungameid (Store license error) on empty/broken installs.
    if (game->sourceId == QStringLiteral("steamidra")) {
        const QString markerPath = game->installPath + QStringLiteral("/.arachnel-steamidra");
        QFile marker(markerPath);
        if (marker.open(QIODevice::ReadOnly)) {
            const QJsonObject launch =
                QJsonDocument::fromJson(marker.readAll()).object().value(QStringLiteral("launch")).toObject();
            const QString type = launch.value(QStringLiteral("type")).toString();
            if (type == QLatin1String("exe")) {
                const QString path = launch.value(QStringLiteral("path")).toString().trimmed();
                if (!path.isEmpty() && QFileInfo::exists(path))
                    return true;
            }
            if (type == QLatin1String("steam") || type == QLatin1String("missing"))
                return hasGameExecutableCached(game->installPath);
        }
    }

    return hasGameExecutableCached(game->installPath);
}

bool LibraryController::isEntryDownloadComplete(const QString& entryId) const
{
    for (const JobEntry& job : m_jobs->jobs()) {
        if (job.entryId == entryId && job.status == QStringLiteral("completed"))
            return true;
    }
    return false;
}

bool LibraryController::entryDownloadFilesExist(const QString& entryId) const
{
    for (const JobEntry& job : m_jobs->jobs()) {
        if (job.entryId == entryId && !job.savePath.isEmpty() && QDir(job.savePath).exists())
            return true;
    }
    const LibraryGame* game = m_store->gameById(entryId);
    return game && !game->downloadPath.isEmpty() && QDir(game->downloadPath).exists();
}

namespace {
// Disk probes below are expensive (directory walks, opening exes) and entryDetails() is called
// from QML bindings that re-run on every library / job signal. Results are reused for a short
// time and dropped whenever the library changes (LibraryController::sync()).
constexpr qint64 kFsProbeTtlMs = 4000;
} // namespace

bool LibraryController::hasGameExecutableCached(const QString& installPath) const
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const auto it = m_exeProbe.constFind(installPath);
    if (it != m_exeProbe.cend() && now - it->atMs < kFsProbeTtlMs)
        return it->found;
    const bool found = !findGameExecutableInTree(installPath).isEmpty();
    m_exeProbe.insert(installPath, {now, found});
    return found;
}

QString LibraryController::computeDefaultExecutable(const LibraryGame& game) const
{
    // Some source plugins repair Online Fix in launchInfo(). Do not call
    // them while Sprout owns the Steam API files.
    if (installedSteamApiMode(game.installPath) != SteamApiMode::Original) {
        const auto pinned = managedSteamExecutable(game.installPath);
        if (!pinned.isEmpty())
            return pinned;
    }
    const PluginExecutable pluginExe = pluginExecutableFor(game);
    if (!pluginExe.path.isEmpty())
        return pluginExe.path;
    // A plugin that supplied options owns that list, even if none are usable.
    if (!pluginExe.hasOptions) {
        const QString persistedExe = persistedExecutableFor(game);
        if (!persistedExe.isEmpty())
            return persistedExe;
    }

    const QString markerExe = markerExecutableFor(game);
    if (!markerExe.isEmpty())
        return markerExe;
    return findGameExecutableInTree(game.installPath, game.title);
}

LibraryController::PluginExecutable LibraryController::pluginExecutableFor(const LibraryGame& game) const
{
    ISourcePlugin* plugin = m_plugins ? m_plugins->plugin(game.sourceId) : nullptr;
    if (!plugin)
        return {};

    const auto options = plugin->launchOptions(game);
    const bool hasOptions = !options.isEmpty();
    if (const auto* option = findSelectedLaunchOption(options, game.selectedLaunchOptionId))
        return {option->executable, hasOptions};
    for (const auto& option : options) {
        if (option.isDefault && !option.executable.isEmpty() && QFileInfo::exists(option.executable))
            return {option.executable, hasOptions};
    }
    if (hasOptions && !options.first().executable.isEmpty()
        && QFileInfo::exists(options.first().executable)) {
        return {options.first().executable, hasOptions};
    }
    const LaunchInfo info = plugin->launchInfo(game);
    if (hasUsableExecutable(info) && !isExcludedGameExecutable(QFileInfo(info.executable).fileName()))
        return {info.executable, hasOptions};
    return {{}, hasOptions};
}

QString LibraryController::persistedExecutableFor(const LibraryGame& game)
{
    const auto* option = findSelectedLaunchOption(game.launchOptions, game.selectedLaunchOptionId);
    // Play skips excluded helpers (crash reporters, redists) the same way.
    if (option && !isExcludedGameExecutable(QFileInfo(option->executable).fileName()))
        return option->executable;
    return {};
}

QString LibraryController::markerExecutableFor(const LibraryGame& game)
{
    const QString markerPath = game.installPath + QStringLiteral("/.arachnel-steamidra");
    if (!QFileInfo::exists(markerPath))
        return {};
    QFile marker(markerPath);
    if (!marker.open(QIODevice::ReadOnly))
        return {};

    const QJsonObject root = QJsonDocument::fromJson(marker.readAll()).object();
    const QJsonArray options = root.value(QStringLiteral("launchOptions")).toArray();
    QString executable;
    for (const auto& value : options) {
        if (!value.isObject())
            continue;
        const QJsonObject option = value.toObject();
        QString path = option.value(QStringLiteral("path")).toString();
        if (path.isEmpty())
            path = option.value(QStringLiteral("executable")).toString();
        if (path.isEmpty() || !QFileInfo::exists(path)
            || isExcludedGameExecutable(QFileInfo(path).fileName())) {
            continue;
        }

        const QString id = option.value(QStringLiteral("id")).toString();
        if (!game.selectedLaunchOptionId.isEmpty() && id == game.selectedLaunchOptionId)
            return path;
        if (executable.isEmpty() || option.value(QStringLiteral("isDefault")).toBool(false))
            executable = path;
    }
    return executable;
}

const LibraryController::FsProbe& LibraryController::fsProbeFor(const QString& entryId,
                                                               const QString& installPath,
                                                               const LibraryGame* game) const
{
    const QString key = installPath + QLatin1Char('|')
                        + (game ? game->selectedLaunchOptionId + QLatin1Char('|') + game->executableOverride
                                : QString());
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const auto it = m_fsProbe.constFind(entryId);
    if (it != m_fsProbe.cend() && it->key == key && now - it->atMs < kFsProbeTtlMs)
        return *it;

    FsProbe probe;
    probe.key = key;
    probe.atMs = now;
    probe.fixInfo = onlineFixOverlayInfo(installPath);
    probe.fixInfo.insert(QStringLiteral("onlineFixPackageBackup"), hasOnlineFixPackageBackup(installPath));
    probe.unsteamInfo = unsteamOverlayInfo(installPath);
    probe.steamlessInfo = SteamlessService::installInfo(installPath);
    if (game && !game->installPath.isEmpty() && QFileInfo::exists(game->installPath)) {
        const auto refix = inspectReFix(*game);
        probe.defaultExe = refix.present() ? refix.executable : computeDefaultExecutable(*game);
        const auto exe = game->executableOverride.isEmpty() ? probe.defaultExe : game->executableOverride;
        const bool ucMode = installedSteamApiMode(installPath) == SteamApiMode::UcOnline2;
        const auto options = ucMode ? ucOptions(installPath) : std::nullopt;
        if (ucMode) {
            probe.fixInfo.insert(QStringLiteral("steamOverlayCanToggle"), options.has_value());
            probe.fixInfo.insert(QStringLiteral("steamOverlayForced"), options && options->overlay);
            probe.fixInfo.insert(QStringLiteral("ucListInstalledDlc"), options && options->listInstalledDlc);
            probe.fixInfo.insert(QStringLiteral("ucRealFriendGame"), options && options->realFriendGame);
        }
        const GameDetection detected = detectGameComponents(installPath, exe);
        auto& info = probe.fixInfo;
        if (refix.present()) {
            info.clear();
            probe.unsteamInfo.clear();
            info.insert(QStringLiteral("refixMode"), refix.mode());
            info.insert(QStringLiteral("refixIssue"), refix.issue());
        }
        if (ucMode) {
            auto eos = m_store->eosConfig(*game);
            const bool steamAccountsDefault = ucEosDefaultsSteamAccounts(realSteamAppId(*game));
            if (options) {
                const auto& installed = options->eos;
                eos.anonAuth = installed.anonAuth;
                eos.disableSteamAccounts = eos.disableSteamAccounts || installed.disableSteamAccounts;
                eos.steamAccounts = installed.steamAccounts
                    || (steamAccountsDefault && !eos.disableSteamAccounts);
                eos.keepGameApp = installed.keepGameApp;
                // Reflect a complete custom override from a manually edited INI.
                // Keep stored credentials available when using the built-in app.
                if (ucEosConfigComplete(installed)) {
                    eos.productId = installed.productId;
                    eos.sandboxId = installed.sandboxId;
                    eos.deploymentId = installed.deploymentId;
                    eos.clientId = installed.clientId;
                    eos.clientSecret = installed.clientSecret;
                    if (!installed.keepGameApp && eos.useCustomApp == false)
                        eos.useCustomApp = true;
                }
            }
            info.insert(QStringLiteral("ucEosConfigAvailable"), detected.windowsBits == 64);
            info.insert(QStringLiteral("ucEosPluginPresent"), ucEosPluginPresent(managedSteamExecutable(installPath)));
            info.insert(QStringLiteral("ucUnityAuthPluginPresent"), ucUnityAuthPluginPresent(managedSteamExecutable(installPath)));
            info.insert(QStringLiteral("ucEosConfigComplete"), ucEosConfigComplete(eos));
            auto eosMap = ucEosConfigMap(eos);
            const auto& activeEos = options ? options->eos : eos;
            eosMap.insert(QStringLiteral("effectiveApp"), activeEos.keepGameApp ? QStringLiteral("game")
                          : ucEosUsesCustomApp(activeEos) ? QStringLiteral("custom") : QStringLiteral("built-in"));
            eosMap.insert(QStringLiteral("steamAccountsDefault"), steamAccountsDefault);
            info.insert(QStringLiteral("ucEosConfig"), eosMap);
            const auto photon = ucPhotonPreferenceForInstall(m_store->photonConfig(*game),
                                                               options ? options->photon : UcPhotonConfig{});
            const auto resolvedPhoton = resolveUcPhotonConfig(photon, detected.photon);
            const bool photonAvailable = detected.windowsBits == 64
                && detected.engine == QStringLiteral("Unity") && !detected.photon.isEmpty();
            info.insert(QStringLiteral("ucPhotonConfigAvailable"), photonAvailable);
            info.insert(QStringLiteral("ucPhotonPluginPresent"),
                        ucPhotonPluginPresent(managedSteamExecutable(installPath)));
            info.insert(QStringLiteral("ucPhotonConfigComplete"),
                        photonAvailable && resolvedPhoton.ready);
            auto photonMap = ucPhotonConfigMap(photon);
            photonMap.insert(QStringLiteral("effectiveMode"), ucPhotonModeKey(resolvedPhoton.mode));
            photonMap.insert(QStringLiteral("pendingMigration"), options
                && ucPhotonPreferenceMode(photon) == UcPhotonMode::Automatic
                && ucPhotonPreferenceMode(options->photon) == UcPhotonMode::Cloud
                && resolvedPhoton.mode == UcPhotonMode::Local);
            photonMap.insert(QStringLiteral("localSupported"), ucPhotonSupportsLocal(detected.photon));
            photonMap.insert(QStringLiteral("cloudSupported"), ucPhotonSupportsCloud(detected.photon));
            info.insert(QStringLiteral("ucPhotonConfig"), photonMap);
            info.insert(QStringLiteral("ucPhotonAuthUrl"), QString::fromLatin1(kUcPhotonAuthUrl));
        }
        const QDir folder = QFileInfo(QDir(installPath), exe).dir();
        info.insert(QStringLiteral("separateMultiplayerSaves"),
                    detected.windowsBits && QFileInfo(folder, QStringLiteral("uco_cloud")).isDir()
                    && QFileInfo(folder, QStringLiteral("FreeTP/UserSaves")).isDir());
        info.insert(QStringLiteral("windowsExecutable"), detected.windowsBits != 0);
        info.insert(QStringLiteral("windowsBits"), detected.windowsBits);
        info.insert(QStringLiteral("elfBits"), detected.elfBits);
        info.insert(QStringLiteral("gameEngine"), detected.engine);
        info.insert(QStringLiteral("engineRuntime"), detected.runtime);
        info.insert(QStringLiteral("photonComponents"), detected.photon);
        info.insert(QStringLiteral("eosSdkDetected"), detected.eosSdk);
        info.insert(QStringLiteral("multiplayerComponents"), detected.services);
        info.insert(QStringLiteral("steamApiPaths"), detected.steamLibraries);
        // Both automatic modes can resolve a matching library beside the selected executable.
        const QDir root(installPath);
        for (const auto& path : detected.steamLibraries) {
            if (QFileInfo(root, path).canonicalPath() == folder.canonicalPath()) {
                info.insert(QStringLiteral("adjacentSteamApi"), true);
                break;
            }
        }
    }
    return *m_fsProbe.insert(entryId, probe);
}

QVariantMap LibraryController::entryDetails(const QString& entryId) const
{
    QVariantMap info = m_library->gameInfo(entryId);
    const QVariantMap catalogInfo = m_catalog->entryInfo(entryId);
    if (info.isEmpty())
        info = catalogInfo;

    if (const auto* game = m_store ? m_store->gameById(entryId) : nullptr) {
        const auto appId = realSteamAppId(*game);
        if (!appId.isEmpty())
            info.insert("steamAppId", appId);
    }
    mergeCatalogDetails(info, catalogInfo);
    const auto genres = info.value("genres").toString().split(u',', Qt::SkipEmptyParts);
    int modes = playModeMaskFromEntry(genres, InstallKind::PortableArchive);
    if (m_metadata)
        modes |= m_metadata->cachedPlayModes(info.value("steamAppId").toString());
    info.insert("playModeMask", modes);
    fillCachedMetadata(info);
    addStoreLinks(info);
    addCatalogFeatures(info, entryId);
    addInstallDetails(info, entryId);
    return info;
}

namespace {
QStringList asStringList(const QVariant& value)
{
    if (value.metaType().id() == QMetaType::QStringList)
        return value.toStringList();
    if (value.canConvert<QStringList>())
        return value.toStringList();
    if (value.metaType().id() == QMetaType::QVariantList) {
        QStringList out;
        const QVariantList list = value.toList();
        out.reserve(list.size());
        for (const QVariant& item : list) {
            const QString s = item.toString();
            if (!s.isEmpty())
                out.append(s);
        }
        return out;
    }
    return {};
}
} // namespace

void LibraryController::mergeCatalogDetails(QVariantMap& info, const QVariantMap& catalogInfo)
{
    for (const QString& key : {QStringLiteral("description"), QStringLiteral("genres"),
                               QStringLiteral("sizeLabel"), QStringLiteral("coverUrl"),
                               QStringLiteral("version"), QStringLiteral("uploadDate"),
                               QStringLiteral("installKind"), QStringLiteral("installKindLabel"),
                               QStringLiteral("sourcePageUrl"), QStringLiteral("steamAppId"),
                               QStringLiteral("trailerUrl"), QStringLiteral("trailerThumbnailUrl")}) {
        if (info.value(key).toString().isEmpty() && catalogInfo.value(key).isValid())
            info.insert(key, catalogInfo.value(key));
    }
    // Library rows don't store media URLs - keep catalog/Steam enrichments after install starts.
    if (asStringList(info.value(QStringLiteral("screenshotUrls"))).isEmpty()) {
        const QStringList shots = asStringList(catalogInfo.value(QStringLiteral("screenshotUrls")));
        if (!shots.isEmpty())
            info.insert(QStringLiteral("screenshotUrls"), QVariant::fromValue(shots));
    }
}

void LibraryController::fillCachedMetadata(QVariantMap& info) const
{
    const QString title = info.value(QStringLiteral("title")).toString();
    if (title.isEmpty() || !m_metadata)
        return;

    const GameMetadata metadata = m_metadata->metadataForTitle(title);
    if (info.value(QStringLiteral("description")).toString().isEmpty()
        && !metadata.description.isEmpty())
        info.insert(QStringLiteral("description"), metadata.description);
    if (asStringList(info.value(QStringLiteral("screenshotUrls"))).isEmpty()
        && !metadata.screenshotUrls.isEmpty())
        info.insert(QStringLiteral("screenshotUrls"),
                    QVariant::fromValue(metadata.screenshotUrls));
    if (info.value(QStringLiteral("trailerUrl")).toString().isEmpty()
        && !metadata.trailerUrl.isEmpty())
        info.insert(QStringLiteral("trailerUrl"), metadata.trailerUrl);
    if (info.value(QStringLiteral("trailerThumbnailUrl")).toString().isEmpty()
        && !metadata.trailerThumbnailUrl.isEmpty())
        info.insert(QStringLiteral("trailerThumbnailUrl"), metadata.trailerThumbnailUrl);
}

void LibraryController::addStoreLinks(QVariantMap& info) const
{
    const QString sourceId = info.value(QStringLiteral("sourceId")).toString();
    if (m_hooks.sourceWebsiteFor)
        info.insert(QStringLiteral("sourceWebsiteUrl"), m_hooks.sourceWebsiteFor(sourceId));
    const QString steamAppId = info.value(QStringLiteral("steamAppId")).toString();
    if (!steamAppId.isEmpty())
        info.insert(QStringLiteral("steamStoreUrl"),
                    QStringLiteral("https://store.steampowered.com/app/%1/").arg(steamAppId));
}

void LibraryController::addCatalogFeatures(QVariantMap& info, const QString& entryId) const
{
    if (const CatalogEntry* entry = m_hooks.findCatalogEntry ? m_hooks.findCatalogEntry(entryId) : nullptr) {
        int addonCount = entry->addons.size();
        if (entry->sourceId == QStringLiteral("steamidra")) {
            addonCount = 0;
            for (const CatalogComponent& c : entry->addons) {
                if (!isSteamStoreDlcId(c.id))
                    continue;
                if (c.kind != CatalogItemKind::Dlc && c.kind != CatalogItemKind::Addon)
                    continue;
                ++addonCount;
            }
        }
        // Catalog stays id-light until /dlcs fills addons - fall back to relay count.
        if (addonCount == 0 && entry->dlcCount > 0)
            addonCount = entry->dlcCount;
        info.insert(QStringLiteral("addonCount"), addonCount);
        info.insert(QStringLiteral("hasAddons"), addonCount > 0);
        info.insert(QStringLiteral("hasWorkshop"), entry->hasWorkshop);
        info.insert(QStringLiteral("hasDrm"), entry->hasDrm);
        info.insert(QStringLiteral("playModeMask"), entry->playModeMask | info.value("playModeMask").toInt());
        if (info.value(QStringLiteral("genres")).toString().isEmpty())
            info.insert(QStringLiteral("genres"), genreLabelsFromBits(entry->genreBits));
    }
}

void LibraryController::addInstallDetails(QVariantMap& info, const QString& entryId) const
{
    if (info.value(QStringLiteral("downloadPath")).toString().isEmpty() && m_hooks.findLatestJob) {
        if (const JobEntry* job = m_hooks.findLatestJob(entryId))
            info.insert(QStringLiteral("downloadPath"), job->savePath);
    }
    info.insert(QStringLiteral("installed"), isEntryPlayable(entryId));

    const QString installPath = info.value(QStringLiteral("installPath")).toString();
    const LibraryGame* libraryGame = m_store ? m_store->gameById(entryId) : nullptr;
    info.insert(QStringLiteral("installUnavailable"), libraryGame && !libraryGame->installPath.isEmpty()
                    && !QFileInfo::exists(libraryGame->installPath));
    const FsProbe& probe = fsProbeFor(entryId, installPath, libraryGame);
    for (auto it = probe.fixInfo.constBegin(); it != probe.fixInfo.constEnd(); ++it)
        info.insert(it.key(), it.value());
    const auto steamApiMode = installedSteamApiMode(installPath);
    const bool managed = steamApiMode != SteamApiMode::Original;
    info.insert(QStringLiteral("managedSteamApi"), managed);
    QString compatibility = info.value(QStringLiteral("onlineFixEnabled")).toBool()
        ? QStringLiteral("online-fix") : QStringLiteral("original");
    if (managed)
        compatibility = steamApiMode == SteamApiMode::UcOnline2
            ? QStringLiteral("uc-online2") : QStringLiteral("offline");
    if (info.contains(QStringLiteral("refixMode")))
        compatibility = info.value(QStringLiteral("refixMode")).toString();
    info.insert(QStringLiteral("compatibilityMode"), compatibility);
    const int installKind = info.value(QStringLiteral("installKind")).toInt();
    const bool catalogWantsFix = installKind == static_cast<int>(InstallKind::BundledFix)
        || installKind == static_cast<int>(InstallKind::FixDownload);
    info.insert(QStringLiteral("onlineFixRelevant"),
                !info.contains(QStringLiteral("refixMode"))
                    && (probe.fixInfo.value(QStringLiteral("onlineFixPresent")).toBool() || catalogWantsFix));

    for (auto it = probe.unsteamInfo.constBegin(); it != probe.unsteamInfo.constEnd(); ++it)
        info.insert(it.key(), it.value());

    for (auto it = probe.steamlessInfo.constBegin(); it != probe.steamlessInfo.constEnd(); ++it)
        info.insert(it.key(), it.value());

    if (libraryGame)
        addCompatibilityPlan(info, entryId, realSteamAppId(*libraryGame));
    const auto executable = libraryGame && !libraryGame->executableOverride.isEmpty()
        ? libraryGame->executableOverride : probe.defaultExe;
    info.insert(QStringLiteral("usesProton"), shouldUseProton(executable));
    if (!probe.defaultExe.isEmpty()) {
        info.insert(QStringLiteral("defaultExecutable"), probe.defaultExe);
        info.insert(QStringLiteral("defaultExecutableName"), QFileInfo(probe.defaultExe).fileName());
    }
}

void LibraryController::setGameAutoUpdate(const QString& entryId, bool enabled)
{
    const LibraryGame* existing = m_store->gameById(entryId);
    if (!existing || existing->autoUpdate == enabled)
        return;
    LibraryGame game = *existing;
    game.autoUpdate = enabled;
    m_store->upsertGame(game);
    sync();
}

void LibraryController::setGameForceVrFloor(const QString& entryId, bool enabled)
{
    const LibraryGame* existing = m_store->gameById(entryId);
    if (!existing || existing->forceVrFloor == enabled)
        return;
    LibraryGame game = *existing;
    game.forceVrFloor = enabled;
    m_store->upsertGame(game);
    sync();
}

void LibraryController::setGameLaunchArgs(const QString& entryId, const QString& args)
{
    const LibraryGame* existing = m_store->gameById(entryId);
    if (!existing || existing->launchArgs == args)
        return;
    LibraryGame game = *existing;
    game.launchArgs = args;
    m_store->upsertGame(game);
    sync();
}

void LibraryController::setGameExecutableOverride(const QString& entryId, const QString& path)
{
    const LibraryGame* existing = m_store->gameById(entryId);
    if (!existing)
        return;
    if (installedSteamApiMode(existing->installPath) != SteamApiMode::Original)
        return;
    QString cleaned = path.trimmed();
    if (!cleaned.isEmpty()
        && isExcludedGameExecutable(QFileInfo(cleaned).fileName())) {
        cleaned.clear();
    }
    if (existing->executableOverride == cleaned)
        return;
    if (!cleaned.isEmpty()) {
        // A path that does not exist would make the game look uninstalled.
        const QString resolved = resolveTypedExecutable(existing->installPath, cleaned);
        if (resolved.isEmpty()) {
            if (m_hooks.notice) {
                m_hooks.notice(QCoreApplication::translate(
                    "Core", "Could not find %1 in the game folder. The executable was not changed.")
                                   .arg(cleaned));
            }
            return;
        }
        cleaned = resolved;
    }
    LibraryGame game = *existing;
    game.executableOverride = cleaned;
    m_store->upsertGame(game);
    sync();
}

void LibraryController::setGameProtonId(const QString& entryId, const QString& protonId)
{
    const LibraryGame* existing = m_store->gameById(entryId);
    if (!existing || existing->protonId == protonId.trimmed())
        return;
    LibraryGame game = *existing;
    game.protonId = protonId.trimmed();
    m_store->upsertGame(game);
    sync();
}

void LibraryController::setGameArtituxMode(const QString& entryId, const QString& mode)
{
    const LibraryGame* existing = m_store->gameById(entryId);
    if (!existing)
        return;
    const QString normalized = mode.trimmed().toLower();
    const QString value = (normalized == QStringLiteral("on") || normalized == QStringLiteral("off"))
                              ? normalized
                              : QString();
    if (existing->artituxMode == value)
        return;
    LibraryGame game = *existing;
    game.artituxMode = value;
    m_store->upsertGame(game);
    sync();
}

void LibraryController::setGameUnsteamEnabled(const QString& entryId, bool enabled)
{
    const LibraryGame* existing = m_store->gameById(entryId);
    if (!existing || existing->installPath.isEmpty())
        return;
    if (installedSteamApiMode(existing->installPath) != SteamApiMode::Original || inspectReFix(*existing).present())
        return;

    QString error;
    if (enabled) {
        // Both layers proxy the same entry points, so they cannot both be live.
        if (detectOnlineFixOverlay(existing->installPath).enabled) {
            QString fixError;
            setOnlineFixOverlayEnabled(existing->installPath, false, &fixError);
            if (m_hooks.notice) {
                m_hooks.notice(QCoreApplication::translate(
                    "Core", "Turned Online Fix off - only one Steam compatibility layer "
                            "can run at a time."));
            }
        }
        if (!detectUnsteamOverlay(existing->installPath).present) {
            // The two ids are not interchangeable. fake_app_id is what Steam is shown,
            // and stays 480 (Spacewar, owned by every account, so it never needs juggling
            // between test accounts). real_app_id is what the GAME is shown, and has to
            // be its own: titles that check it - How to Fish exits with "AppId Reported =
            // 480, AppId Expected = 4001890" - refuse to run otherwise.
            const QString realAppId = realSteamAppId(*existing);
            // The executable a launch will actually run (override first), so Unsteam goes
            // beside the same exe the launch path heals and watches.
            const QString exe = chooseLaunchExecutable(LaunchInfo{}, *existing);
            // Loader by default: the winmm proxy loads on these games but never takes
            // over the Steam API, so the game keeps talking to the real client.
            if (!installUnsteamOverlay(existing->installPath, exe, realAppId, QString(),
                                       UnsteamMethod::Loader, &error)) {
                if (m_hooks.notice && !error.isEmpty())
                    m_hooks.notice(error);
                return;
            }
        }
    }

    if (!setUnsteamOverlayEnabled(existing->installPath, enabled, &error)) {
        if (m_hooks.notice && !error.isEmpty())
            m_hooks.notice(error);
        return;
    }
    sync();
}

void LibraryController::switchGameToSteamFix(const QString& entryId)
{
    const LibraryGame* existing = m_store->gameById(entryId);
    if (!existing || existing->installPath.isEmpty())
        return;
    if (installedSteamApiMode(existing->installPath) != SteamApiMode::Original || inspectReFix(*existing).present())
        return;
    QString summary;
    QString error;
    const QString exe = chooseLaunchExecutable(LaunchInfo{}, *existing);
    if (!convertOnlineFixToSteamFix(existing->id, scanFixLayout(existing->installPath), exe,
                                    realSteamAppId(*existing), &summary, &error)) {
        if (m_hooks.notice) {
            m_hooks.notice(QCoreApplication::translate("Core", "Could not switch to SteamFix: %1")
                               .arg(error));
        }
        return;
    }
    qInfo().noquote() << "[steamfix]" << existing->id << summary;
    if (m_hooks.notice) {
        m_hooks.notice(QCoreApplication::translate(
            "Core", "This game now uses SteamFix. Its Online Fix files are backed up."));
    }
    sync();
}

void LibraryController::setGameSteamOverlayForced(const QString& entryId, bool forced)
{
    const LibraryGame* existing = m_store->gameById(entryId);
    if (!existing || existing->installPath.isEmpty())
        return;
    if (inspectReFix(*existing).present())
        return;
    const bool uc = installedSteamApiMode(existing->installPath) == SteamApiMode::UcOnline2;
    const bool changed = uc ? setUcSteamOverlay(existing->installPath, forced)
                            : setSteamOverlayForced(existing->installPath, forced);
    invalidateInstallProbe(entryId);
    if (!changed) {
        if (m_hooks.notice) {
            m_hooks.notice(QCoreApplication::translate(
                "Core", "Could not change the Steam overlay setting for this game."));
        }
        return;
    }
    if (!uc && forced && m_hooks.notice) {
        m_hooks.notice(QCoreApplication::translate(
            "Core", "Steam overlay forced on. The game now runs inside the Steam Linux "
                    "Runtime and needs the Steam client running."));
    }
}

bool LibraryController::setGameUcEosConfig(const QString& entryId, const UcEosConfig& config)
{
    const LibraryGame* existing = m_store->gameById(entryId);
    if (!existing || existing->installPath.isEmpty())
        return false;
    if (inspectReFix(*existing).present())
        return false;
    const LibraryGame current = *existing;
    auto normalized = normalizeUcEosConfig(config);
    normalized.disableSteamAccounts = ucEosDefaultsSteamAccounts(realSteamAppId(current)) && !normalized.steamAccounts;
    if (installedSteamApiMode(current.installPath) == SteamApiMode::UcOnline2
        && !setUcEosConfig(current.installPath, normalized)) {
        if (m_hooks.notice)
            m_hooks.notice(QCoreApplication::translate(
                "Core", "Could not update the EOS plugin settings in union-crax.ini."));
        return false;
    }
    invalidateInstallProbe(entryId);
    if (m_store->eosConfig(current) != normalized) {
        m_store->setEosConfig(current, normalized);
        sync();
    }
    return true;
}

bool LibraryController::setGameUcPhotonConfig(const QString& entryId, const UcPhotonConfig& config)
{
    const LibraryGame* existing = m_store->gameById(entryId);
    if (!existing || existing->installPath.isEmpty())
        return false;
    if (inspectReFix(*existing).present())
        return false;
    const LibraryGame current = *existing;
    auto normalized = normalizeUcPhotonConfig(config);
    normalized.mode = ucPhotonPreferenceMode(normalized);
    LibraryGame updated = current;
    updated.ucPhotonConfig = normalized;
    if (installedSteamApiMode(current.installPath) == SteamApiMode::UcOnline2) {
        QString error;
        if (!prepareUcMultiplayer(current.installPath, realSteamAppId(current), &error, &updated, nullptr, true)) {
            invalidateInstallProbe(entryId);
            if (m_hooks.notice)
                m_hooks.notice(error.isEmpty() ? QCoreApplication::translate(
                    "Core", "Could not apply Photon settings. Check the game ID and compatibility files.")
                    : error);
            return false;
        }
    }
    invalidateInstallProbe(entryId);
    if (m_store->photonConfig(current) != normalized) {
        m_store->setPhotonConfig(current, normalized);
        sync();
    }
    return true;
}

void LibraryController::setGameOnlineFixEnabled(const QString& entryId, bool enabled)
{
    const LibraryGame* existing = m_store->gameById(entryId);
    if (!existing || existing->installPath.isEmpty())
        return;
    if (installedSteamApiMode(existing->installPath) != SteamApiMode::Original || inspectReFix(*existing).present())
        return;
    QString error;
    if (enabled && detectUnsteamOverlay(existing->installPath).enabled) {
        QString unsteamError;
        setUnsteamOverlayEnabled(existing->installPath, false, &unsteamError);
        if (m_hooks.notice) {
            m_hooks.notice(QCoreApplication::translate(
                "Core", "Turned Unsteam off - only one Steam compatibility layer can run "
                        "at a time."));
        }
    }
    if (!setOnlineFixOverlayEnabled(existing->installPath, enabled, &error)) {
        if (m_hooks.notice && !error.isEmpty())
            m_hooks.notice(error);
        return;
    }
    // Refresh DLC unlocks so SmokeAPI stays out from under Online Fix.
    if (m_plugins) {
        if (ISourcePlugin* plugin = m_plugins->plugin(existing->sourceId)) {
            QStringList enabledIds;
            enabledIds.reserve(existing->components.size());
            for (const InstalledComponent& component : existing->components) {
                if (component.installed && component.enabled)
                    enabledIds.append(component.id);
            }
            if (!plugin->applySelectedDlc(*existing, enabledIds) && m_hooks.notice) {
                m_hooks.notice(
                    QCoreApplication::translate("Core", "Couldn't update DLC unlocks."));
            }
        }
    }
    sync();
}

void LibraryController::setGameAddonEnabled(const QString& entryId, const QString& addonId,
                                            bool enabled)
{
    const LibraryGame* existing = m_store->gameById(entryId);
    if (!existing || addonId.isEmpty())
        return;

    LibraryGame game = *existing;
    bool found = false;
    for (InstalledComponent& component : game.components) {
        if (component.id != addonId)
            continue;
        if (!component.installed)
            return;
        if (component.enabled == enabled)
            return;
        component.enabled = enabled;
        found = true;
        break;
    }
    if (!found)
        return;

    QStringList enabledIds;
    enabledIds.reserve(game.components.size());
    for (const InstalledComponent& component : game.components) {
        if (component.installed && component.enabled)
            enabledIds.append(component.id);
    }

    if (m_plugins) {
        if (ISourcePlugin* plugin = m_plugins->plugin(game.sourceId)) {
            if (!plugin->applySelectedDlc(game, enabledIds)) {
                if (m_hooks.notice) {
                    m_hooks.notice(
                        QCoreApplication::translate("Core", "Couldn't update DLC unlocks."));
                }
                return;
            }
        }
    }

    m_store->upsertGame(game);
    sync();
}

void LibraryController::healInstalledAddons(const QString& entryId)
{
    const LibraryGame* existing = m_store->gameById(entryId);
    if (!existing || existing->installPath.isEmpty() || existing->components.isEmpty())
        return;
    if (!QFileInfo::exists(existing->installPath))
        return;

    QSet<QString> fromMarker;
    const QString markerPath = existing->installPath + QStringLiteral("/.arachnel-steamidra");
    QFile marker(markerPath);
    if (marker.open(QIODevice::ReadOnly)) {
        const QJsonObject root = QJsonDocument::fromJson(marker.readAll()).object();
        for (const QJsonValue& v : root.value(QStringLiteral("selectedDlc")).toArray()) {
            const QString id = v.toString();
            if (!id.isEmpty())
                fromMarker.insert(id);
        }
    }

    LibraryGame game = *existing;
    bool changed = false;
    for (InstalledComponent& component : game.components) {
        if (component.installed)
            continue;
        // Only ids listed in the install marker were actually selected.
        // Empty selectedDlc means "no DLC" - never mark everything installed.
        if (!fromMarker.isEmpty() && fromMarker.contains(component.id)) {
            component.installed = true;
            changed = true;
        }
    }
    if (changed) {
        m_store->upsertGame(game);
        sync();
    }

    // Always push current enabled set into Steam lua (fixes toggles that only flipped UI).
    QStringList enabledIds;
    for (const InstalledComponent& component : game.components) {
        if (component.installed && component.enabled)
            enabledIds.append(component.id);
    }
    if (m_plugins) {
        if (ISourcePlugin* plugin = m_plugins->plugin(game.sourceId)) {
            if (!plugin->applySelectedDlc(game, enabledIds) && m_hooks.notice) {
                m_hooks.notice(
                    QCoreApplication::translate("Core", "Couldn't update DLC unlocks."));
            }
        }
    }
}

namespace {

QString comparablePath(const QString& path, bool resolveSymlinks = false)
{
    const QFileInfo info(path);
    const QString canonical = resolveSymlinks ? info.canonicalFilePath() : QString();
    QString clean = QDir::cleanPath(QDir::fromNativeSeparators(
        canonical.isEmpty() ? info.absoluteFilePath() : canonical));
#if defined(Q_OS_WIN)
    clean = clean.toCaseFolded();
#endif
    return clean;
}

// True when `inner` is `outer` or lies somewhere below it.
bool pathWithin(const QString& outer, const QString& inner)
{
    if (outer.isEmpty() || inner.isEmpty())
        return false;
    if (inner == outer)
        return true;
    const QString prefix = outer.endsWith(QLatin1Char('/')) ? outer : outer + QLatin1Char('/');
    return inner.startsWith(prefix);
}

bool containsProtectedPath(const QString& target, const QString& canonicalTarget, const QString& path)
{
    return !path.isEmpty()
        && (pathWithin(target, comparablePath(path))
            || pathWithin(canonicalTarget, comparablePath(path, true)));
}

} // namespace

bool LibraryController::canWipePaths(const QStringList& paths) const
{
    return pathsHoldingOtherData({}, paths).isEmpty();
}

QStringList LibraryController::pathsHoldingOtherData(const QString& gameId,
                                                     const QStringList& paths) const
{
    QStringList keep;
    if (m_settings) {
        for (const StorageLibrary& library : m_settings->storageLibraries()->libraries()) {
            keep.append(m_settings->storageLibraries()->libraryPath(library.id));
            keep.append(m_settings->storageLibraries()->downloadsPath(library.id));
        }
        keep.append(m_settings->resolvedLibraryRoot());
        keep.append(m_settings->resolvedDownloadsRoot());
    }
    keep.append(QDir::homePath());
    QStringList others;
    for (const LibraryGame& other : m_store->games()) {
        if (other.id == gameId)
            continue;
        others.append(other.installPath);
        others.append(other.downloadPath);
    }

    if (m_jobs) {
        for (const auto& job : m_jobs->jobs()) {
            if (!gameId.isEmpty() && (job.entryId == gameId || job.parentEntryId == gameId))
                continue;
            keep.append(job.savePath);
            keep.append(job.artifactPath);
        }
    }

    QStringList unsafe;
    for (const QString& path : paths) {
        const QString target = comparablePath(path);
        const QString canonicalTarget = comparablePath(path, true);
        bool holds = QDir(path).isRoot();
        for (const QString& root : keep) {
            // A library or downloads root itself, or anything above it.
            if (!holds && containsProtectedPath(target, canonicalTarget, root))
                holds = true;
        }
        for (const QString& other : others) {
            if (!holds && !other.isEmpty()
                && (containsProtectedPath(target, canonicalTarget, other)
                    || pathWithin(comparablePath(other), target)
                    || pathWithin(comparablePath(other, true), canonicalTarget)))
                holds = true;
        }
        if (holds)
            unsafe.append(path);
    }
    return unsafe;
}

void LibraryController::removeGame(const QString& gameId, bool deleteFiles)
{
    const LibraryGame* game = m_store->gameById(gameId);
    if (!game)
        return;
    if (m_hooks.gameInUse && m_hooks.gameInUse(gameId)) {
        if (m_hooks.notice)
            m_hooks.notice(QCoreApplication::translate("Core", "Stop the game before removing it."));
        return;
    }
    if (m_jobs) {
        for (const auto& job : m_jobs->jobs()) {
            if (job.entryId == gameId && job.kind == JobKind::Move && !isJobTerminal(job.status)) {
                if (m_hooks.notice)
                    m_hooks.notice(QCoreApplication::translate("Core", "Wait for the move to finish before removing the game."));
                return;
            }
        }
    }
    const LibraryGame removed = *game;

    QStringList pathsToDelete;
    if (deleteFiles) {
        auto appendUnique = [&pathsToDelete](const QString& path) {
#if defined(Q_OS_WIN)
            constexpr auto sensitivity = Qt::CaseInsensitive;
#else
            constexpr auto sensitivity = Qt::CaseSensitive;
#endif
            if (!path.isEmpty() && !pathsToDelete.contains(path, sensitivity))
                pathsToDelete.append(path);
        };
        if (removed.installPath.isEmpty()) {
            const QString libraryId =
                removed.libraryId.isEmpty() ? m_settings->defaultLibraryId() : removed.libraryId;
            appendUnique(m_settings->gameDirFor(libraryId, gameId));
        } else {
            appendUnique(removed.installPath);
        }
        appendUnique(removed.downloadPath);

        // A manual install records whatever folder the user picked, which can be a
        // shared games folder. Never wipe a folder that also holds a library root or
        // another game.
        const QStringList unsafe = pathsHoldingOtherData(gameId, pathsToDelete);
        for (const QString& path : unsafe)
            pathsToDelete.removeAll(path);
        if (!unsafe.isEmpty() && m_hooks.notice) {
            m_hooks.notice(QCoreApplication::translate(
                               "Core", "Left %1 in place: it overlaps another game, download or library folder.")
                               .arg(QDir::toNativeSeparators(unsafe.join(QStringLiteral(", ")))));
        }
    }

    m_store->removeGame(gameId);
    m_store->save();
    if (m_hooks.removeJobs)
        m_hooks.removeJobs(gameId);
    sync();

    if (pathsToDelete.isEmpty()) {
        if (m_hooks.notice)
            m_hooks.notice(QCoreApplication::translate("Core", "Game removed: %1").arg(removed.title));
        return;
    }

    // Drop from library immediately; wipe folders on a worker thread so the UI stays responsive.
    if (m_hooks.deleteGameFilesAsync) {
        if (m_hooks.notice) {
            m_hooks.notice(
                QCoreApplication::translate("Core", "Removing %1...").arg(removed.title));
        }
        m_hooks.deleteGameFilesAsync(pathsToDelete, removed.title);
        return;
    }

    QString error;
    for (const QString& path : pathsToDelete)
        removePathRecursive(path, &error);
    if (m_hooks.notice) {
        if (!error.isEmpty())
            m_hooks.notice(error);
        else
            m_hooks.notice(QCoreApplication::translate("Core", "Game removed: %1").arg(removed.title));
    }
}

void LibraryController::removeEntry(const QString& entryId, bool deleteFiles)
{
    if (m_store->gameById(entryId)) {
        removeGame(entryId, deleteFiles);
        return;
    }
    if (m_hooks.removeJobs)
        m_hooks.removeJobs(entryId);
}

void LibraryController::moveGame(const QString& gameId, const QString& targetLibraryId)
{
    if (targetLibraryId.isEmpty()) {
        m_hooks.notice(QCoreApplication::translate("Core", "No destination library selected"));
        return;
    }
    const LibraryGame* existing = m_store->gameById(gameId);
    if (!existing) {
        m_hooks.notice(QCoreApplication::translate("Core", "Game not found"));
        return;
    }
    LibraryGame game = *existing;
    const QString sourceId = game.libraryId.isEmpty() ? m_settings->defaultLibraryId() : game.libraryId;
    if (sourceId == targetLibraryId) {
        m_hooks.notice(QCoreApplication::translate("Core", "Game is already on this library"));
        return;
    }

    for (const JobEntry& job : m_jobs->jobs()) {
        if ((job.entryId != gameId && job.parentEntryId != gameId) || isJobTerminal(job.status))
            continue;
        m_hooks.notice(QCoreApplication::translate("Core", "Finish the active job before moving %1").arg(game.title));
        return;
    }

    const QString sourceDir = m_settings->gameDirFor(sourceId, gameId);
    const QString targetDir = m_settings->gameDirFor(targetLibraryId, gameId);

    // The recorded install path wins: a folder named after the id may be another game's.
    const QString fromPath = game.installPath.isEmpty() ? sourceDir : game.installPath;
    if (fromPath.isEmpty() || !QDir(fromPath).exists()) {
        m_hooks.notice(QCoreApplication::translate("Core", "Game files are unavailable: %1").arg(game.title));
        return;
    }

    if (!pathsHoldingOtherData(gameId, {fromPath}).isEmpty()) {
        m_hooks.notice(QCoreApplication::translate("Core", "Cannot move a shared game folder: %1").arg(fromPath));
        return;
    }

    if (!m_hooks.moveGameAsync) {
        QString error, cleanupWarning;
        QDir().mkpath(QFileInfo(targetDir).absolutePath());
        if (!movePathRecursive(fromPath, targetDir, &error, {}, &cleanupWarning)) {
            m_hooks.notice(QCoreApplication::translate("Core", "Could not move: %1").arg(error));
            return;
        }
        finalizeMovedGame(gameId, targetLibraryId, fromPath, targetDir);
        m_hooks.notice(cleanupWarning.isEmpty()
            ? QCoreApplication::translate("Core", "Game moved: %1").arg(game.title) : cleanupWarning);
        return;
    }

    GameMoveWork work;
    work.gameId = gameId;
    work.title = game.title;
    work.coverUrl = game.coverUrl;
    work.sourceId = game.sourceId;
    work.fromPath = fromPath;
    work.toPath = targetDir;
    work.sourceLibraryId = sourceId;
    work.targetLibraryId = targetLibraryId;
    m_hooks.notice(QCoreApplication::translate("Core", "Moving %1…").arg(game.title));
    m_hooks.moveGameAsync(work);
}

void LibraryController::finalizeMovedGame(const QString& gameId, const QString& targetLibraryId,
                                          const QString& fromPath, const QString& toPath)
{
    const LibraryGame* existing = m_store->gameById(gameId);
    if (!existing)
        return;

    LibraryGame game = *existing;
    game.libraryId = targetLibraryId;
    game.installPath = relocatePathPrefix(game.installPath, fromPath, toPath);
    if (game.installPath.isEmpty() || !QDir(game.installPath).exists())
        game.installPath = toPath;
    game.executableOverride = relocatePathPrefix(game.executableOverride, fromPath, toPath);
    // Archives under the separate downloads root did not move.
    game.downloadPath = relocatePathPrefix(game.downloadPath, fromPath, toPath);
    for (auto& option : game.launchOptions) {
        option.executable = relocatePathPrefix(option.executable, fromPath, toPath);
        option.workingDirectory = relocatePathPrefix(option.workingDirectory, fromPath, toPath);
    }

    // Absolute launch paths inside steamidra marker must follow the folder.
    rewritePathPrefixInFile(toPath + QStringLiteral("/.arachnel-steamidra"), fromPath, toPath);

    m_store->upsertGame(game);
    sync();
}

QVariantList LibraryController::gamesOnLibrary(const QString& libraryId) const
{
    const QString id = libraryId.isEmpty() ? m_settings->defaultLibraryId() : libraryId;
    QVariantList rows;
    for (const LibraryGame& game : m_store->games()) {
        if ((game.libraryId.isEmpty() ? m_settings->defaultLibraryId() : game.libraryId) != id)
            continue;
        QVariantMap row;
        row.insert(QStringLiteral("gameId"), game.id);
        row.insert(QStringLiteral("title"), game.title);
        row.insert(QStringLiteral("coverUrl"), game.coverUrl);
        row.insert(QStringLiteral("sizeLabel"), game.sizeLabel);
        row.insert(QStringLiteral("installPath"), game.installPath);
        row.insert(QStringLiteral("version"), game.version);
        rows.append(row);
    }
    return rows;
}

bool LibraryController::removeStorageLibrary(const QString& libraryId, bool force)
{
    if (!m_settings || libraryId.isEmpty())
        return false;

    auto* storage = m_settings->storageLibraries();
    if (!storage || storage->count() <= 1)
        return false;

    int gameCount = 0;
    for (const LibraryGame& game : m_store->games()) {
        const QString gid = game.libraryId.isEmpty() ? m_settings->defaultLibraryId() : game.libraryId;
        if (gid == libraryId)
            ++gameCount;
    }

    if (gameCount > 0 && !force)
        return false;

    QString fallbackId;
    for (const StorageLibrary& library : storage->libraries()) {
        if (library.id != libraryId) {
            fallbackId = library.id;
            if (library.isDefault)
                break;
        }
    }
    if (fallbackId.isEmpty())
        return false;

    if (gameCount > 0) {
        for (LibraryGame game : m_store->games()) {
            const QString gid =
                game.libraryId.isEmpty() ? m_settings->defaultLibraryId() : game.libraryId;
            if (gid != libraryId)
                continue;
            // Keep install paths as-is; only detach from the removed drive entry.
            game.libraryId = fallbackId;
            m_store->upsertGame(game);
        }
        m_store->save();
        sync();
    }

    if (!storage->removeLibrary(libraryId))
        return false;

    if (m_hooks.notice) {
        if (gameCount > 0) {
            m_hooks.notice(
                QCoreApplication::translate("Core",
                                            "Drive removed. %1 game(s) kept on disk and listed "
                                            "under another drive.")
                    .arg(gameCount));
        } else {
            m_hooks.notice(QCoreApplication::translate("Core", "Drive removed"));
        }
    }
    return true;
}

namespace {

QString guessSourceIdFromFolder(const QString& folderName)
{
    const int dash = folderName.indexOf(QLatin1Char('-'));
    if (dash <= 0)
        return {};
    return folderName.left(dash);
}

QString titleFromFolderName(const QString& folderName, const QString& sourceId)
{
    QString rest = folderName;
    if (!sourceId.isEmpty() && rest.startsWith(sourceId + QLatin1Char('-'), Qt::CaseInsensitive))
        rest = rest.mid(sourceId.size() + 1);
    rest.replace(QLatin1Char('-'), QLatin1Char(' '));
    rest = rest.simplified();
    if (rest.isEmpty())
        return folderName;
    QStringList words = rest.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    for (QString& word : words) {
        if (word.size() == 1)
            word = word.toUpper();
        else
            word = word.left(1).toUpper() + word.mid(1);
    }
    return words.join(QLatin1Char(' '));
}

QString pluginDisplayName(PluginHost* plugins, const QString& sourceId)
{
    if (!plugins || sourceId.isEmpty())
        return sourceId;
    for (const SourcePluginInfo& info : plugins->pluginInfos()) {
        if (info.id == sourceId)
            return info.name.isEmpty() ? sourceId : info.name;
    }
    return sourceId;
}

// Game ids name folders (gameDirFor), so a marker id must be a plain folder name.
bool isUsableMarkerId(const QString& id)
{
    if (id.isEmpty() || id == QStringLiteral(".") || id == QStringLiteral(".."))
        return false;
    for (const QChar ch : id) {
        if (ch == QLatin1Char('/') || ch == QLatin1Char('\\') || ch == QLatin1Char(':')
            || ch.category() == QChar::Other_Control)
            return false;
    }
    return true;
}

bool installPathTaken(const LibraryStore* store, const QString& installPath)
{
    const QString clean = QDir::cleanPath(installPath);
    for (const LibraryGame& game : store->games()) {
        if (game.installPath.isEmpty())
            continue;
        if (QDir::cleanPath(game.installPath).compare(clean, Qt::CaseInsensitive) == 0)
            return true;
    }
    return false;
}

bool canScanDirectory(const QFileInfo& info)
{
    if (!info.isDir() || !info.isReadable())
        return false;
#ifdef Q_OS_UNIX
    return info.isExecutable(); // Directory traversal requires search permission.
#else
    return true;
#endif
}

void discoverInstall(const QFileInfo& folder, const QString& libraryId,
                     const LibraryController::ScanInput& input,
                     QVector<LibraryController::ScanCandidate>& out)
{
    const QString folderName = folder.fileName();
    if (folderName.compare(QStringLiteral("downloads"), Qt::CaseInsensitive) == 0)
        return;

    auto& report = *input.report;
    const QString installPath = QDir::cleanPath(folder.absoluteFilePath());
    if (input.knownPaths.contains(installPath.toLower())) {
        ++report.skipped;
        return;
    }

    // Only folders Sprout itself installed (marker written on commit).
    if (!hasInstallMarker(installPath))
        return;
    const InstallMarker marker = readInstallMarker(installPath);
    const QString markerId = marker.id.trimmed();
    const QString id = isUsableMarkerId(markerId) ? markerId : folderName;
    if (input.knownIds.contains(id)) {
        ++report.skipped;
        return;
    }

    const QString executable = findGameExecutableInTree(installPath);
    if (executable.isEmpty()) {
        ++report.unavailable;
        return;
    }

    LibraryController::ScanCandidate c;
    c.id = id;
    c.folderName = folderName;
    c.installPath = installPath;
    c.executable = executable;
    c.libraryId = libraryId;
    const QString markerSourceId = marker.sourceId.trimmed();
    c.sourceIdFromMarker = !markerSourceId.isEmpty();
    c.sourceId = c.sourceIdFromMarker ? markerSourceId : guessSourceIdFromFolder(folderName);
    c.versionFromMarker = !marker.version.isEmpty() || !marker.uploadDate.isEmpty();
    c.version = marker.version;
    c.uploadDate = marker.uploadDate;
    out.append(std::move(c));
}

} // namespace

int LibraryController::scanInstalledGames()
{
    return commitScanCandidates(discoverInstallCandidates(scanInput()));
}

LibraryController::ScanInput LibraryController::scanInput()
{
    ScanInput input;
    if (!m_activeScan.expired())
        return input;
    input.report = std::make_shared<ScanReport>();
    m_activeScan = input.report;
    if (!m_settings || !m_store)
        return input;
    input.libraries = m_settings->storageLibraries()->libraries();
    for (const LibraryGame& game : m_store->games()) {
        input.knownIds.insert(game.id);
        if (!game.installPath.isEmpty())
            input.knownPaths.insert(QDir::cleanPath(game.installPath).toLower());
    }
    return input;
}

QVector<LibraryController::ScanCandidate> LibraryController::discoverInstallCandidates(const ScanInput& input)
{
    QVector<ScanCandidate> out;
    if (!input.report)
        return out;
    auto& report = *input.report;
    for (const StorageLibrary& library : input.libraries) {
        const QString rootPath = QDir::fromNativeSeparators(library.path.trimmed());
        if (rootPath.isEmpty() || !canScanDirectory(QFileInfo(rootPath))) {
            ++report.inaccessible;
            continue;
        }

        ++report.scanned;
        QDir root(rootPath);
        const QFileInfoList dirs =
            root.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
        for (const QFileInfo& folder : dirs)
            discoverInstall(folder, library.id, input, out);
    }
    return out;
}

void LibraryController::stampKnownInstalls()
{
    // Stamp known library installs so re-scan keeps only Arachnel-managed folders.
    for (const LibraryGame& game : m_store->games()) {
        if (game.installPath.isEmpty() || !QFileInfo::exists(game.installPath))
            continue;
        const bool knowsVersion = !game.version.isEmpty() || !game.uploadDate.isEmpty();
        bool stamp = !hasInstallMarker(game.installPath);
        if (!stamp && knowsVersion) {
            // Older markers carry no version: add it while the library still knows it.
            const InstallMarker marker = readInstallMarker(game.installPath);
            stamp = marker.version.isEmpty() && marker.uploadDate.isEmpty();
        }
        if (stamp)
            writeInstallMarker(game.installPath, game.id, game.sourceId, game.version,
                               game.uploadDate);
    }
}

void LibraryController::applyCatalogToRecoveredGame(LibraryGame& game, const ScanCandidate& c,
                                                    const CatalogEntry& entry) const
{
    game.title = entry.title;
    if (entry.coverUrl.startsWith(QStringLiteral("file:")))
        game.coverUrl = entry.coverUrl;
    // A marker without a source (older installs) falls back to the catalog's, then the guess.
    if (!c.sourceIdFromMarker && !entry.sourceId.isEmpty()) {
        game.sourceId = entry.sourceId;
        game.sourceName = pluginDisplayName(m_plugins, game.sourceId);
    }
    // An older marker has no installed version: assume the catalog's, as rescans
    // always did, so later catalog updates are still detected.
    if (!c.versionFromMarker) {
        game.version = entry.version;
        game.uploadDate = entry.uploadDate;
    }
    game.description = entry.description;
    game.genres = entry.genres;
    if (entry.hasDrm)
        game.drmFlagged = true;
    game.sizeLabel = entry.sizeLabel;
    game.magnetUri = entry.magnetUris.value(0);
    game.steamAppId = entry.steamAppId;
    game.installKind = entry.installKind;
    QVector<InstalledComponent> components;
    components.reserve(entry.addons.size());
    for (const auto& addon : entry.addons)
        components.append({addon.id, addon.title, addon.uploadDate, false});
    game.components = components;
}

int LibraryController::commitScanCandidates(const QVector<ScanCandidate>& candidates, ScanReport* report)
{
    if (!m_settings || !m_store)
        return 0;

    // Legacy marker migration belongs to startup. A manual refresh must not
    // synchronously probe every known install (including disconnected drives).
    if (!report)
        stampKnownInstalls();

    int added = 0;
    for (const ScanCandidate& c : candidates) {
        const auto root = m_settings->storageLibraries()->libraryPath(c.libraryId);
        if (root.isEmpty() || QDir(root).absolutePath() != QFileInfo(c.installPath).absolutePath()
            || !QFileInfo::exists(c.executable)) {
            if (report)
                ++report->unavailable;
            continue;
        }
        if (m_store->gameById(c.id) || installPathTaken(m_store, c.installPath)) {
            if (report)
                ++report->skipped;
            continue;
        }

        LibraryGame game;
        game.id = c.id;
        game.installPath = c.installPath;
        game.executableOverride = c.executable;
        game.libraryId = c.libraryId;
        game.sourceId = c.sourceId;
        game.sourceName = pluginDisplayName(m_plugins, c.sourceId);
        game.version = c.version;
        game.uploadDate = c.uploadDate;
        game.installKind = InstallKind::PortableArchive;

        if (m_hooks.findCatalogEntry) {
            if (const CatalogEntry* entry = m_hooks.findCatalogEntry(c.id))
                applyCatalogToRecoveredGame(game, c, *entry);
        }

        if (game.title.isEmpty())
            game.title = titleFromFolderName(c.folderName, game.sourceId);

        if (m_hooks.detectInstallKind)
            game.installKind = m_hooks.detectInstallKind(game.sourceId, c.installPath);

        if (game.steamAppId.isEmpty() && m_metadata) {
            const GameMetadata meta = m_metadata->metadataForTitle(game.title);
            game.steamAppId = meta.steamAppId;
        }

        m_store->upsertGame(game);
        ++added;
    }

    if (added > 0) {
        m_store->save();
        sync();
    }
    return added;
}

} // namespace arachnel::core
