#pragma once

#include "catalog_types.h"
#include "library_model.h"

#include <QHash>
#include <QObject>
#include <QSet>
#include <QString>

#include <functional>

namespace arachnel::core {

class JobOrchestrator;
class LibraryStore;
class PluginHost;
class SettingsStore;

class GameUpdateService : public QObject
{
public:
    struct Hooks {
        std::function<void()> syncLibrary;
        std::function<void(const QString&)> notice;
        std::function<void()> refreshCatalog;
        std::function<bool(const QString&)> entryPlayable;
        std::function<bool(const QString&)> entryHasActiveJob;
        std::function<void(const QString&)> updateCatalogEntry;
        std::function<bool(const QString&)> catalogUpdateHasDlcRisk;
        /** Catalog row for an id via the id index (no scan). Null when not in the catalog. */
        std::function<const CatalogEntry*(const QString&)> findCachedEntry;
    };

    GameUpdateService(LibraryStore* store, SettingsStore* settings, PluginHost* plugins,
                      JobOrchestrator* jobs, const QVector<CatalogEntry>* catalog, Hooks hooks,
                      QObject* parent = nullptr);
    bool gameHasUpdate(const LibraryGame& game, const CatalogEntry& remote) const;
    int recalculateLibraryUpdates(bool notify);
    void checkUpdates(bool catalogAvailable);
    void runAutoInstallUpdates();
    /**
     * Forget any probe result/throttle for a game after its files were replaced, so the next
     * check probes the new install marker instead of trusting an in-flight/stale answer.
     */
    void invalidateGameProbe(const QString& gameId);

private:
    struct ProbeState {
        QString installPath;
        QString sourceId;
        QString appId;
        QString lastResult;
        qint64 lastCheckedMs = 0;
        quint64 generation = 0;
        bool inFlight = false;
        bool foundUpdate = false;
        bool known = false;
    };

    bool isRemoteUploadDateNewer(const QString& remote, const QString& local) const;
    bool isRemoteVersionNewer(const QString& remote, const QString& local) const;
    const CatalogEntry* catalogEntryForId(const QString& id) const;
    QString probeAppIdFor(const LibraryGame& game, const CatalogEntry* remote) const;
    int recalculateLibraryUpdatesInternal(bool notify, bool forceProbe);
    bool shouldStartProbe(const LibraryGame& game, const CatalogEntry& remote, bool forceProbe,
                          QString* appIdOut);
    void startProbe(const LibraryGame& game, const QString& appId);
    void finishProbe(const QString& gameId, const QString& sourceId, const QString& installPath,
                     const QString& appId, quint64 generation, const QByteArray& response);

    LibraryStore* m_store;
    SettingsStore* m_settings;
    PluginHost* m_plugins;
    JobOrchestrator* m_jobs;
    const QVector<CatalogEntry>* m_catalog;
    Hooks m_hooks;
    QHash<QString, ProbeState> m_probeStates;
};

} // namespace arachnel::core
