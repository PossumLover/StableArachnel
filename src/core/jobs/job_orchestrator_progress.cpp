#include "job_orchestrator.h"

#include "i18n.h"
#include "job_status.h"

#include <QDateTime>

namespace arachnel::core {

namespace {

QString pluginJobStatus(const QString& current, const QString& reported)
{
    // In-flight CDN chunks keep emitting "downloading" after user pause - don't unstick.
    if (!reported.isEmpty())
        return isJobPaused(current) && reported == QStringLiteral("downloading") ? current : reported;
    return current == QStringLiteral("starting") ? QStringLiteral("downloading") : current;
}

int pluginPercent(const OwnedDownloadProgress& progress, qint64 downloaded, qint64 total,
                  int previousProgress, qint64 previousDownloaded)
{
    int next = qBound(0, progress.percent, 100);
    if (total > 0 && downloaded > 0 && (progress.percent <= 0 || progress.totalBytes <= 0)) {
        // Only invent percent from bytes when the plugin did not provide one.
        // Never clamp to 99 or override a real plugin percent (steamidra).
        next = qMax(next, static_cast<int>(qMin<qint64>(99, downloaded * 100 / total)));
    }

    // Status-only ticks often send percent=0 - never rewind the bar for those. A real
    // percent from the plugin is trusted even when it is lower than the last one:
    // steamidra walks a game's depots and restarts its percentage for each, so the bar
    // has to be allowed to come back down. The old guard also held the previous value
    // whenever bytes had not gone backwards, which is true for essentially every tick of
    // a healthy download - so once a small depot briefly reported 99% the bar stuck there
    // for the rest of a multi-depot update while the bytes underneath read 6%.
    const bool statusOnly = progress.percent <= 0 && downloaded <= previousDownloaded;
    if (next < previousProgress && previousProgress < 100 && statusOnly)
        return previousProgress;
    return next;
}

} // namespace

void JobOrchestrator::reportPluginProgress(const QString& jobId,
                                           const OwnedDownloadProgress& progress)
{
    const int row = m_jobs->indexOfJob(jobId);
    if (row < 0)
        return;
    JobEntry job = jobFromModelRow(row);
    if (isJobTerminal(job.status))
        return;

    job.status = pluginJobStatus(job.status, progress.status);
    const bool paused = isJobPaused(job.status);
    const auto [downloaded, total] = pluginTransferBytes(jobId, progress);
    job.progress = pluginPercent(progress, downloaded, total, job.progress, job.bytesDownloaded);
    // A status-only tick says nothing about bytes: keep the counts the job already has.
    const bool hasBytes = downloaded > 0 || progress.percent > 0;
    if (hasBytes)
        job.bytesDownloaded = downloaded;
    if (hasBytes || total > 0)
        job.totalBytes = total;
    if (total > 0)
        m_pluginEstimatedTotal.insert(jobId, total);

    if (paused)
        m_pluginSpeed.remove(jobId);
    const int rate = paused ? 0 : samplePluginRate(jobId, downloaded, progress.downloadRateBps);
    const bool knownBytes = job.bytesDownloaded > 0 || job.totalBytes > 0;
    if (hasBytes ? downloaded > 0 || total > 0 : paused && knownBytes)
        job.detail = buildTransferDetail(job.bytesDownloaded, job.totalBytes, rate);
    else if (paused)
        job.detail = QStringLiteral("Paused");
    else if (!progress.detail.isEmpty())
        job.detail = progress.detail;

    updateJobInModel(job);
    persistJob(job);
}

std::pair<qint64, qint64> JobOrchestrator::pluginTransferBytes(const QString& jobId,
                                                               const OwnedDownloadProgress& progress)
{
    qint64 downloaded = progress.bytesDownloaded;
    qint64 total = progress.totalBytes;
    if (total <= 0) {
        // Plugin sent an explicit "unknown total" with bytes - drop stale cache
        // (old fake totals like "19.5 GB" from percent invention).
        if (downloaded > 0)
            m_pluginEstimatedTotal.remove(jobId);
        else
            total = m_pluginEstimatedTotal.value(jobId, total);
    }
    // A cached total is only used with bytes worked out from it, so it cannot disagree with them.
    if (downloaded <= 0 && total > 0 && progress.percent > 0)
        downloaded = total * progress.percent / 100;
    return {downloaded, total};
}

int JobOrchestrator::samplePluginRate(const QString& jobId, qint64 downloaded, int rate)
{
    if (downloaded <= 0)
        return rate;
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    const auto it = m_pluginSpeed.constFind(jobId);
    if (it != m_pluginSpeed.cend() && nowMs > it->ms) {
        const qint64 dBytes = downloaded - it->bytes;
        const qint64 dt = nowMs - it->ms;
        // Allow large folder-size jumps (depot downloads often land in chunks).
        if (rate <= 0 && dBytes > 8 * 1024 && dt >= 400)
            rate = static_cast<int>(dBytes * 1000 / dt);
        if (rate > 0 && rate < 8 * 1024)
            rate = 0;
        if (rate <= 0 && dBytes == 0 && it->rate >= 8 * 1024 && dt < 5000)
            rate = it->rate;
    }
    SpeedSample sample;
    sample.bytes = downloaded;
    sample.ms = nowMs;
    sample.rate = rate > 0 ? rate : m_pluginSpeed.value(jobId).rate;
    m_pluginSpeed.insert(jobId, sample);
    return rate;
}

QString JobOrchestrator::formatBytes(qint64 bytes) const
{
    static const QStringList units{QStringLiteral("B"), QStringLiteral("KB"), QStringLiteral("MB"),
                                   QStringLiteral("GB"), QStringLiteral("TB")};
    double value = static_cast<double>(bytes);
    int unit = 0;
    while (value >= 1024.0 && unit < units.size() - 1) {
        value /= 1024.0;
        ++unit;
    }
    return QStringLiteral("%1 %2").arg(QString::number(value, 'f', unit == 0 ? 0 : 1), units.at(unit));
}

QString JobOrchestrator::formatSpeed(int bytesPerSec) const
{
    // Like the plugin, hide the trickle an averaged rate decays through ("1 B/s").
    if (bytesPerSec < 8 * 1024)
        return QStringLiteral("-");
    return QStringLiteral("%1/s").arg(formatBytes(bytesPerSec));
}

QString JobOrchestrator::formatEta(qint64 remainingBytes, int bytesPerSec) const
{
    if (bytesPerSec <= 0 || remainingBytes <= 0)
        return QStringLiteral("-");
    const qint64 seconds = remainingBytes / bytesPerSec;
    if (seconds < 60)
        return QStringLiteral("%1 s").arg(seconds);
    if (seconds < 3600)
        return QStringLiteral("%1 min").arg(seconds / 60);
    return QStringLiteral("%1 h").arg(seconds / 3600);
}

QString JobOrchestrator::buildDetail(qint64 downloaded, qint64 total, int downloadRate,
                                     int numPeers, const QString& state) const
{
    if (state == QStringLiteral("metadata") || state == QStringLiteral("starting")
        || state == QStringLiteral("queued")) {
        return QStringLiteral("0% · Fetching metadata…");
    }
    if (state == QStringLiteral("checking")) {
        if (total > 0)
            return QStringLiteral("%1 / %2 · Checking…")
                .arg(formatBytes(downloaded), formatBytes(total));
        return QStringLiteral("Checking…");
    }

    const qint64 remaining = qMax<qint64>(0, total - downloaded);
    const QString eta = formatEta(remaining, downloadRate);
    if (total <= 0) {
        if (downloaded > 0)
            return QStringLiteral("%1 · %2 · %3 peers")
                .arg(formatBytes(downloaded), formatSpeed(downloadRate),
                     QString::number(numPeers));
        return QStringLiteral("Downloading…");
    }
    return QStringLiteral("%1 / %2 · %3 · %4 peers · ETA %5")
        .arg(formatBytes(downloaded), formatBytes(total), formatSpeed(downloadRate),
             QString::number(numPeers), eta);
}

QString JobOrchestrator::buildHttpDetail(qint64 downloaded, qint64 total) const
{
    return buildTransferDetail(downloaded, total, 0);
}

QString JobOrchestrator::buildTransferDetail(qint64 downloaded, qint64 total, int downloadRate) const
{
    const qint64 remaining = total > 0 ? qMax<qint64>(0, total - downloaded) : 0;
    const bool showSpeed = downloadRate >= 8 * 1024;
    if (total > 0) {
        if (showSpeed) {
            return QStringLiteral("%1 / %2 · %3 · ETA %4")
                .arg(formatBytes(downloaded), formatBytes(total), formatSpeed(downloadRate),
                     formatEta(remaining, downloadRate));
        }
        return QStringLiteral("%1 / %2").arg(formatBytes(downloaded), formatBytes(total));
    }
    if (downloaded > 0) {
        if (showSpeed)
            return QStringLiteral("%1 · %2").arg(formatBytes(downloaded), formatSpeed(downloadRate));
        return formatBytes(downloaded);
    }
    return QStringLiteral("Downloading…");
}

void JobOrchestrator::onTorrentProgress(const QString& jobId, int progress, qint64 downloaded,
                                        qint64 total, int downloadRate, int numPeers,
                                        const QString& state)
{
    const int row = m_jobs->indexOfJob(jobId);
    if (row < 0)
        return;

    JobEntry job = jobFromModelRow(row);
    QString uiState = state;
    if (uiState == QStringLiteral("queued") && total <= 0)
        uiState = QStringLiteral("metadata");

    const bool waitingMeta = uiState == QStringLiteral("metadata")
                             || uiState == QStringLiteral("starting");
    if (waitingMeta) {
        job.progress = 0;
        job.bytesDownloaded = downloaded > 0 ? downloaded : 0;
        if (total > 0)
            job.totalBytes = total;
    } else {
        job.progress = progress;
        job.bytesDownloaded = downloaded;
        job.totalBytes = total;
    }

    if (job.status == QStringLiteral("paused")) {
        job.detail = buildDetail(downloaded, total, 0, numPeers, QStringLiteral("paused"));
    } else {
        job.status = uiState;
        job.detail =
            buildDetail(job.bytesDownloaded, job.totalBytes, downloadRate, numPeers, uiState);
    }

    updateJobInModel(job);
    persistJob(job);
}

} // namespace arachnel::core
