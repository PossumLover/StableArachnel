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

} // namespace arachnel::core
