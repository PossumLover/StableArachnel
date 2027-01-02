#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <optional>

namespace arachnel::core {

inline constexpr char kUcPhotonAuthUrl[] = "https://photon.lukewarmsodas.workers.dev";

enum class UcPhotonMode { Automatic, Local, Cloud, KeepGameApp };

/** Optional photon_universal plugin settings written to union-crax.ini. */
struct UcPhotonConfig {
    QString realtimeAppId;
    QString voiceAppId;
    QString fusionAppId;
    QString nickname;
    bool keepGameApp = false;
    bool verboseLog = false;
    bool localMode = false;
    bool boltKeepGameApp = false;
    // Unset for legacy preferences and parsed INIs. Explicit choices survive mode changes.
    std::optional<UcPhotonMode> mode;

    bool operator==(const UcPhotonConfig&) const = default;
};

UcPhotonConfig normalizeUcPhotonConfig(const UcPhotonConfig& config);
struct ResolvedPhotonConfig {
    UcPhotonConfig config;
    bool ready = false;
    UcPhotonMode mode = UcPhotonMode::Automatic;
};

ResolvedPhotonConfig resolveUcPhotonConfig(const UcPhotonConfig& overrides,
                                           const QStringList& components);
QString ucPhotonModeKey(UcPhotonMode mode);
UcPhotonMode ucPhotonPreferenceMode(const UcPhotonConfig& config);
UcPhotonConfig ucPhotonPreferenceForInstall(const UcPhotonConfig& saved, const UcPhotonConfig& installed);
bool ucPhotonSupportsLocal(const QStringList& components);
bool ucPhotonSupportsCloud(const QStringList& components);
bool ucPhotonConfigEmpty(const UcPhotonConfig& config);
QString ucPhotonValidationError(const UcPhotonConfig& config);
QVariantMap ucPhotonConfigMap(const UcPhotonConfig& config);
UcPhotonConfig ucPhotonConfigFromMap(const QVariantMap& config);

/** Canonical [Realtime] / [Fusion] / [Bolt] sections, or empty when nothing is configured. */
QByteArray ucPhotonSections(const UcPhotonConfig& config);
std::optional<UcPhotonConfig> parseUcPhotonSections(const QByteArray& section);

} // namespace arachnel::core
