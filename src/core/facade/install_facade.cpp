#include "core_controller_impl.h"

#include "../util/time_utils.h"
#include <QElapsedTimer>
#include <QFutureWatcher>
#include <QMetaObject>
#include <QPointer>
#include <QThreadPool>
#include <QUuid>
#include <QtConcurrent>

namespace arachnel::core {

InstallFacade::InstallFacade(Services services, QObject* parent)
    : QObject(parent), m_services(services)
{
    // Crash reporter mode has no catalog services and must not start a network client.
    if (services.catalogController) {
        m_torboxCache = new TorBoxCacheService(&services.settings, this);
        connect(m_torboxCache, &TorBoxCacheService::changed, this, &InstallFacade::torboxCacheChanged);
    }
}

void InstallFacade::shutdownDownloads()
{
    if (m_services.jobOrchestrator) {
        m_services.jobOrchestrator->flushPersistence();
        m_services.jobOrchestrator->shutdownDownloads();
    }
    if (m_services.httpSession)
        m_services.httpSession->shutdown();
    if (m_services.torrentSession)
        m_services.torrentSession->shutdown();
}

void InstallFacade::startGameMove(const GameMoveWork& work)
{
    JobEntry job;
    job.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    job.title = QCoreApplication::translate("Core", "Moving %1").arg(work.title);
    job.kind = JobKind::Move;
    job.status = QStringLiteral("moving");
    job.progress = 0;
    job.detail = QCoreApplication::translate("Core", "Preparing…");
    job.entryId = work.gameId;
    job.sourceId = work.sourceId;
    job.coverUrl = work.coverUrl;
    job.libraryId = work.targetLibraryId;
    job.savePath = work.toPath;
    job.createdAt = isoNow();
    m_services.jobs.addJob(job);
    m_services.jobStore.upsertJob(job);

    struct MoveResult {
        QString error;
        QString cleanupWarning;
        qint64 totalBytes = 0;
    };

    auto* watcher = new QFutureWatcher<MoveResult>(this);
    const QString jobId = job.id;
    QObject::connect(watcher, &QFutureWatcher<MoveResult>::finished, this,
                     [this, watcher, work, jobId]() {
                         const MoveResult result = watcher->result();
                         watcher->deleteLater();

                         JobEntry done = m_services.jobStore.jobById(jobId) ? *m_services.jobStore.jobById(jobId)
                                                                   : JobEntry{};
                         if (done.id.isEmpty()) {
                             done.id = jobId;
                             done.kind = JobKind::Move;
                             done.entryId = work.gameId;
                             done.title =
                                 QCoreApplication::translate("Core", "Moving %1").arg(work.title);
                         }
                         done.completedAt =
                             isoNow();

                         if (!result.error.isEmpty()) {
                             done.status = QStringLiteral("failed");
                             done.detail = result.error;
                             done.progress = 0;
                             m_services.jobs.updateJob(done);
                             m_services.jobStore.upsertJob(done);
                             emit noticeRequested(QCoreApplication::translate("Core", "Could not move: %1")
                                            .arg(result.error));
                             return;
                         }

                         if (m_services.libraryController)
                             m_services.libraryController->finalizeMovedGame(
                                 work.gameId, work.targetLibraryId, work.fromPath, work.toPath);

                         done.status = QStringLiteral("completed");
                         done.progress = 100;
                         done.detail.clear();
                         done.bytesDownloaded = result.totalBytes;
                         done.totalBytes = result.totalBytes;
                         m_services.jobs.updateJob(done);
                         m_services.jobStore.upsertJob(done);
                         emit noticeRequested(result.cleanupWarning.isEmpty()
                             ? QCoreApplication::translate("Core", "Game moved: %1").arg(work.title)
                             : result.cleanupWarning);
                     });

    static QThreadPool movePool;
    static bool movePoolReady = false;
    if (!movePoolReady) {
        movePool.setMaxThreadCount(1);
        movePoolReady = true;
    }

    QPointer<InstallFacade> self(this);
    watcher->setFuture(QtConcurrent::run(&movePool, [self, work, jobId]() -> MoveResult {
        MoveResult out;
        out.totalBytes = pathByteSize(work.fromPath);
        QDir().mkpath(QFileInfo(work.toPath).absolutePath());

        QElapsedTimer throttle;
        throttle.start();
        auto publish = [&](qint64 done, qint64 total) {
            if (!self)
                return;
            if (throttle.elapsed() < 200 && done < total)
                return;
            throttle.restart();
            const int pct =
                total > 0 ? static_cast<int>(qMin<qint64>(100, (done * 100) / total)) : 0;
            QMetaObject::invokeMethod(
                self.data(),
                [self, jobId, done, total, pct]() {
                    if (!self)
                        return;
                    const JobEntry* cur = self->m_services.jobStore.jobById(jobId);
                    JobEntry job = cur ? *cur : JobEntry{};
                    if (job.id.isEmpty())
                        return;
                    job.status = QStringLiteral("moving");
                    job.progress = pct;
                    job.bytesDownloaded = done;
                    job.totalBytes = total;
                    job.detail = QCoreApplication::translate("Core", "Copying files…");
                    self->m_services.jobs.updateJob(job);
                    self->m_services.jobStore.upsertJob(job);
                },
                Qt::QueuedConnection);
        };

        QString error;
        if (!movePathRecursive(work.fromPath, work.toPath, &error, publish, &out.cleanupWarning)) {
            out.error = error.isEmpty()
                            ? QCoreApplication::translate("Core", "Move failed")
                            : error;
            return out;
        }
        return out;
    }));
}

void InstallFacade::wipeGameFilesWhenStopped(const QStringList& paths, const QString& title,
                                              int attempt)
{
    // A cancelled plugin worker stops at its next cancel check. Wiping the folder
    // while it still writes leaves part of the game behind, or fails on locked files.
    for (auto it = m_stoppingOwnedJobs.begin(); it != m_stoppingOwnedJobs.end();) {
        if (m_services.pluginHost && m_services.pluginHost->ownedDownloadRunning(*it))
            ++it;
        else
            it = m_stoppingOwnedJobs.erase(it);
    }
    // Steamless alone may take 3 minutes, and a worker past its cleanup step no longer
    // takes cancels: wait up to 10 minutes, and never wipe under a running worker.
    constexpr int kMaxAttempts = 1200; // 10 minutes at 500 ms
    if (!m_stoppingOwnedJobs.isEmpty()) {
        if (attempt < kMaxAttempts) {
            QTimer::singleShot(500, this, [this, paths, title, attempt]() {
                wipeGameFilesWhenStopped(paths, title, attempt + 1);
            });
            return;
        }
        emit noticeRequested(QCoreApplication::translate(
                       "Core", "%1 was removed, but its files were still in use. Delete %2 by hand.")
                       .arg(title, QDir::toNativeSeparators(paths.join(QStringLiteral(", ")))));
        return;
    }

    // A rescan or new download may have reclaimed the paths while workers stopped.
    if (!m_services.libraryController || !m_services.libraryController->canWipePaths(paths)) {
        emit noticeRequested(QCoreApplication::translate(
            "Core", "%1 was removed, but its files are in use and were kept.").arg(title));
        return;
    }

    auto* watcher = new QFutureWatcher<QString>(this);
    QObject::connect(watcher, &QFutureWatcher<QString>::finished, this, [this, watcher, title]() {
        const QString error = watcher->result();
        watcher->deleteLater();
        if (!error.isEmpty()) {
            emit noticeRequested(error);
            return;
        }
        emit noticeRequested(QCoreApplication::translate("Core", "Game removed: %1").arg(title));
    });
    watcher->setFuture(QtConcurrent::run([paths]() -> QString {
        QString error;
        for (const QString& path : paths) {
            if (!removePathRecursive(path, &error))
                return error;
        }
        return {};
    }));
}

} // namespace arachnel::core
