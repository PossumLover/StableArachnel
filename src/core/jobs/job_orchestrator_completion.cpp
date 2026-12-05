#include "job_orchestrator.h"

#include "http_download_session.h"
#include "job_status.h"
#include "torrent_session.h"
#include "torbox_download_session.h"
#include "hydra_catalog_client.h"

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QDateTime>

namespace arachnel::core {
namespace {
QString isoNow() { return QDateTime::currentDateTimeUtc().toString(Qt::ISODate); }
} // namespace

void JobOrchestrator::completePluginDownload(const QString& jobId, const QString& installPath)
{
    const int row = m_jobs->indexOfJob(jobId);
    if (row < 0)
        return;
    JobEntry job = jobFromModelRow(row);
    job.status = QStringLiteral("completed");
    job.progress = 100;
    job.detail = QStringLiteral("Installed");
    job.artifactPath = installPath;
    job.completedAt = isoNow();
    // Store first: the model signal has QML re-check isEntryPlayable, which reads the store.
    persistJob(job);
    updateJobInModel(job);
    const JobKind kind = m_jobKinds.value(jobId, job.kind);
    m_jobKinds.remove(jobId);
    m_pluginSpeed.remove(jobId);
    m_pluginEstimatedTotal.remove(jobId);
    emit downloadCompleted(jobId, job.entryId, job.sourceId, installPath, kind, job.libraryId);
}

void JobOrchestrator::failPluginDownload(const QString& jobId, const QString& error)
{
    const int row = m_jobs->indexOfJob(jobId);
    if (row < 0)
        return;
    JobEntry job = jobFromModelRow(row);
    job.status = QStringLiteral("failed");
    job.detail = error.isEmpty() ? QStringLiteral("Failed") : error;
    job.completedAt = isoNow();
    persistJob(job);
    updateJobInModel(job);
    m_jobKinds.remove(jobId);
    m_pluginSpeed.remove(jobId);
    m_pluginEstimatedTotal.remove(jobId);
    emit downloadFailed(jobId, job.detail);
}

QString JobOrchestrator::startAddonDownload(const CatalogEntry& parent,
                                            const CatalogComponent& addon)
{
    const QString existing = findExistingJobId(addon.id, parent.id);
    if (!existing.isEmpty()) {
        const int row = m_jobs->indexOfJob(existing);
        if (row >= 0) {
            const JobEntry job = jobFromModelRow(row);
            if (isJobInProgress(job.status))
                return existing;
            // A finished download is reusable only while its payload is still on disk.
            // Installing an add-on deletes it, so an update that needs the add-on again
            // used to get the old row back and never fetch anything.
            if (job.status == QStringLiteral("completed") && !job.artifactPath.isEmpty()
                && QFileInfo::exists(job.artifactPath))
                return existing;
        }
    }

    const QString saveSubdir = QStringLiteral("addons/%1/%2").arg(parent.id, addon.id);
    const QString title = QStringLiteral("Add-on %1 - %2").arg(parent.title, addon.title);
    const QString libId = m_settings->defaultLibraryId();

    if (addon.delivery == ComponentDelivery::Direct) {
        QString url = addon.downloadUrl;
        if (url.isEmpty())
            url = addon.magnetUris.value(0);
        if (url.isEmpty() || !url.startsWith(QStringLiteral("http"), Qt::CaseInsensitive))
            return {};

        QString referer = addon.referer;
        if (referer.isEmpty() && !addon.getfileUrl.isEmpty())
            referer = addon.getfileUrl;

        return createJob(title, JobKind::Download, addon.id, parent.sourceId, url, saveSubdir,
                         parent.coverUrl, libId, parent.id, true, referer);
    }

    const QString magnet = pickMagnet(addon.magnetUris);
    if (magnet.isEmpty())
        return {};

    return createJob(title, JobKind::Download, addon.id, parent.sourceId, magnet, saveSubdir,
                     parent.coverUrl, libId, parent.id);
}

void JobOrchestrator::cancelJob(const QString& jobId)
{
    const int row = m_jobs->indexOfJob(jobId);
    if (row < 0)
        return;

    JobEntry job = jobFromModelRow(row);
    if (isJobTerminal(job.status))
        return;
    // Copy/move between drives can't be aborted cleanly mid-flight.
    if (job.kind == JobKind::Move)
        return;

    if (auto* resolver = m_hydraResolvers.take(jobId)) {
        resolver->cancel();
        resolver->deleteLater();
    } else if (job.torboxDownload) {
        m_torbox->cancel(jobId);
    } else if (job.pluginDownload) {
        // CoreController/PluginHost cancel the plugin work; mark job here.
    } else if (job.httpDownload) {
        if (isJobRunning(job.status) || job.status == QStringLiteral("starting"))
            m_http->cancel(jobId);
    } else if (isJobRunning(job.status) || job.status == QStringLiteral("starting")) {
        m_torrent->cancel(jobId, true);
    } else {
        m_torrent->removeResumeFile(jobId);
    }

    job.status = QStringLiteral("cancelled");
    job.detail = QStringLiteral("Cancelled");
    job.completedAt = isoNow();
    updateJobInModel(job);
    persistJob(job);
    m_jobKinds.remove(jobId);
    m_pluginSpeed.remove(jobId);
}

void JobOrchestrator::toggleJobPause(const QString& jobId)
{
    const int row = m_jobs->indexOfJob(jobId);
    if (row < 0)
        return;

    JobEntry job = jobFromModelRow(row);
    if (isJobTerminal(job.status) || job.httpDownload)
        return;
    // Plugin-owned pause is driven by CoreController -> PluginHost; this path is torrents only.
    if (job.pluginDownload)
        return;

    if (job.torboxDownload || job.magnetUri.startsWith(QStringLiteral("hydra:"))) {
        if (isJobPaused(job.status)) {
            job.status = QStringLiteral("starting");
            job.detail = QCoreApplication::translate("Core", "Resuming download");
            persistJob(job);
            updateJobInModel(job);
            startDownload(job);
        } else {
            if (auto* resolver = m_hydraResolvers.take(jobId)) {
                resolver->cancel();
                resolver->deleteLater();
            }
            m_torbox->setPaused(jobId, true);
            m_pluginSpeed.remove(jobId);
            job.status = QStringLiteral("paused");
            job.detail = QCoreApplication::translate("Core", "Paused");
            persistJob(job);
            updateJobInModel(job);
        }
        return;
    }

    if (job.status == QStringLiteral("paused")) {
        m_torrent->setPaused(jobId, false);
        job.status = QStringLiteral("starting");
        job.detail = QStringLiteral("Resuming…");
    } else if (isJobRunning(job.status)) {
        m_torrent->setPaused(jobId, true);
        job.status = QStringLiteral("paused");
        job.detail = QStringLiteral("Paused");
    } else {
        return;
    }

    updateJobInModel(job);
    persistJob(job);
}

void JobOrchestrator::setPluginDownloadPaused(const QString& jobId, bool paused)
{
    const int row = m_jobs->indexOfJob(jobId);
    if (row < 0)
        return;
    JobEntry job = jobFromModelRow(row);
    if (!job.pluginDownload || isJobTerminal(job.status))
        return;
    if (paused) {
        job.status = QStringLiteral("paused");
        m_pluginSpeed.remove(jobId);
        if (job.bytesDownloaded > 0 || job.totalBytes > 0)
            job.detail = buildTransferDetail(job.bytesDownloaded, job.totalBytes, 0);
        else
            job.detail = QStringLiteral("Paused");
    } else {
        job.status = QStringLiteral("downloading");
        job.detail = QStringLiteral("Resuming…");
    }
    updateJobInModel(job);
    persistJob(job);
}

void JobOrchestrator::removeJob(const QString& jobId)
{
    const int row = m_jobs->indexOfJob(jobId);
    if (row < 0)
        return;

    JobEntry job = jobFromModelRow(row);
    if (!isJobTerminal(job.status)) {
        if (auto* resolver = m_hydraResolvers.take(jobId)) {
            resolver->cancel();
            resolver->deleteLater();
        } else if (job.torboxDownload) {
            m_torbox->cancel(jobId);
        } else if (job.pluginDownload) {
            // cancelled via cancelJob path when user cancels first
        } else if (job.httpDownload) {
            if (isJobRunning(job.status) || job.status == QStringLiteral("starting"))
                m_http->cancel(jobId);
        } else if (isJobRunning(job.status) || job.status == QStringLiteral("starting")) {
            m_torrent->cancel(jobId, false);
        } else {
            m_torrent->removeResumeFile(jobId);
        }
    } else if (!job.httpDownload && !job.pluginDownload && !job.torboxDownload) {
        m_torrent->removeResumeFile(jobId);
    }

    m_jobs->removeJob(jobId);
    m_jobStore->removeJob(jobId);
    m_jobKinds.remove(jobId);
}

void JobOrchestrator::retryJob(const QString& jobId)
{
    const int row = m_jobs->indexOfJob(jobId);
    if (row < 0)
        return;

    JobEntry job = jobFromModelRow(row);
    if (job.status != QStringLiteral("failed") && job.status != QStringLiteral("cancelled"))
        return;
    if (job.pluginDownload) {
        preparePluginJobResume(jobId);
        emit pluginDownloadResumeRequested(jobId);
        return;
    }
    if (job.magnetUri.isEmpty())
        return;

    if (!job.httpDownload && !job.torboxDownload)
        m_torrent->removeResumeFile(jobId);

    job.status = QStringLiteral("starting");
    job.progress = 0;
    job.detail = job.httpDownload ? QStringLiteral("Downloading…") : QStringLiteral("Connecting…");
    job.bytesDownloaded = 0;
    job.totalBytes = 0;
    job.artifactPath.clear();
    job.completedAt.clear();
    m_jobKinds.insert(jobId, job.kind);
    updateJobInModel(job);
    persistJob(job);
    startDownload(job);
}

void JobOrchestrator::preparePluginJobResume(const QString& jobId)
{
    const int row = m_jobs->indexOfJob(jobId);
    if (row < 0)
        return;
    JobEntry job = jobFromModelRow(row);
    if (!job.pluginDownload)
        return;
    job.status = QStringLiteral("starting");
    job.detail = QStringLiteral("Resuming…");
    job.completedAt.clear();
    // Keep progress/bytes so the bar doesn't jump to 0 on resume.
    m_jobKinds.insert(jobId, job.kind);
    updateJobInModel(job);
    persistJob(job);
}

QVector<QString> JobOrchestrator::pluginJobsNeedingResume() const
{
    QVector<QString> out;
    for (int i = 0; i < m_jobs->rowCount(); ++i) {
        const JobEntry job = jobFromModelRow(i);
        if (!job.pluginDownload || isJobTerminal(job.status) || isJobPaused(job.status))
            continue;
        out.append(job.id);
    }
    return out;
}

void JobOrchestrator::clearFinishedJobs()
{
    QVector<JobEntry> remaining;
    remaining.reserve(m_jobs->rowCount());
    for (int i = 0; i < m_jobs->rowCount(); ++i) {
        const JobEntry job = jobFromModelRow(i);
        if (isJobTerminal(job.status))
            m_jobKinds.remove(job.id);
        else
            remaining.append(job);
    }
    m_jobs->setJobs(remaining);
    m_jobStore->setJobs(remaining);
}

void JobOrchestrator::setFinishedJobKeepPredicate(std::function<bool(const JobEntry&)> keep)
{
    m_keepFinishedJob = std::move(keep);
}

void JobOrchestrator::pruneFinishedJobs()
{
    const QDateTime cutoff = QDateTime::currentDateTimeUtc().addMSecs(-kFinishedJobTtlMs);
    QVector<QString> expired;
    for (int i = 0; i < m_jobs->rowCount(); ++i) {
        const JobEntry job = jobFromModelRow(i);
        if (!isJobTerminal(job.status))
            continue;
        // A download waiting on a manual install is only reachable through its row.
        // Expiring it after 7 minutes took away the folder button the install-failure
        // notice tells the user to press (#77).
        if (m_keepFinishedJob && m_keepFinishedJob(job))
            continue;

        QDateTime done = QDateTime::fromString(job.completedAt, Qt::ISODate);
        if (!done.isValid())
            done = QDateTime::fromString(job.createdAt, Qt::ISODate);
        if (!done.isValid() || done.toUTC() <= cutoff)
            expired.append(job.id);
    }
    for (const QString& jobId : expired)
        removeJob(jobId);
}

void JobOrchestrator::setJobPhase(const QString& jobId, const QString& status,
                                  const QString& detail)
{
    const int row = m_jobs->indexOfJob(jobId);
    if (row < 0)
        return;

    JobEntry job = jobFromModelRow(row);
    job.status = status;
    job.detail = detail;
    if (isJobTerminal(status))
        job.completedAt = isoNow();
    else
        job.completedAt.clear();
    updateJobInModel(job);
    persistJob(job);
}

void JobOrchestrator::onTorrentFinished(const QString& jobId, const QString& savePath)
{
    const int row = m_jobs->indexOfJob(jobId);
    if (row < 0)
        return;

    JobEntry job = jobFromModelRow(row);
    const JobKind kind = m_jobKinds.value(jobId, JobKind::Download);

    job.status = QStringLiteral("completed");
    job.progress = 100;
    job.detail = QStringLiteral("Download complete");
    job.artifactPath = savePath;
    job.completedAt = isoNow();
    updateJobInModel(job);
    persistJob(job);

    emit downloadCompleted(jobId, job.entryId, job.sourceId, savePath, kind, job.libraryId);
    m_jobKinds.remove(jobId);
}

void JobOrchestrator::onTorrentFailed(const QString& jobId, const QString& error)
{
    const int row = m_jobs->indexOfJob(jobId);
    if (row >= 0) {
        JobEntry job = jobFromModelRow(row);
        job.status = QStringLiteral("failed");
        job.detail = error;
        job.completedAt = isoNow();
        updateJobInModel(job);
        persistJob(job);
    }

    emit downloadFailed(jobId, error);
    m_jobKinds.remove(jobId);
}

void JobOrchestrator::onHttpProgress(const QString& jobId, int progress, qint64 downloaded,
                                     qint64 total)
{
    const int row = m_jobs->indexOfJob(jobId);
    if (row < 0)
        return;

    JobEntry job = jobFromModelRow(row);
    job.progress = progress;
    job.bytesDownloaded = downloaded;
    job.totalBytes = total;
    job.status = QStringLiteral("downloading");

    // Measure over a second or more and show the last rate in between. Qt reports HTTP
    // progress about every 100 ms and TorBox several times a second; comparing each tick
    // with the one just before never reached the old 200 ms minimum, so direct and TorBox
    // downloads never showed a speed or ETA. A long gap (pause, retry) starts over.
    int rate = 0;
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    const auto it = m_pluginSpeed.constFind(jobId);
    if (it == m_pluginSpeed.cend() || downloaded < it->bytes || nowMs < it->ms
        || nowMs - it->ms > 10000) {
        m_pluginSpeed.insert(jobId, {downloaded, nowMs, 0});
    } else if (nowMs - it->ms >= 1000) {
        rate = static_cast<int>((downloaded - it->bytes) * 1000 / (nowMs - it->ms));
        m_pluginSpeed.insert(jobId, {downloaded, nowMs, rate});
    } else {
        rate = it->rate;
    }

    job.detail = buildTransferDetail(downloaded, total, rate);
    updateJobInModel(job);
    persistJob(job);
}

namespace {

/**
 * A server that refuses a download often answers with a short error page, and nothing
 * downstream can tell that from a real artifact: Rose's Machine Party Online Fix addon
 * arrived as 13 bytes reading "Access denied", was recorded as installed, and the game
 * then ran with an incomplete fix that could never work.
 *
 * Treat a small response that is plainly text, and carries none of the magic bytes of
 * the formats addons actually arrive in, as the failure it is - and hand back what the
 * server said so the user sees it.
 */
bool looksLikeRefusedDownload(const QString& path, QString* messageOut)
{
    const QFileInfo info(path);
    if (!info.isFile())
        return false;
    constexpr qint64 kMaxSuspiciousBytes = 8 * 1024;  // no archive or installer is this small
    if (info.size() <= 0 || info.size() > kMaxSuspiciousBytes)
        return false;

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    const QByteArray head = file.read(kMaxSuspiciousBytes);
    file.close();

    // XZ is FD 37 7A 58 5A. Hex escapes are greedy, so "\xFD7zXZ" parsed as \xFD7
    // (out of range, truncated) and never matched a real .xz - spell the 7 as \x37.
    static const QList<QByteArray> archiveMagic = {
        QByteArrayLiteral("PK"), QByteArrayLiteral("Rar!"), QByteArrayLiteral("7z"),
        QByteArrayLiteral("MZ"), QByteArrayLiteral("\x1F\x8B"), QByteArrayLiteral("\xFD\x37zXZ"),
        QByteArrayLiteral("ustar"),
    };
    for (const QByteArray& magic : archiveMagic) {
        if (head.startsWith(magic))
            return false;
    }

    for (const char c : head) {  // printable text = an error page, not a payload
        const unsigned char u = static_cast<unsigned char>(c);
        if (u < 0x09 || (u > 0x0D && u < 0x20))
            return false;
    }

    if (messageOut) {
        QString text = QString::fromUtf8(head).simplified();
        if (text.size() > 200)
            text = text.left(200) + QStringLiteral("...");
        *messageOut = text;
    }
    return true;
}

} // namespace

void JobOrchestrator::onHttpFinished(const QString& jobId, const QString& filePath)
{
    const int row = m_jobs->indexOfJob(jobId);
    if (row < 0)
        return;

    JobEntry job = jobFromModelRow(row);
    const JobKind kind = m_jobKinds.value(jobId, JobKind::Download);

    QString refusal;
    if (looksLikeRefusedDownload(filePath, &refusal)) {
        QFile::remove(filePath);
        onHttpFailed(jobId,
                     refusal.isEmpty()
                         ? QCoreApplication::translate("Core", "Download refused by the server")
                         : QCoreApplication::translate("Core", "Download refused: %1").arg(refusal));
        return;
    }


    job.status = QStringLiteral("completed");
    job.progress = 100;
    job.detail = QStringLiteral("Download complete");
    job.artifactPath = filePath;
    job.completedAt = isoNow();
    updateJobInModel(job);
    persistJob(job);

    emit downloadCompleted(jobId, job.entryId, job.sourceId, filePath, kind, job.libraryId);
    m_jobKinds.remove(jobId);
}

void JobOrchestrator::onHttpFailed(const QString& jobId, const QString& error)
{
    const int row = m_jobs->indexOfJob(jobId);
    if (row >= 0) {
        JobEntry job = jobFromModelRow(row);
        job.status = QStringLiteral("failed");
        job.detail = error;
        job.completedAt = isoNow();
        updateJobInModel(job);
        persistJob(job);
    }

    emit downloadFailed(jobId, error);
    m_jobKinds.remove(jobId);
}

} // namespace arachnel::core
