#include "plugin_host.h"

#include "crash_log.h"
#include "catalog_types.h"
#include "plugin_api.h"
#include "plugin_version.h"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutexLocker>
#include <QProcess>
#include <QPointer>
#include <algorithm>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QTimer>
#include <QUrl>
#include <QtConcurrent>

#if defined(Q_OS_WIN)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace arachnel::core {

namespace {

QThreadPool* pluginWorkerPool()
{
    // Owned downloads and installs run for minutes to hours. On the global pool
    // (idealThreadCount() slots, 8 on a typical box) a few of them starve every
    // other QtConcurrent user - catalog loads, cover fetches, install-kind
    // probes - and a main-thread waitForFinished() on a future that is still
    // *queued* behind them can never return. That reads to the user as a frozen
    // UI and, before the watchdog was fixed, as a crash at the 140s mark.
    //
    // Intentionally leaked: a static QThreadPool would block process exit
    // waiting for a download that is still running.
    static QThreadPool* pool = []() {
        auto* created = new QThreadPool;
        created->setMaxThreadCount(32);
        return created;
    }();
    return pool;
}

} // namespace

QString PluginHost::pluginIdForInstance(const ISourcePlugin* instance) const
{
    if (!instance)
        return {};
    for (auto it = m_plugins.constBegin(); it != m_plugins.constEnd(); ++it) {
        if (it.value() && it.value()->instance == instance)
            return it.key();
    }
    return {};
}

void PluginHost::trackPluginWorker(const QString& pluginId, QFuture<void> future, const QString& jobId)
{
    QMutexLocker lock(&m_pluginWorkerMutex);
    // Drop finished slots so the list does not grow forever across many installs.
    QList<PluginWorker> live;
    live.reserve(m_pluginWorkerFutures.size() + 1);
    for (auto& existing : m_pluginWorkerFutures) {
        if (!existing.future.isFinished())
            live.append(std::move(existing));
    }
    live.append({pluginId, std::move(future), jobId});
    m_pluginWorkerFutures.swap(live);
}

void PluginHost::waitForInFlightPluginWorkers(const QString& pluginId)
{
    // Only workers holding ISourcePlugin* into the library being unloaded have to
    // finish. Waiting on every plugin's workers froze the UI for the length of an
    // unrelated download - installing any plugin blocked on, say, a multi-hour
    // Steam depot download owned by steamidra.
    for (;;) {
        QList<PluginWorker> waiting;
        {
            QMutexLocker lock(&m_pluginWorkerMutex);
            QList<PluginWorker> keep;
            keep.reserve(m_pluginWorkerFutures.size());
            for (auto& entry : m_pluginWorkerFutures) {
                if (pluginId.isEmpty() || entry.pluginId == pluginId)
                    waiting.append(std::move(entry));
                else
                    keep.append(std::move(entry));
            }
            m_pluginWorkerFutures.swap(keep);
        }
        if (waiting.isEmpty())
            break;
        for (auto& entry : waiting)
            entry.future.waitForFinished();
    }
}

bool PluginHost::hasInFlightPluginWorkers(const QString& pluginId) const
{
    QMutexLocker lock(&m_pluginWorkerMutex);
    for (const auto& entry : m_pluginWorkerFutures) {
        if (!pluginId.isEmpty() && entry.pluginId != pluginId)
            continue;
        if (!entry.future.isFinished())
            return true;
    }
    return false;
}

void PluginHost::runInstallAsync(ISourcePlugin* plugin, const InstallContext& ctx,
                                 InstallCallback callback)
{
    if (!plugin) {
        InstallResult result;
        result.success = false;
        result.error = QCoreApplication::translate("Core", "Plugin not found");
        callback(result);
        return;
    }

    const QString workerPluginId = pluginIdForInstance(plugin);
    QFuture<void> future = QtConcurrent::run(pluginWorkerPool(), [plugin, ctx, callback]() {
        const InstallResult result = plugin->installFromDownload(ctx);
        QObject* app = QCoreApplication::instance();
        if (!app) {
            callback(result);
            return;
        }
        QTimer::singleShot(0, app, [callback, result]() { callback(result); });
    });
    trackPluginWorker(workerPluginId, std::move(future));
}

