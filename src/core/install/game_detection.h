#pragma once

#include <QStringList>

namespace arachnel::core {

// Observed files are evidence of bundled components, not multiplayer support.
struct GameDetection {
    QString engine;
    QString runtime;
    int windowsBits = 0;
    int elfBits = 0;
    bool eosSdk = false;
    bool unityGamingServices = false;
    QStringList photon;
    QStringList services;
    QStringList steamLibraries;
};

GameDetection detectGameComponents(const QString& installPath, const QString& executable);

} // namespace arachnel::core
