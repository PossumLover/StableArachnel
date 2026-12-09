#include "library_facade.h"

#include "job_store.h"
#include "library_store.h"

#include <QFutureWatcher>
#include <QTimer>
#include <QtConcurrent>

namespace arachnel::core {
namespace {

LibraryHealthInput healthInput(const LibraryGame& game)
{
    LibraryHealthInput input{game.installPath, game.title, game.executableOverride,
                             game.selectedLaunchOptionId, {}};
    input.launchOptions.reserve(game.launchOptions.size());
    for (const auto& option : game.launchOptions)
        input.launchOptions.append({option.id, option.executable, option.isDefault});
    return input;
}

} // namespace

QVariantList LibraryFacade::libraryHealth(const QString& entryId) const
{
    const auto it = m_libraryHealth.constFind(entryId);
    return it != m_libraryHealth.cend() ? it->issues : QVariantList{};
}

void LibraryFacade::syncLibraryHealth()
{
    QStringList cleared;
    for (auto it = m_libraryHealth.begin(); it != m_libraryHealth.end();) {
        const auto* game = m_services.libraryStore.gameById(it.key());
        if (!game || healthInput(*game) != it->input) {
            if (!it->issues.isEmpty())
                cleared.append(it.key());
            it = m_libraryHealth.erase(it);
        } else {
            ++it;
        }
    }
    for (const QString& id : cleared)
        emit libraryHealthChanged(id);
    queueLibraryHealthSync(m_services.libraryStore.games(), m_pendingLibraryHealth);
    startLibraryHealthCheck();
}

void LibraryFacade::queueLibraryHealthRefresh(const QString& gameId)
{
    // A write below the install root can leave its mtime unchanged.
    m_pendingLibraryHealth.insert(gameId, LibraryHealthCheckMode::Refresh);
    startLibraryHealthCheck();
}

void LibraryFacade::startLibraryHealthCheck()
{
    if (m_libraryHealthScheduled || m_libraryHealthRunning || m_pendingLibraryHealth.isEmpty())
        return;
    m_libraryHealthScheduled = true;
    // Coalesce a library sync and its install completion, and keep disk probes serial on HDDs.
    QTimer::singleShot(0, this, [this]() {
        m_libraryHealthScheduled = false;
        while (!m_pendingLibraryHealth.isEmpty()) {
            const auto next = m_pendingLibraryHealth.constBegin();
            const QString id = next.key();
            const auto mode = next.value();
            m_pendingLibraryHealth.erase(next);
            const auto* game = m_services.libraryStore.gameById(id);
            if (!game || game->installPath.isEmpty())
                continue;
            // An update or verify is rewriting these files: checking now reports the
            // half-written state as broken. Hold the check until the job ends.
            if (m_services.jobStore.entryHasActiveJob(id)) {
                m_deferredLibraryHealth.insert(id, mode);
                continue;
            }

            const LibraryHealthInput input = healthInput(*game);
            const LibraryHealthResult cached = m_libraryHealth.value(id);
            auto* watcher = new QFutureWatcher<LibraryHealthResult>(this);
            m_libraryHealthRunning = true;
            connect(watcher, &QFutureWatcher<LibraryHealthResult>::finished, this,
                    [this, watcher, id]() {
                        const LibraryHealthResult result = watcher->result();
                        watcher->deleteLater();
                        const auto* current = m_services.libraryStore.gameById(id);
                        if (current && m_services.jobStore.entryHasActiveJob(id)) {
                            // A job started while the check ran: its answer is stale.
                            m_deferredLibraryHealth.insert(id, LibraryHealthCheckMode::Refresh);
                        } else if (current && healthInput(*current) == result.input
                                   && !m_pendingLibraryHealth.contains(id)) {
                            const bool changed = libraryHealth(id) != result.issues;
                            m_libraryHealth.insert(id, result);
                            if (changed)
                                emit libraryHealthChanged(id);
                        }
                        m_libraryHealthRunning = false;
                        startLibraryHealthCheck();
                    });
            watcher->setFuture(QtConcurrent::run([input, cached, mode]() {
                return checkLibraryHealth(input, cached, mode);
            }));
            return;
        }
    });
}

void LibraryFacade::resumeDeferredLibraryHealth()
{
    if (m_deferredLibraryHealth.isEmpty())
        return;
    bool queued = false;
    for (auto it = m_deferredLibraryHealth.begin(); it != m_deferredLibraryHealth.end();) {
        if (m_services.jobStore.entryHasActiveJob(it.key())) {
            ++it;
            continue;
        }
        // Files changed under the job, so a cached fast-path answer cannot be trusted.
        m_pendingLibraryHealth.insert(it.key(), LibraryHealthCheckMode::Refresh);
        it = m_deferredLibraryHealth.erase(it);
        queued = true;
    }
    if (queued)
        startLibraryHealthCheck();
}

} // namespace arachnel::core
