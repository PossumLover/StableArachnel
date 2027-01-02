#pragma once
#include <atomic>
#include <memory>

#include "plugin_interface.h"
#include "source_plugin_model.h"

#include <QObject>
#include <QFuture>
#include <QHash>
#include <QLibrary>
#include <QMutex>
#include <QPair>
#include <QSet>
#include <QString>
#include <QVector>
#include <cstddef>
#include <functional>

namespace arachnel::core {

struct LoadedPlugin {
    QString rootPath;
    SourcePluginInfo info;
    QLibrary library;
    /** What the host calls: ownedBoundary once loaded, wrapping the shim or rawInstance. */
    ISourcePlugin* instance = nullptr;
    /** What arachnel_plugin_* C exports must be handed - never the shim. */
    ISourcePlugin* rawInstance = nullptr;
    /** Host-allocated shim, deleted on unload (the plugin's own instance is not). */
    ISourcePlugin* ownedShim = nullptr;
    /** Host-allocated PluginBoundaryAdapter around everything the host calls; deleted on unload. */
    ISourcePlugin* ownedBoundary = nullptr;
    /** Vtable layout the plugin was built against. */
    int interfaceRevision = 0;
    void (*destroyFn)(ISourcePlugin*) = nullptr;
    int (*catalogJsonFn)(ISourcePlugin*, char**, size_t*) = nullptr;
    void (*catalogJsonFreeFn)(char*) = nullptr;
    /** Optional catalog-source extension (null when the plugin does not export it). */
    int (*sourceExtVersionFn)() = nullptr;
    int (*catalogSourceFn)(ISourcePlugin*, char**, size_t*) = nullptr;
    int (*normalizeRowsFn)(ISourcePlugin*, const char*, size_t, char**, size_t*) = nullptr;
    void (*sourceFreeFn)(char*) = nullptr;
    /** Optional installed-update probe extension (null when the plugin does not export it). */
    int (*updateProbeExtVersionFn)() = nullptr;
    int (*probeUpdateFn)(ISourcePlugin*, const char*, size_t, char**, size_t*) = nullptr;
    int apiVersion = 0;
    /** True when CatalogEntry sizeof matched (safe for entryById / detectUpdate). */
    bool catalogEntryLayoutTrusted = false;
};

class PluginHost : public QObject
{
    Q_OBJECT

public:
    explicit PluginHost(QObject* parent = nullptr);
    ~PluginHost() override;

    void scan();
    void shutdownPlugins();
    void requestOwnedDownloadStop();
    QVector<SourcePluginInfo> pluginInfos() const;
    ISourcePlugin* plugin(const QString& id) const;
    /**
     * Load catalog entries for a plugin.
     * API 4+: JSON across the DLL boundary (no CatalogEntry layout).
     * API 2/3: calls plugin->catalog() directly.
     */
    QVector<CatalogEntry> loadPluginCatalog(const QString& id) const;
    /**
     * Raw catalog JSON; optional fingerprint out-param. With `persist` (default) the payload is
     * also written to the disk cache; callers that save a parsed snapshot first pass false and
     * persist afterwards, so the cache key and the snapshot never disagree.
     */
    QByteArray loadPluginCatalogPayload(const QString& id, QByteArray* payloadSha = nullptr,
                                        bool persist = true) const;
    bool hasPlugin(const QString& id) const;
    /**
     * True when the plugin exports the optional catalog-source extension at a version this host
     * understands (see plugin_api.h). Never true for plugins that only offer catalog_json.
     */
    bool pluginHasCatalogSource(const QString& id) const;
    /** JSON descriptor from the plugin (empty on failure). Safe to call from a worker. */
    QByteArray pluginCatalogSourceDescriptor(const QString& id) const;
    /** Normalizes one JSON array of raw rows; returns plugin JSON or empty on failure. */
    QByteArray pluginNormalizeRows(const QString& id, const char* rows, size_t len) const;
    /**
     * True when the plugin exports the optional installed-update probe extension at a version
     * this host understands (see plugin_api.h). Absence is normal for older plugins.
     */
    bool pluginHasUpdateProbe(const QString& id) const;
    /**
     * Runs the update probe on a plugin worker thread. Returns false when the plugin does not
     * support probing or the host is stopping; otherwise the callback is queued on the host
     * thread and receives an empty QByteArray on failure. The callback is dropped if the host
     * is torn down or stopping first.
     */
    bool probeUpdateAsync(const QString& pluginId, const QByteArray& requestJson,
                          std::function<void(const QByteArray&)> callback);
    /** True if plugin.json exists under a search root (even if DLL failed to load). */
    bool hasPluginFilesOnDisk(const QString& id) const;
    /** Version from on-disk plugin.json (empty if missing). */
    QString pluginVersionOnDisk(const QString& id) const;
    /** All plugin.json packages under search roots (loaded or not). */
    QVector<SourcePluginInfo> diskPluginInfos() const;
    QStringList pluginIds() const;
    int count() const { return m_plugins.size(); }

    static QString writablePluginsDir();
    static bool openWritablePluginsDir();
    QString lastError() const { return m_lastError; }

