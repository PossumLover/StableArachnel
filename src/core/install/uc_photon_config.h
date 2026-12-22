#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <optional>

namespace arachnel::core {

inline constexpr char kUcPhotonAuthUrl[] = "https://photon.lukewarmsodas.workers.dev";

/** Optional photon_universal plugin settings written to union-crax.ini. */
struct UcPhotonConfig {
    QString realtimeAppId;
    QString voiceAppId;
    QString fusionAppId;
    QString nickname;
    bool keepGameApp = false;
    bool verboseLog = false;

    bool operator==(const UcPhotonConfig&) const = default;
};

UcPhotonConfig normalizeUcPhotonConfig(const UcPhotonConfig& config);
/** Fill empty app IDs for the detected flavors from Sprout's shared Photon applications. */
UcPhotonConfig ucPhotonEffectiveConfig(const UcPhotonConfig& config,
                                       const QStringList& components);
/** True when the effective config can redirect every detected Photon flavor. */
bool ucPhotonConfigReady(const UcPhotonConfig& config, bool realtime, bool fusion, bool voice);
bool ucPhotonConfigReadyForComponents(const UcPhotonConfig& config, const QStringList& components);
bool ucPhotonConfigEmpty(const UcPhotonConfig& config);
QString ucPhotonLengthError(const UcPhotonConfig& config);
QVariantMap ucPhotonConfigMap(const UcPhotonConfig& config);
UcPhotonConfig ucPhotonConfigFromMap(const QVariantMap& config);

/** Canonical [Realtime] / [Fusion] sections, or empty when nothing is configured. */
QByteArray ucPhotonSections(const UcPhotonConfig& config);
std::optional<UcPhotonConfig> parseUcPhotonSections(const QByteArray& section);

} // namespace arachnel::core
