#pragma once

#include <QTimer>
#include <functional>

namespace arachnel::core {

enum class SteamStatus { Closed, Starting, Mismatch, Ready, Cancelled };

// Poll twice a second. A previous PID can persist briefly during a normal
// start or update. Never stop Steam or replace its registration here.
struct SteamStartup {
    int remaining = 60;
    int mismatches = 0;
    int closed = 0;
    bool prompted = false;
    bool started = false;

    enum class Action { Wait, Prompt, Start, Finish };

    Action next(SteamStatus status)
    {
        if (status == SteamStatus::Ready || status == SteamStatus::Cancelled)
            return Action::Finish;
        mismatches = status == SteamStatus::Mismatch ? mismatches + 1 : 0;
        closed = status == SteamStatus::Closed ? closed + 1 : 0;
        if (!started && !prompted && mismatches >= 10) {
            prompted = true;
            remaining = 60;
            return Action::Prompt;
        }
        // Only reopen after a sustained exit following our explicit notice.
        if (prompted && !started && closed >= 4) {
            started = true;
            remaining = 60;
            return Action::Start;
        }
        return --remaining <= 0 ? Action::Finish : Action::Wait;
    }
};

inline void awaitSteam(QObject* owner, std::function<SteamStatus()> probe,
                       std::function<bool()> start, std::function<void(SteamStatus)> waiting,
                       std::function<void(SteamStatus)> done, int intervalMs = 500, int polls = 60)
{
    const auto initial = probe();
    if (initial == SteamStatus::Ready || initial == SteamStatus::Cancelled) {
        done(initial);
        return;
    }
    SteamStartup state;
    state.remaining = polls;
    state.started = initial == SteamStatus::Closed;
    if (state.started && !start()) {
        done(SteamStatus::Closed);
        return;
    }
    waiting(state.started ? SteamStatus::Closed : SteamStatus::Starting);
    auto* timer = new QTimer(owner);
    QObject::connect(timer, &QTimer::timeout, owner, [=]() mutable {
        const auto status = probe();
        switch (state.next(status)) {
        case SteamStartup::Action::Wait:
            return;
        case SteamStartup::Action::Prompt:
            waiting(SteamStatus::Mismatch);
            return;
        case SteamStartup::Action::Start:
            if (start()) {
                waiting(SteamStatus::Closed);
                return;
            }
            break;
        case SteamStartup::Action::Finish:
            break;
        }
        timer->stop();
        timer->deleteLater();
        done(status);
    });
    timer->start(intervalMs);
}

} // namespace arachnel::core
