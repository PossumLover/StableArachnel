#include "uc_eos_config.h"

#include <QByteArray>

namespace arachnel::core {

namespace {

QString cleanEosField(const QString& value, int maxBytes)
{
    QString cleaned;
    cleaned.reserve(value.size());
    for (const QChar ch : value) {
        const ushort code = ch.unicode();
        if (code < 0x20 || code == 0x7f)
            continue;
        cleaned.append(ch);
    }
    cleaned = cleaned.trimmed();
    QByteArray bytes = cleaned.toUtf8();
    if (bytes.size() > maxBytes) {
        bytes.truncate(maxBytes);
        cleaned = QString::fromUtf8(bytes);
        while (cleaned.endsWith(QChar::ReplacementCharacter))
            cleaned.chop(1);
        cleaned = cleaned.trimmed();
    }
    return cleaned;
}

} // namespace

UcEosConfig normalizeUcEosConfig(const UcEosConfig& config)
{
    UcEosConfig normalized;
    normalized.productId = cleanEosField(config.productId, 63);
    normalized.sandboxId = cleanEosField(config.sandboxId, 63);
    normalized.deploymentId = cleanEosField(config.deploymentId, 63);
    normalized.clientId = cleanEosField(config.clientId, 127);
    normalized.clientSecret = cleanEosField(config.clientSecret, 255);
    normalized.displayName = cleanEosField(config.displayName, 63);
    normalized.keepGameApp = config.keepGameApp;
    normalized.noPresence = config.noPresence;
    normalized.verboseLog = config.verboseLog;
    return normalized;
}

bool ucEosConfigComplete(const UcEosConfig& config)
{
    const auto normalized = normalizeUcEosConfig(config);
    return !normalized.productId.isEmpty() && !normalized.sandboxId.isEmpty()
        && !normalized.deploymentId.isEmpty() && !normalized.clientId.isEmpty()
        && !normalized.clientSecret.isEmpty();
}

bool ucEosConfigEmpty(const UcEosConfig& config)
{
    const auto normalized = normalizeUcEosConfig(config);
    return normalized.productId.isEmpty() && normalized.sandboxId.isEmpty()
        && normalized.deploymentId.isEmpty() && normalized.clientId.isEmpty()
        && normalized.clientSecret.isEmpty() && normalized.displayName.isEmpty()
        && !normalized.keepGameApp && !normalized.noPresence && !normalized.verboseLog;
}

bool ucEosConfigEqual(const UcEosConfig& a, const UcEosConfig& b)
{
    const auto left = normalizeUcEosConfig(a);
    const auto right = normalizeUcEosConfig(b);
    return left.productId == right.productId && left.sandboxId == right.sandboxId
        && left.deploymentId == right.deploymentId && left.clientId == right.clientId
        && left.clientSecret == right.clientSecret && left.displayName == right.displayName
        && left.keepGameApp == right.keepGameApp && left.noPresence == right.noPresence
        && left.verboseLog == right.verboseLog;
}

} // namespace arachnel::core
