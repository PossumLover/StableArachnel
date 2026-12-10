#include "torrent_session.h"

#include "torrent_settings.h"


#include "torrent_session_internal.h"

QString TorrentSession::Impl::jobFor(const lt::torrent_handle& handle) const
{
    if (!handle.is_valid())
        return {};
    for (auto it = handles.constBegin(); it != handles.constEnd(); ++it) {
        if (it.value() == handle)
            return it.key();
    }
    return {};
}

void TorrentSession::Impl::forget(const QString& jobId)
{
    handles.remove(jobId);
    magnetUris.remove(jobId);
    pausedJobs.remove(jobId);
    metadataStallSinceMs.remove(jobId);
}

void TorrentSession::Impl::handleAlert(TorrentSession& owner, lt::alert* alert)
{
    if (auto* resume = lt::alert_cast<lt::save_resume_data_alert>(alert)) {
        const QString jobId = jobFor(resume->handle);
        if (jobId.isEmpty())
            return;
        const std::vector<char> buffer = lt::write_resume_data_buf(resume->params);
        QFile file(owner.resumeFilePath(jobId));
        if (file.open(QIODevice::WriteOnly | QIODevice::Truncate))
            file.write(buffer.data(), static_cast<qint64>(buffer.size()));
        return;
    }

    if (auto* meta = lt::alert_cast<lt::metadata_received_alert>(alert)) {
        const QString jobId = jobFor(meta->handle);
        if (!jobId.isEmpty() && !pausedJobs.contains(jobId))
            torrent_settings::tuneActiveDownloadHandle(meta->handle);
        return;
    }

    if (auto* failed = lt::alert_cast<lt::torrent_error_alert>(alert)) {
        const QString jobId = jobFor(failed->handle);
        if (!jobId.isEmpty()) {
            emit owner.torrentFailed(jobId, libtorrentErrorMessage(failed->error));
            savePaths.remove(jobId);
            forget(jobId);
        }
        if (failed->handle.is_valid())
            session.remove_torrent(failed->handle);
        return;
    }

    if (auto* finished = lt::alert_cast<lt::torrent_finished_alert>(alert)) {
        const QString jobId = jobFor(finished->handle);
        if (jobId.isEmpty())
            return;
        const QString savePath = savePaths.take(jobId);
        forget(jobId);
        owner.removeResumeFile(jobId);
        session.remove_torrent(finished->handle, lt::session::delete_partfile);
        emit owner.torrentFinished(jobId, savePath);
    }
}

bool TorrentSession::Impl::tick(TorrentSession& owner, const QString& jobId,
                                const lt::torrent_handle& handle)
{
    // status() is not cheap: call it once per handle per tick.
    const lt::torrent_status status = handle.status();
    const bool paused = pausedJobs.contains(jobId);
    const qint64 total = status.total_wanted;
    const qint64 downloaded = status.total_wanted_done;
    const int downloadRate = paused ? 0 : static_cast<int>(status.download_rate);
    reportProgress(owner, jobId, status, paused);

    if (paused)
        return false;

    kickStalledMetadata(jobId, handle, status, metadataStallSinceMs);

    if (status.state == lt::torrent_status::downloading_metadata) {
        torrent_settings::maintainDownloadHandle(handle, status.num_peers,
                                                 static_cast<int>(status.download_rate));
    } else if (status.state == lt::torrent_status::downloading) {
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        const qint64 lastRefresh = lastPeerRefreshMs.value(jobId, 0);
        if (now - lastRefresh >= 15000) {
            torrent_settings::maintainDownloadHandle(handle, status.num_peers, downloadRate);
            lastPeerRefreshMs.insert(jobId, now);
        }
    }

    return total > 0 && downloaded >= total
        && (status.state == lt::torrent_status::seeding
            || status.state == lt::torrent_status::finished);
}

void TorrentSession::Impl::reportProgress(TorrentSession& owner, const QString& jobId,
                                          const lt::torrent_status& status, bool paused)
{
    const qint64 total = status.total_wanted;
    const qint64 downloaded = status.total_wanted_done;
    ProgressSnapshot snapshot;
    snapshot.progress = total > 0 ? static_cast<int>((downloaded * 100) / total) : 0;
    snapshot.downloaded = downloaded;
    snapshot.total = total;
    snapshot.downloadRate = paused ? 0 : static_cast<int>(status.download_rate);
    snapshot.peers = status.num_peers;
    snapshot.state = paused ? QStringLiteral("paused") : statusStateLabel(status);
    const auto last = lastProgress.constFind(jobId);
    if (last != lastProgress.constEnd() && last.value() == snapshot)
        return;
    lastProgress.insert(jobId, snapshot);
    emit owner.torrentProgress(jobId, snapshot.progress, downloaded, total, snapshot.downloadRate,
                               status.num_peers, snapshot.state);
}

void TorrentSession::pollAlerts()
{
    if (!m_impl)
        return;

    std::vector<lt::alert*> alerts;
    m_impl->session.pop_alerts(&alerts);
    for (lt::alert* alert : alerts)
        m_impl->handleAlert(*this, alert);

    QStringList completedJobs;
    for (auto it = m_impl->handles.constBegin(); it != m_impl->handles.constEnd(); ++it) {
        if (it.value().is_valid() && m_impl->tick(*this, it.key(), it.value()))
            completedJobs.append(it.key());
    }

    // Forget snapshots of jobs that are no longer tracked.
    for (auto it = m_impl->lastProgress.begin(); it != m_impl->lastProgress.end();) {
        if (m_impl->handles.contains(it.key()))
            ++it;
        else
            it = m_impl->lastProgress.erase(it);
    }

    for (const QString& jobId : completedJobs) {
        const lt::torrent_handle handle = m_impl->handles.take(jobId);
        const QString savePath = m_impl->savePaths.take(jobId);
        m_impl->magnetUris.remove(jobId);
        m_impl->pausedJobs.remove(jobId);
        removeResumeFile(jobId);
        if (handle.is_valid())
            m_impl->session.remove_torrent(handle, lt::session::delete_partfile);
        emit torrentFinished(jobId, savePath);
    }

    updateIdleTimers();
}

} // namespace arachnel::core
