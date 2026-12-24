#include "uc_photon_config.h"

#include <QCoreApplication>
#include <QUuid>

namespace arachnel::core {

namespace {

// Shared Photon applications used when a game has no per-game override.
constexpr char kDefaultRealtimeAppId[] = "03ae6fff-fa46-48b6-a556-c09b6c77b740";
constexpr char kDefaultVoiceAppId[] = "25fb1a8d-52ba-4fc8-997f-db6efdebff14";
constexpr char kDefaultFusionAppId[] = "fbca4ad1-a117-4aad-ad61-b6a31969f9c4";

struct PhotonField {
    QString UcPhotonConfig::*value;
    const char* key;
    const char* name;
    int maxBytes;
};

constexpr PhotonField fields[] = {
    {&UcPhotonConfig::realtimeAppId, "realtimeAppId", "Realtime App ID", 63},
    {&UcPhotonConfig::voiceAppId, "voiceAppId", "Voice App ID", 63},
    {&UcPhotonConfig::fusionAppId, "fusionAppId", "Fusion App ID", 63},
    {&UcPhotonConfig::nickname, "nickname", "Nickname", 63},
};

struct PhotonFlag {
    bool UcPhotonConfig::*value;
    const char* key;
    const char* name;
};

constexpr PhotonFlag flags[] = {
    {&UcPhotonConfig::keepGameApp, "keepGameApp", "KeepGameApp"},
    {&UcPhotonConfig::verboseLog, "verboseLog", "VerboseLog"},
};

QString cleanPhotonField(const QString& value)
{
    QString cleaned;
    cleaned.reserve(value.size());
    for (const QChar ch : value) {
        const ushort code = ch.unicode();
        if (code < 0x20 || code == 0x7f)
            continue;
        cleaned.append(ch);
    }
    return cleaned.trimmed();
}

void appendLine(QByteArray& out, const char* key, const QString& value)
{
    out += QByteArray(key) + '=' + value.toUtf8() + '\n';
}

struct PhotonFlavor {
    bool realtime = false;
    bool fusion = false;
    bool voice = false;
};

PhotonFlavor photonFlavor(const QStringList& components)
{
    PhotonFlavor flavor;
    for (const auto& component : components) {
        if (component == QStringLiteral("PUN") || component == QStringLiteral("Realtime"))
            flavor.realtime = true;
        else if (component == QStringLiteral("Fusion"))
            flavor.fusion = true;
        else if (component == QStringLiteral("Voice"))
            flavor.voice = true;
    }
    return flavor;
}

} // namespace

QString ucPhotonValidationError(const UcPhotonConfig& config)
{
    for (const auto& field : fields) {
        const auto value = (config.*field.value).trimmed();
        if (value.toUtf8().size() > field.maxBytes)
            return QCoreApplication::translate("Core", "%1 must fit in %2 UTF-8 bytes. Settings were not saved.")
                .arg(QString::fromLatin1(field.name)).arg(field.maxBytes);
        if (field.value != &UcPhotonConfig::nickname && !value.isEmpty()
            && (value.size() != 36 || QUuid::fromString(value).isNull()))
            return QCoreApplication::translate("Core", "%1 must be a valid GUID or blank.")
                .arg(QString::fromLatin1(field.name));
    }
    return {};
}

UcPhotonConfig normalizeUcPhotonConfig(const UcPhotonConfig& config)
{
    auto normalized = config;
    for (const auto& field : fields) {
        auto& value = normalized.*field.value;
        value = cleanPhotonField(value);
        auto bytes = value.toUtf8();
        if (bytes.size() > field.maxBytes) {
            int end = field.maxBytes;
            while ((bytes.at(end) & 0xc0) == 0x80)
                --end;
            value = QString::fromUtf8(bytes.constData(), end).trimmed();
        }
    }
    return normalized;
}

ResolvedPhotonConfig resolveUcPhotonConfig(const UcPhotonConfig& overrides,
                                           const QStringList& components)
{
    if (components.isEmpty())
        return {};
    auto effective = normalizeUcPhotonConfig(overrides);
    const auto flavor = photonFlavor(components);
    if (flavor.realtime && effective.realtimeAppId.isEmpty())
        effective.realtimeAppId = QString::fromLatin1(kDefaultRealtimeAppId);
    if (flavor.voice && effective.voiceAppId.isEmpty())
        effective.voiceAppId = QString::fromLatin1(kDefaultVoiceAppId);
    if (flavor.fusion && effective.fusionAppId.isEmpty())
        effective.fusionAppId = QString::fromLatin1(kDefaultFusionAppId);
    const bool ready = effective.keepGameApp
        || ((flavor.realtime || flavor.fusion)
            && (!flavor.realtime || !effective.realtimeAppId.isEmpty())
            && (!flavor.fusion || !effective.fusionAppId.isEmpty())
            && (!flavor.voice || !effective.voiceAppId.isEmpty())
            && ucPhotonValidationError(effective).isEmpty());
    return ready ? ResolvedPhotonConfig{effective, true} : ResolvedPhotonConfig{};
}

bool ucPhotonConfigEmpty(const UcPhotonConfig& config)
{
    return normalizeUcPhotonConfig(config) == UcPhotonConfig{};
}

QVariantMap ucPhotonConfigMap(const UcPhotonConfig& raw)
{
    const auto config = normalizeUcPhotonConfig(raw);
    QVariantMap values;
    for (const auto& field : fields)
        values.insert(QString::fromLatin1(field.key), config.*field.value);
    for (const auto& flag : flags)
        values.insert(QString::fromLatin1(flag.key), config.*flag.value);
    return values;
}

UcPhotonConfig ucPhotonConfigFromMap(const QVariantMap& values)
{
    UcPhotonConfig config;
    for (const auto& field : fields)
        config.*field.value = values.value(QString::fromLatin1(field.key)).toString();
    for (const auto& flag : flags)
        config.*flag.value = values.value(QString::fromLatin1(flag.key)).toBool();
    return config;
}

QByteArray ucPhotonSections(const UcPhotonConfig& raw)
{
    const auto config = normalizeUcPhotonConfig(raw);
    QByteArray out;
    if (config.keepGameApp) {
        out += "[Realtime]\nKeepGameApp=1\n";
        if (config.verboseLog)
            out += "VerboseLog=1\n";
        return out;
    }

    const bool realtimeSection = !config.realtimeAppId.isEmpty() || !config.voiceAppId.isEmpty()
        || !config.nickname.isEmpty() || (config.verboseLog && config.fusionAppId.isEmpty());
    if (realtimeSection) {
        out += "[Realtime]\n";
        if (!config.realtimeAppId.isEmpty())
            appendLine(out, "PhotonAppIdRealtime", config.realtimeAppId);
        if (!config.voiceAppId.isEmpty())
            appendLine(out, "PhotonAppIdVoice", config.voiceAppId);
        if (!config.nickname.isEmpty())
            appendLine(out, "Nickname", config.nickname);
        out += "ForcedAuthType=0\n";
        if (config.verboseLog)
            out += "VerboseLog=1\n";
    }
    if (!config.fusionAppId.isEmpty()) {
        out += "[Fusion]\n";
        appendLine(out, "PhotonAppIdFusion", config.fusionAppId);
        out += "ForcedAuthType=0\n";
        if (config.verboseLog)
            out += "VerboseLog=1\n";
    }
    return out;
}

std::optional<UcPhotonConfig> parseUcPhotonSections(const QByteArray& section)
{
    if (section.isEmpty())
        return UcPhotonConfig{};
    if (!section.endsWith('\n'))
        return std::nullopt;
    UcPhotonConfig config;
    for (const auto& line : section.split('\n')) {
        if (line.isEmpty() || line == "[Realtime]" || line == "[Fusion]" || line == "ForcedAuthType=0")
            continue;
        if (line == "VerboseLog=1") {
            config.verboseLog = true;
            continue;
        }
        if (line == "KeepGameApp=1") {
            config.keepGameApp = true;
            continue;
        }
        const auto split = line.indexOf('=');
        if (split <= 0)
            return std::nullopt;
        const auto key = line.first(split);
        const auto value = QString::fromUtf8(line.sliced(split + 1));
        if (key == "PhotonAppIdRealtime")
            config.realtimeAppId = value;
        else if (key == "PhotonAppIdVoice")
            config.voiceAppId = value;
        else if (key == "PhotonAppIdFusion")
            config.fusionAppId = value;
        else if (key == "Nickname")
            config.nickname = value;
        else
            return std::nullopt;
    }
    // The writer defines the grammar. Comparing bytes also checks section
    // membership, ordering, duplicate keys and normalization without a second schema.
    if (ucPhotonSections(config) != section)
        return std::nullopt;
    return config;
}

} // namespace arachnel::core
