#include "refix_install.h"
#include "game_update_service.h"
#include "version_compare.h"

#include "job_orchestrator.h"
#include "library_store.h"
#include "plugin_host.h"
#include "plugin_interface.h"
#include "settings_store.h"

#include <QDate>
#include <QDateTime>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QPointer>
#include <QRegularExpression>

namespace arachnel::core {

namespace {

constexpr qint64 kProbeFreshMs = 5 * 60 * 1000;
constexpr qint64 kProbeRetryMs = 60 * 1000;

qint64 nowMs()
{
    return QDateTime::currentMSecsSinceEpoch();
}

bool isNumericId(const QString& value)
{
    static const QRegularExpression digits(QStringLiteral("^\\d+$"));
    return digits.match(value).hasMatch();
}

} // namespace

GameUpdateService::GameUpdateService(LibraryStore* store, SettingsStore* settings,
                                     PluginHost* plugins, JobOrchestrator* jobs,
                                     const QVector<CatalogEntry>* catalog, Hooks hooks,
                                     QObject* parent)
    : QObject(parent), m_store(store), m_settings(settings), m_plugins(plugins), m_jobs(jobs),
      m_catalog(catalog), m_hooks(std::move(hooks))
{}

bool GameUpdateService::isRemoteUploadDateNewer(const QString& remote, const QString& local) const
{
    if (remote.isEmpty() || local.isEmpty() || remote == local)
        return false;
    const QDateTime remoteDate = QDateTime::fromString(remote, Qt::ISODate);
    const QDateTime localDate = QDateTime::fromString(local, Qt::ISODate);
    if (remoteDate.isValid() && localDate.isValid())
        return remoteDate > localDate;
    const QDate remoteDay = QDate::fromString(remote.left(10), Qt::ISODate);
    const QDate localDay = QDate::fromString(local.left(10), Qt::ISODate);
    if (remoteDay.isValid() && localDay.isValid())
        return remoteDay > localDay;
    return compareVersionMarkers(remote, local) > 0;
}

bool GameUpdateService::isRemoteVersionNewer(const QString& remote, const QString& local) const
{
    if (remote.isEmpty() || local.isEmpty() || remote == local)
        return false;
    // Steam public buildid (all digits) - any difference means remote moved.
    bool remoteDigits = true, localDigits = true;
    for (const QChar c : remote) {
        if (!c.isDigit()) {
            remoteDigits = false;
            break;
        }
    }
    for (const QChar c : local) {
        if (!c.isDigit()) {
            localDigits = false;
            break;
        }
    }
    // Two build ids: only a higher one is an update. "Any difference" offered a stale feed's
    // older build forever, since the install commit never lets the marker go backwards.
    if (remoteDigits && localDigits)
        return compareVersionMarkers(remote, local) > 0;
    // A build id replacing a date-style marker: the source changed scheme, so it moved.
    if (remoteDigits && QDate::fromString(local.left(10), Qt::ISODate).isValid())
        return true;
    // Catalog often stores YYYY-MM-DD derived from uploadDate.
    const QDate remoteDay = QDate::fromString(remote.left(10), Qt::ISODate);
    const QDate localDay = QDate::fromString(local.left(10), Qt::ISODate);
    if (remoteDay.isValid() && localDay.isValid())
        return remoteDay > localDay;
    return compareVersionMarkers(remote, local) > 0;
}

bool GameUpdateService::gameHasUpdate(const LibraryGame& game, const CatalogEntry& remote) const
{
    if (remote.id.isEmpty())
        return false;

    const bool remoteHasMarkers = !remote.uploadDate.isEmpty() || !remote.version.isEmpty();
    if (remoteHasMarkers) {
        if (ISourcePlugin* plugin = m_plugins ? m_plugins->plugin(game.sourceId) : nullptr) {
            if (m_plugins->pluginCatalogEntryLayoutTrusted(game.sourceId)
                && plugin->detectUpdate(game, remote))
                return true;
        }
        // Fallback for plugins that omit detectUpdate: compare uploadDate / version.
        // Skip when remote markers are missing so we don't stick a false-positive chip.
        if (isRemoteUploadDateNewer(remote.uploadDate, game.uploadDate))
            return true;
        // BuildId / version can move while Ryuu updated_date stays put.
        if (isRemoteVersionNewer(remote.version, game.version))
            return true;
    }

    for (const InstalledComponent& component : game.components) {
        if (!component.installed)
            continue;
        for (const CatalogComponent& addon : remote.addons) {
            if (addon.id == component.id
                && isRemoteUploadDateNewer(addon.uploadDate, component.uploadDate))
                return true;
        }
    }
    return false;
}

const CatalogEntry* GameUpdateService::catalogEntryForId(const QString& id) const
{
    if (m_hooks.findCachedEntry)
        return m_hooks.findCachedEntry(id);
    if (!m_catalog)
        return nullptr;
    for (const CatalogEntry& entry : *m_catalog) {
        if (entry.id == id)
            return &entry;
    }
    return nullptr;
}

QString GameUpdateService::probeAppIdFor(const LibraryGame& game, const CatalogEntry* remote) const
{
    const QString gameAppId = game.steamAppId.trimmed();
    if (isNumericId(gameAppId))
        return gameAppId;
    if (remote) {
        const QString remoteAppId = remote->steamAppId.trimmed();
        if (isNumericId(remoteAppId))
            return remoteAppId;
    }
    if (game.id.startsWith(QStringLiteral("steam-"))) {
        const QString idAppId = game.id.mid(6).trimmed();
        if (isNumericId(idAppId))
            return idAppId;
    }
    return {};
}

void GameUpdateService::invalidateGameProbe(const QString& gameId)
{
    auto it = m_probeStates.find(gameId);
    if (it == m_probeStates.end())
        return;
    ProbeState& state = it.value();
    ++state.generation;
    state.inFlight = false;
    state.foundUpdate = false;
    state.lastCheckedMs = 0;
    state.lastResult.clear();
}

bool GameUpdateService::shouldStartProbe(const LibraryGame& game, const CatalogEntry& remote,
                                         bool forceProbe, QString* appIdOut)
{
    if (!m_plugins || !m_store || game.installPath.trimmed().isEmpty()
        || !QFileInfo(game.installPath).isDir())
        return false;
    if (!m_plugins->pluginHasUpdateProbe(game.sourceId))
        return false;
    const QString appId = probeAppIdFor(game, &remote);
    if (!isNumericId(appId))
        return false;
    if (appIdOut)
        *appIdOut = appId;

    auto it = m_probeStates.find(game.id);
    if (it == m_probeStates.end()) {
        ProbeState state;
        state.installPath = game.installPath;
        state.sourceId = game.sourceId;
        state.appId = appId;
        state.known = true;
        it = m_probeStates.insert(game.id, state);
    } else if (!it->known || it->installPath != game.installPath
               || it->sourceId != game.sourceId || it->appId != appId) {
        ProbeState& state = it.value();
        ++state.generation;
        state.installPath = game.installPath;
        state.sourceId = game.sourceId;
        state.appId = appId;
        state.lastResult.clear();
        state.lastCheckedMs = 0;
        state.inFlight = false;
        state.foundUpdate = false;
        state.known = true;
    }
    ProbeState& state = it.value();
    if (state.inFlight)
        return false;
    if (forceProbe)
        return true;
    if (state.foundUpdate)
        return false;
    if (state.lastCheckedMs > 0) {
        const qint64 elapsed = nowMs() - state.lastCheckedMs;
        if (elapsed >= 0 && elapsed < (state.lastResult == QStringLiteral("up_to_date")
                                           ? kProbeFreshMs
                                           : kProbeRetryMs))
            return false;
    }
    return true;
}

void GameUpdateService::startProbe(const LibraryGame& game, const QString& appId)
{
    auto it = m_probeStates.find(game.id);
    if (it == m_probeStates.end() || it->inFlight || it->appId != appId)
        return;
    const quint64 generation = it->generation;
    it->inFlight = true;

    const QByteArray request = QJsonDocument(QJsonObject{{QStringLiteral("appId"), appId},
                                                         {QStringLiteral("installPath"),
                                                          game.installPath}})
                                   .toJson(QJsonDocument::Compact);
    const QPointer<GameUpdateService> self(this);
    const QString gameId = game.id;
    const QString sourceId = game.sourceId;
    const QString installPath = game.installPath;
    const bool started = m_plugins->probeUpdateAsync(
        sourceId, request,
        [self, gameId, sourceId, installPath, appId, generation](const QByteArray& result) {
            if (!self)
                return;
            self->finishProbe(gameId, sourceId, installPath, appId, generation, result);
        });
    if (!started) {
        auto stateIt = m_probeStates.find(gameId);
        if (stateIt != m_probeStates.end() && stateIt->generation == generation) {
            stateIt->inFlight = false;
            stateIt->lastCheckedMs = nowMs();
            stateIt->lastResult = QStringLiteral("error");
        }
    }
}

void GameUpdateService::finishProbe(const QString& gameId, const QString& sourceId,
                                    const QString& installPath, const QString& appId,
                                    quint64 generation, const QByteArray& response)
{
    auto it = m_probeStates.find(gameId);
    if (it == m_probeStates.end() || it->generation != generation || !it->inFlight
        || it->appId != appId)
        return;
    ProbeState& state = it.value();
    state.inFlight = false;
    state.lastCheckedMs = nowMs();

    QString result = QStringLiteral("error");
    QJsonParseError parseError{};
    const QJsonDocument doc = QJsonDocument::fromJson(response, &parseError);
    if (!response.isEmpty() && parseError.error == QJsonParseError::NoError && doc.isObject()) {
        const QString parsed = doc.object().value(QStringLiteral("result")).toString();
        if (parsed == QStringLiteral("update") || parsed == QStringLiteral("up_to_date")
            || parsed == QStringLiteral("unknown") || parsed == QStringLiteral("error"))
            result = parsed;
    }
    state.lastResult = result;
    if (result == QStringLiteral("update")) {
        const LibraryGame* current = m_store ? m_store->gameById(gameId) : nullptr;
        if (!current || current->installPath != installPath || current->sourceId != sourceId)
            return;
        state.foundUpdate = true;
        if (!current->hasUpdate) {
            LibraryGame updated = *current;
            updated.hasUpdate = true;
            m_store->upsertGame(updated);
            if (m_hooks.syncLibrary)
                m_hooks.syncLibrary();
        }
    } else if (result == QStringLiteral("up_to_date")) {
        const bool wasProbeUpdate = state.foundUpdate;
        state.foundUpdate = false;
        if (wasProbeUpdate && m_store) {
            const LibraryGame* current = m_store->gameById(gameId);
            if (current && current->hasUpdate && current->installPath == installPath
                && current->sourceId == sourceId) {
                const CatalogEntry* remote = catalogEntryForId(gameId);
                if (!remote || !gameHasUpdate(*current, *remote)) {
                    LibraryGame updated = *current;
                    updated.hasUpdate = false;
                    m_store->upsertGame(updated);
                    if (m_hooks.syncLibrary)
                        m_hooks.syncLibrary();
                }
            }
        }
    } else {
        // A failed/unknown probe is not evidence that an already known update disappeared.
    }
}

int GameUpdateService::recalculateLibraryUpdates(bool notify)
{
    return recalculateLibraryUpdatesInternal(notify, false);
}

int GameUpdateService::recalculateLibraryUpdatesInternal(bool notify, bool forceProbe)
{
    if (!m_catalog || m_catalog->isEmpty())
        return 0;
    // Look up only the library's own ids. Indexing all ~125k catalog rows here costs
    // ~100 ms and 75 MB, and this runs after each catalog load and install.
    auto findRemote = [this](const QString& id) -> const CatalogEntry* {
        if (m_hooks.findCachedEntry)
            return m_hooks.findCachedEntry(id);
        for (const CatalogEntry& entry : *m_catalog) {
            if (entry.id == id)
                return &entry;
        }
        return nullptr;
    };

    QVector<LibraryGame> games = m_store->games();
    int updates = 0;
    bool changed = false;
    QSet<QString> skipProbeThisPass;
    for (LibraryGame& game : games) {
        const CatalogEntry* remote = findRemote(game.id);
        const bool catalogUpdate = remote && gameHasUpdate(game, *remote);

        // A probe-found flag is only trusted while it is still present on the library row.
        // Install commit clears hasUpdate before recalculating; that clears the cached probe
        // result here instead of sticking the update chip right back on the fresh install.
        auto stateIt = m_probeStates.find(game.id);
        if (stateIt != m_probeStates.end() && stateIt->foundUpdate && !game.hasUpdate) {
            ++stateIt->generation;
            stateIt->inFlight = false;
            stateIt->foundUpdate = false;
            stateIt->lastCheckedMs = 0;
            stateIt->lastResult.clear();
            skipProbeThisPass.insert(game.id);
        }
        const bool probeUpdate = stateIt != m_probeStates.end() && stateIt->foundUpdate
                                 && game.hasUpdate;
        const bool hasUpdate = catalogUpdate || probeUpdate;
        if (game.hasUpdate != hasUpdate) {
            game.hasUpdate = hasUpdate;
            changed = true;
        }
        if (hasUpdate)
            ++updates;
    }
    // setGames() rewrites library.json: only do it when an update flag actually flipped.
    if (changed) {
        m_store->setGames(games);
        if (m_hooks.syncLibrary)
            m_hooks.syncLibrary();
    }

    // Automatic recalculations probe only installed games the catalog itself could not mark.
    // A manual check (forceProbe) re-probes every installed game that supports the probe so a
    // previously flagged update can clear once the source is up to date. The helper handles
    // throttling and in-flight dedupe, so recalc stays cheap on every catalog load.
    for (const LibraryGame& game : games) {
        if (skipProbeThisPass.contains(game.id))
            continue;
        if (!forceProbe && game.hasUpdate)
            continue;
        const CatalogEntry* remote = findRemote(game.id);
        if (!remote)
            continue;
        QString appId;
        if (!shouldStartProbe(game, *remote, forceProbe, &appId))
            continue;
        startProbe(game, appId);
    }

    if (notify && m_hooks.notice)
        m_hooks.notice(updates ? QStringLiteral("%1 update(s) available").arg(updates)
                               : QStringLiteral("No updates"));
    return updates;
}

void GameUpdateService::checkUpdates(bool catalogAvailable)
{
    if (!catalogAvailable) {
        if (m_hooks.refreshCatalog)
            m_hooks.refreshCatalog();
        return;
    }
    recalculateLibraryUpdatesInternal(true, true);
}

void GameUpdateService::runAutoInstallUpdates()
{
    if (!m_settings->autoInstallUpdates() || !m_catalog)
        return;
    int started = 0;
    for (const LibraryGame& game : m_store->games()) {
        if (!game.hasUpdate || !game.autoUpdate || inspectReFix(game).present()
            || (m_hooks.entryPlayable && !m_hooks.entryPlayable(game.id))
            || (m_hooks.entryHasActiveJob && m_hooks.entryHasActiveJob(game.id))
            || (m_hooks.catalogUpdateHasDlcRisk && m_hooks.catalogUpdateHasDlcRisk(game.id)))
            continue;
        const CatalogEntry* match = catalogEntryForId(game.id);
        if (match) {
            const CatalogEntry& entry = *match;
            const QString libId =
                game.libraryId.isEmpty() ? m_settings->defaultLibraryId() : game.libraryId;
            if (m_plugins && m_plugins->pluginOwnsDownload(entry.sourceId)) {
                if (m_hooks.updateCatalogEntry) {
                    m_hooks.updateCatalogEntry(entry.id);
                    // DLC discovery can defer or reject the request before a job exists.
                    if (m_hooks.entryHasActiveJob && m_hooks.entryHasActiveJob(entry.id))
                        ++started;
                }
            } else {
                started +=
                    !m_jobs
                         ->startCatalogDownload(entry, JobKind::Update, libId)
                         .isEmpty();
            }
        }
    }
    if (started && m_hooks.notice)
        m_hooks.notice(QStringLiteral("Started %1 update(s)").arg(started));
}

} // namespace arachnel::core
