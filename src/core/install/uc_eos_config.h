#pragma once

#include <QString>
#include <QVariantMap>
#include <optional>

namespace arachnel::core {

/** Optional EOS_custom plugin settings written to union-crax.ini as [EOS]. */
struct UcEosConfig {
    QString productId;
    QString sandboxId;
    QString deploymentId;
    QString clientId;
    QString clientSecret;
    QString displayName;
    bool keepGameApp = false;
    bool noPresence = false;
    bool verboseLog = false;
    bool anonAuth = false;
    bool steamAccounts = false;
    // Library-only preference for games where NoPresence defaults to true.
    bool allowPresence = false;
    // Library-only choices: keep saved credentials even when using the built-in app.
    std::optional<bool> useCustomApp;
    bool disableSteamAccounts = false;

    bool operator==(const UcEosConfig&) const = default;
};

UcEosConfig normalizeUcEosConfig(const UcEosConfig& config);
/** Games whose EOS lobbies reject an anonymous Device ID user with presence on. */
bool ucEosDefaultsNoPresence(const QString& appId);
bool ucEosDefaultsSteamAccounts(const QString& appId);
bool ucEosUsesCustomApp(const UcEosConfig& config);
bool ucEosConfigComplete(const UcEosConfig& config);
bool ucEosConfigEmpty(const UcEosConfig& config);
QString ucEosLengthError(const UcEosConfig& config);
QVariantMap ucEosConfigMap(const UcEosConfig& config);
UcEosConfig ucEosConfigFromMap(const QVariantMap& config);

QByteArray ucEosSection(const UcEosConfig& config);
std::optional<UcEosConfig> parseUcEosSection(const QByteArray& section);

} // namespace arachnel::core