    bool installFromArach(const QString& archivePath);
    bool uninstallPlugin(const QString& pluginId);

    using InstallCallback = std::function<void(const InstallResult&)>;
    using OwnedProgressCallback = std::function<void(const OwnedDownloadProgress&)>;
    void runInstallAsync(ISourcePlugin* plugin, const InstallContext& ctx, InstallCallback callback);
    void runAddonInstallAsync(ISourcePlugin* plugin, const AddonInstallContext& ctx,
                              InstallCallback callback);
    void setOwnedDownloadLimit(int limit);
    void runOwnedDownloadAsync(ISourcePlugin* plugin, const InstallContext& ctx,
                               OwnedProgressCallback onProgress, InstallCallback onFinished);
    void cancelOwnedDownload(const QString& pluginId, const QString& jobId);
    void setOwnedDownloadPaused(const QString& pluginId, const QString& jobId, bool paused);
    /** True while a worker for this owned-download job is still inside the plugin. */
    bool ownedDownloadRunning(const QString& jobId) const;
    bool ownedDownloadPending(const QString& jobId) const;

    /** Called immediately before unloading plugin DLLs (wait for catalog futures). */
    /**
     * Called before a plugin library is unloaded. The argument is the plugin
     * being unloaded, or an empty string when every plugin is going away, so the
     * hook only has to drain work that actually touches that library.
     */
    void setBeforeUnloadHook(std::function<void(const QString&)> hook);
    /** Block until install / owned-download workers leave plugin code. */
    /** Empty pluginId means "every plugin". */
    void waitForInFlightPluginWorkers(const QString& pluginId = QString());
    bool hasInFlightPluginWorkers(const QString& pluginId = QString()) const;
    // Register calls submitted by the catalog controller as well as jobs started here.
    void trackPluginWorker(const QString& pluginId, QFuture<void> future, const QString& jobId = {});

    static QStringList pluginSearchRoots();
    /** Copy plugins from install-dir / legacy AppData into the writable plugins folder. */
    static void migratePluginTrees();

    bool pluginOwnsDownload(const QString& pluginId) const;
    int pluginApiVersion(const QString& pluginId) const;
    /**
     * True when CatalogEntry may cross the DLL (entryById / detectUpdate).
     * API 4 JSON catalog still works when this is false.
     */
    bool pluginCatalogEntryLayoutTrusted(const QString& pluginId) const;
    /** Human-readable reason the last loadPluginDir failed (empty if ok). */
    QString lastLoadRejectReason() const { return m_lastLoadRejectReason; }
    /**
     * On-disk plugins that did not load, with a short reason (minArachnel, ABI, …).
     * Used to tell the user to update Arachnel instead of silently skipping.
     */
    QVector<QPair<QString, QString>> incompatibleDiskPlugins() const;

signals:
    void pluginsChanged();
    void ownedDownloadQueued(const QString& jobId, bool queued);

private:
    struct PluginLoad;

    bool validateBundle(const QString& bundleRoot, QString& id);
    bool replacePluginFiles(const QString& id, const QString& targetRoot,
                            const QString& stagingRoot, const QString& backupRoot);
    bool loadInstalledBundle(const QString& id, const QString& targetRoot, const QString& backupRoot);
    bool loadPluginDir(const QString& dirPath);
    void setLoadRejectReason(const QString& reason);
    /** Load one plugin id from disk search roots (no unloadAll). */
    bool loadPluginById(const QString& pluginId);
    void unloadAll();
    /** Drop one loaded plugin (DLL unlock for replace/uninstall). */
    void unloadPlugin(const QString& pluginId);
    static QString resolveLibraryFile(const QString& pluginDir, const QString& libraryBase);
    static bool extractArachArchive(const QString& archivePath, const QString& destDir,
                                    QString* errorOut);
    static bool findPluginBundleRoot(const QString& extractedDir, QString* bundleRootOut);

    QHash<QString, LoadedPlugin*> m_plugins;
    QString m_lastError;
    QString m_lastLoadRejectReason;
    std::function<void(const QString&)> m_beforeUnload;
    int m_scanDepth = 0;
    mutable QMutex m_pluginWorkerMutex;
    struct PluginWorker {
        QString pluginId;
        QFuture<void> future;
        QString jobId;
    };
    QList<PluginWorker> m_pluginWorkerFutures;
    std::shared_ptr<std::atomic_bool> m_stopping = std::make_shared<std::atomic_bool>(false);

    // Managed on the host thread. Never retain a plugin pointer across a queue wait.
    struct PendingDownload {
        QString pluginId;
        InstallContext context;
        OwnedProgressCallback progress;
        InstallCallback finished;
        bool paused = false;
    };
    QList<PendingDownload> m_pendingDownloads;
    QSet<QString> m_runningDownloads;
    int m_downloadLimit = 2;
    void pumpOwnedDownloads();
    void launchOwnedDownload(ISourcePlugin* plugin, const InstallContext& ctx,
                             OwnedProgressCallback onProgress, InstallCallback onFinished);

    QString pluginIdForInstance(const ISourcePlugin* instance) const;
};

} // namespace arachnel::core
