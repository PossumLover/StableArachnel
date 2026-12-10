#pragma once

#include <QReadWriteLock>

#include <memory>
#include <utility>

namespace arachnel::core {

/**
 * Keeps thread-pool jobs from using their owner after it is destroyed.
 *
 * Closing waits for jobs that are already running and turns the ones still queued into no-ops,
 * so it never waits for the pool itself. Declare it as the owner's last member: it then closes
 * before anything the jobs use is destroyed.
 */
class JobGate
{
public:
    JobGate() = default;
    ~JobGate() { close(); }
    JobGate(const JobGate&) = delete;
    JobGate& operator=(const JobGate&) = delete;

    void close()
    {
        QWriteLocker locker(&m_state->lock);
        m_state->open = false;
    }

    template <typename Job>
    auto wrap(Job job) const
    {
        return [state = m_state, job = std::move(job)]() mutable {
            QReadLocker locker(&state->lock);
            if (state->open)
                job();
        };
    }

private:
    struct State {
        QReadWriteLock lock;
        bool open = true;
    };
    std::shared_ptr<State> m_state = std::make_shared<State>();
};

} // namespace arachnel::core