void PluginHost::runAddonInstallAsync(ISourcePlugin* plugin, const AddonInstallContext& ctx,
                                      InstallCallback callback)
{
    if (!plugin) {
        InstallResult result;
        result.success = false;
        result.error = QCoreApplication::translate("Core", "Plugin not found");
        callback(result);
        return;
    }

    const QString workerPluginId = pluginIdForInstance(plugin);
    QFuture<void> future = QtConcurrent::run(pluginWorkerPool(), [plugin, ctx, callback]() {
        const InstallResult result = plugin->installAddonFromDownload(ctx);
        QObject* app = QCoreApplication::instance();
        if (!app) {
            callback(result);
            return;
        }
        QTimer::singleShot(0, app, [callback, result]() { callback(result); });
    });
    trackPluginWorker(workerPluginId, std::move(future));
}

void PluginHost::setOwnedDownloadLimit(int limit)
{
    m_downloadLimit = qMax(1, limit);
    pumpOwnedDownloads();
}

bool PluginHost::ownedDownloadPending(const QString& jobId) const
{
    return std::any_of(m_pendingDownloads.cbegin(), m_pendingDownloads.cend(),
                       [&](const PendingDownload& item) { return item.context.jobId == jobId; });
}

void PluginHost::runOwnedDownloadAsync(ISourcePlugin* plugin, const InstallContext& ctx,
                                       OwnedProgressCallback onProgress, InstallCallback onFinished)
{
    if (m_stopping->load() || m_runningDownloads.contains(ctx.jobId) || ownedDownloadPending(ctx.jobId))
        return;

    if (plugin && m_runningDownloads.size() >= m_downloadLimit) {
        m_pendingDownloads.append({pluginIdForInstance(plugin), ctx, onProgress, onFinished});
        emit ownedDownloadQueued(ctx.jobId, true);
        return;
    }
    launchOwnedDownload(plugin, ctx, onProgress, onFinished);
}

void PluginHost::pumpOwnedDownloads()
{
    while (!m_stopping->load() && m_runningDownloads.size() < m_downloadLimit) {
        const auto next = std::find_if(m_pendingDownloads.begin(), m_pendingDownloads.end(),
                                       [](const PendingDownload& item) { return !item.paused; });
        if (next == m_pendingDownloads.end())
            return;
        const auto item = *next;
        m_pendingDownloads.erase(next);
        emit ownedDownloadQueued(item.context.jobId, false);
        launchOwnedDownload(plugin(item.pluginId), item.context, item.progress, item.finished);
    }
}

void PluginHost::launchOwnedDownload(ISourcePlugin* plugin, const InstallContext& ctx,
                                     OwnedProgressCallback onProgress, InstallCallback onFinished)
{
    if (!plugin) {
        InstallResult result;
        result.success = false;
        result.error = QCoreApplication::translate("Core", "Plugin not found");
        if (onFinished)
            onFinished(result);
        return;
    }

    const QString workerPluginId = pluginIdForInstance(plugin);
    const auto stopping = m_stopping;
    if (stopping->load()) return;
    m_runningDownloads.insert(ctx.jobId);
    // Worker completion does not drain queued progress. Both callbacks can
    // outlive the host when a controller is torn down between event loop turns.
    const QPointer<PluginHost> host(this);
    const auto finish = [host, id = ctx.jobId, onFinished](const InstallResult& result) {
        if (!host) return;
        host->m_runningDownloads.remove(id);
        if (onFinished) onFinished(result);
        if (host) host->pumpOwnedDownloads();
    };
    QFuture<void> future = QtConcurrent::run(pluginWorkerPool(), [plugin, ctx, onProgress, finish, stopping, host]() {
        if (stopping->load()) return;
        auto progressBridge = [onProgress, stopping, host](const OwnedDownloadProgress& p) {
            if (!onProgress || stopping->load())
                return;
            QObject* app = QCoreApplication::instance();
            if (!app) {
                onProgress(p);
                return;
            }
            QTimer::singleShot(0, app, [onProgress, p, stopping, host]() {
                if (host && !stopping->load())
                    onProgress(p);
            });
        };
        const InstallResult result = plugin->startOwnedDownload(ctx, progressBridge);
        if (stopping->load()) return;
        if (QObject* app = QCoreApplication::instance()) {
            QTimer::singleShot(0, app, [finish, result, stopping]() {
                if (!stopping->load()) finish(result);
            });
        }
    });
    trackPluginWorker(workerPluginId, std::move(future), ctx.jobId);
}

