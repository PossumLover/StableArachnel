#pragma once

#include <QSettings>

namespace arachnel::core {

// Only undo a change attributable to the game we launched. Never guess a
// replacement from the process list or overwrite a newer Steam registration.
template<typename CheckProcesses>
bool restoreSteamRegistration(QSettings& active, quint32 original, qint64 game,
                              CheckProcesses checkProcesses)
{
    if (!original || game <= 0 || game == original)
        return false;
    const QString key = QStringLiteral("pid");
    if (active.value(key).toUInt() != game || !checkProcesses(original, game))
        return false;
    active.sync();
    if (active.status() != QSettings::NoError || active.value(key).toUInt() != game)
        return false;
    active.setValue(key, original);
    active.sync();
    return active.status() == QSettings::NoError && active.value(key).toUInt() == original;
}

// Keep a single verified registration for this launch. A bootstrapper may
// start a separate game executable which owns the entry until it shuts down.
struct SteamExitCleanup {
    quint32 original = 0;
    qint64 child = 0;
    qint64 target = 0;
    int retries = 0;

    template<typename Descendant>
    void observe(qint64 root, quint32 registered, Descendant isDescendant)
    {
        if (!original || root <= 0 || !registered || registered == original
            || registered == root || registered == child)
            return;
        if (isDescendant(root, registered))
            child = registered;
    }

    void begin(qint64 root, quint32 registered)
    {
        target = registered && registered != original && (registered == root || registered == child)
            ? registered : 0;
        retries = 40;
    }

    enum class Result { Done, Restored, Waiting, TimedOut };

    template<typename CheckProcesses>
    Result attempt(QSettings& active, CheckProcesses check)
    {
        if (!original || !target || active.value(QStringLiteral("pid")).toUInt() != target)
            return Result::Done;
        if (restoreSteamRegistration(active, original, target, check))
            return Result::Restored;
        // No retry once the previous Steam process or the association is gone.
        if (active.status() != QSettings::NoError || active.value(QStringLiteral("pid")).toUInt() != target
            || !check(original, 0))
            return Result::Done;
        return retries-- > 0 ? Result::Waiting : Result::TimedOut;
    }
};

} // namespace arachnel::core
