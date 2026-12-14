#pragma once

#include <QTimer>
#include <functional>

namespace arachnel::core {

enum class SteamStatus { Closed, Starting, Ready };

// Steam may register its client several seconds after the process appears.
// A pending launch owns one timer and never starts a second client.
inline void awaitSteam(QObject* owner, std::function<SteamStatus()> probe,
                       std::function<bool()> start, std::function<void(bool)> waiting,
                       std::function<void(bool)> done, int intervalMs = 500, int polls = 60)
{
    const auto initial = probe();
    if (initial == SteamStatus::Ready) {
        done(true);
        return;
    }
    const bool closed = initial == SteamStatus::Closed;
    if (closed && !start()) {
        done(false);
        return;
    }
    waiting(closed);
    auto* timer = new QTimer(owner);
    QObject::connect(timer, &QTimer::timeout, owner, [timer, probe, done, polls]() mutable {
        const bool ready = probe() == SteamStatus::Ready;
        if (!ready && --polls > 0)
            return;
        timer->stop();
        timer->deleteLater();
        done(ready);
    });
    timer->start(intervalMs);
}

} // namespace arachnel::core