bool PluginHost::ownedDownloadRunning(const QString& jobId) const
{
    if (jobId.isEmpty())
        return false;
    QMutexLocker lock(&m_pluginWorkerMutex);
    for (const auto& worker : m_pluginWorkerFutures) {
        if (worker.jobId == jobId && !worker.future.isFinished())
            return true;
    }
    return false;
}

void PluginHost::requestOwnedDownloadStop()
{
    if (m_stopping->exchange(true)) return;
    m_pendingDownloads.clear();
    QList<PluginWorker> workers;
    {
        QMutexLocker lock(&m_pluginWorkerMutex);
        workers = m_pluginWorkerFutures;
    }
    for (const auto& worker : workers) {
        if (!worker.jobId.isEmpty() && !worker.future.isFinished())
            cancelOwnedDownload(worker.pluginId, worker.jobId);
    }
}

void PluginHost::cancelOwnedDownload(const QString& pluginId, const QString& jobId)
{
    if (m_pendingDownloads.removeIf([&](const PendingDownload& item) {
            return item.context.jobId == jobId;
        }))
        return;
    ISourcePlugin* instance = plugin(pluginId);
    if (!instance)
        return;
    instance->cancelOwnedDownload(jobId);
}

void PluginHost::setOwnedDownloadPaused(const QString& pluginId, const QString& jobId, bool paused)
{
    for (auto& item : m_pendingDownloads) {
        if (item.context.jobId != jobId)
            continue;
        item.paused = paused;
        if (!paused) {
            emit ownedDownloadQueued(jobId, true);
            pumpOwnedDownloads();
        }
        return;
    }
    ISourcePlugin* instance = plugin(pluginId);
    if (!instance)
        return;
    instance->setOwnedDownloadPaused(jobId, paused);
}

bool PluginHost::probeUpdateAsync(const QString& pluginId, const QByteArray& requestJson,
                                  std::function<void(const QByteArray&)> callback)
{
    if (m_stopping->load() || !pluginHasUpdateProbe(pluginId))
        return false;
    const auto it = m_plugins.constFind(pluginId);
    if (it == m_plugins.constEnd() || !it.value())
        return false;
    // Capture the raw C-ABI entry points and raw instance, never the host-side shim. The plugin
    // stays mapped until unloadPlugin() drains every tracked worker for this plugin id.
    ISourcePlugin* instance = it.value()->rawInstance;
    auto probeFn = it.value()->probeUpdateFn;
    auto freeFn = it.value()->sourceFreeFn;
    if (!instance || !probeFn || !freeFn)
        return false;
    const auto stopping = m_stopping;
    const QPointer<PluginHost> host(this);
    QFuture<void> future = QtConcurrent::run(
        pluginWorkerPool(),
        [instance, probeFn, freeFn, requestJson, callback, stopping, host]() {
            QByteArray result;
            if (!stopping->load()) {
                char* buf = nullptr;
                size_t len = 0;
                int rc = -1;
                try {
                    rc = probeFn(instance, requestJson.constData(),
                                 static_cast<size_t>(requestJson.size()), &buf, &len);
                } catch (...) {
                    rc = -3;
                }
                if (buf) {
                    if (rc == 0)
                        result = QByteArray(buf, static_cast<qsizetype>(len));
                    freeFn(buf);
                }
            }
            if (stopping->load())
                return;
            QObject* app = QCoreApplication::instance();
            if (!app)
                return;
            QTimer::singleShot(0, app, [host, stopping, callback, result]() {
                if (!host || stopping->load() || !callback)
                    return;
                callback(result);
            });
        });
    trackPluginWorker(pluginId, std::move(future));
    return true;
}

