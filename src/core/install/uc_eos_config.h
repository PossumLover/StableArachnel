#pragma once

#include <QString>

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
};

UcEosConfig normalizeUcEosConfig(const UcEosConfig& config);
bool ucEosConfigComplete(const UcEosConfig& config);
bool ucEosConfigEmpty(const UcEosConfig& config);
bool ucEosConfigEqual(const UcEosConfig& a, const UcEosConfig& b);

} // namespace arachnel::core