bool PluginHost::pluginOwnsDownload(const QString& pluginId) const
{
    const auto it = m_plugins.constFind(pluginId);
    if (it == m_plugins.constEnd() || !it.value())
        return false;
    if (it.value()->apiVersion < 3)
        return false;
    return it.value()->info.capabilities.contains(QStringLiteral("owns_download"));
}

int PluginHost::pluginApiVersion(const QString& pluginId) const
{
    const auto it = m_plugins.constFind(pluginId);
    if (it == m_plugins.constEnd() || !it.value())
        return 0;
    return it.value()->apiVersion;
}

bool PluginHost::pluginCatalogEntryLayoutTrusted(const QString& pluginId) const
{
    const auto it = m_plugins.constFind(pluginId);
    if (it == m_plugins.constEnd() || !it.value())
        return false;
    return it.value()->catalogEntryLayoutTrusted;
}

QVector<QPair<QString, QString>> PluginHost::incompatibleDiskPlugins() const
{
    QVector<QPair<QString, QString>> out;
    for (const SourcePluginInfo& disk : diskPluginInfos()) {
        if (hasPlugin(disk.id))
            continue;

        QFile file(disk.pluginRootPath + QStringLiteral("/plugin.json"));
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QJsonObject obj = QJsonDocument::fromJson(file.readAll()).object();
        const QString name = obj.value(QStringLiteral("name")).toString(disk.id);
        const int apiVersion = obj.value(QStringLiteral("apiVersion")).toInt(1);
        const QString minArachnel = obj.value(QStringLiteral("minArachnel")).toString();
        const QString maxArachnel = obj.value(QStringLiteral("maxArachnel")).toString();
        const QString appVersion = QCoreApplication::applicationVersion();

        QString reason;
        if (apiVersion < ARACHNEL_PLUGIN_API_VERSION_MIN
            || apiVersion > ARACHNEL_PLUGIN_API_VERSION) {
            reason = QCoreApplication::translate(
                         "Core",
                         "%1 needs a different Sprout plugin API. Update the app or reinstall "
                         "a matching plugin.")
                         .arg(name);
        } else if (!appVersionInRange(appVersion, minArachnel, maxArachnel)) {
            const QString needMin =
                minArachnel.trimmed().isEmpty() ? QStringLiteral("0.0.0") : minArachnel.trimmed();
            if (!maxArachnel.trimmed().isEmpty()
                && compareAppVersions(appVersion, maxArachnel.trimmed()) > 0) {
                reason = QCoreApplication::translate(
                             "Core",
                             "%1 only supports Sprout up to %2. Install a newer plugin build.")
                             .arg(name, maxArachnel.trimmed());
            } else {
                reason = QCoreApplication::translate(
                             "Core", "%1 needs Sprout %2 or newer. Update the app.")
                             .arg(name, needMin);
            }
        } else {
            reason = QCoreApplication::translate(
                         "Core",
                         "%1 is installed but failed to load. Update Sprout or reinstall the "
                         "plugin.")
                         .arg(name);
        }
        out.append({disk.id, reason});
    }
    return out;
}

QString PluginHost::writablePluginsDir()
{
    const QString base = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (base.isEmpty())
        return {};
    const QString dir = base + QStringLiteral("/plugins");
    QDir().mkpath(dir);
    return dir;
}

bool PluginHost::openWritablePluginsDir()
{
    const QString dir = writablePluginsDir();
    if (dir.isEmpty())
        return false;
    return QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
}


} // namespace arachnel::core
