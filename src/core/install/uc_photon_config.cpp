#include "uc_photon_config.h"

#include <QCoreApplication>

namespace arachnel::core {

namespace {

// Shared Photon applications used when a game has no per-game override.
// Point each application's Custom Authentication provider at kUcPhotonAuthUrl.
// Leave empty until the shared applications exist; a game with no app ID is
// left untouched rather than redirected to an empty or invalid AppId.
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

QString ucPhotonLengthError(const UcPhotonConfig& config)
{
    for (const auto& field : fields) {
        if (cleanPhotonField(config.*field.value).toUtf8().size() > field.maxBytes)
            return QCoreApplication::translate("Core", "%1 must fit in %2 UTF-8 bytes. Settings were not saved.")
                .arg(QString::fromLatin1(field.name)).arg(field.maxBytes);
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

UcPhotonConfig ucPhotonEffectiveConfig(const UcPhotonConfig& config,
                                       const QStringList& components)
{
    auto effective = normalizeUcPhotonConfig(config);
    const auto flavor = photonFlavor(components);
    if (flavor.realtime && effective.realtimeAppId.isEmpty())
        effective.realtimeAppId = QString::fromLatin1(kDefaultRealtimeAppId);
    if (flavor.voice && effective.voiceAppId.isEmpty())
        effective.voiceAppId = QString::fromLatin1(kDefaultVoiceAppId);
    if (flavor.fusion && effective.fusionAppId.isEmpty())
        effective.fusionAppId = QString::fromLatin1(kDefaultFusionAppId);
    return normalizeUcPhotonConfig(effective);
}

bool ucPhotonConfigReady(const UcPhotonConfig& config, bool realtime, bool fusion, bool voice)
{
    if (normalizeUcPhotonConfig(config).keepGameApp)
        return true;
    if (!realtime && !fusion)
        return false;
    QStringList components;
    if (realtime)
        components << QStringLiteral("Realtime");
    if (fusion)
        components << QStringLiteral("Fusion");
    if (voice)
        components << QStringLiteral("Voice");
    const auto effective = ucPhotonEffectiveConfig(config, components);
    if (realtime && effective.realtimeAppId.isEmpty())
        return false;
    if (fusion && effective.fusionAppId.isEmpty())
        return false;
    if (voice && effective.voiceAppId.isEmpty())
        return false;
    return true;
}

bool ucPhotonConfigReadyForComponents(const UcPhotonConfig& config, const QStringList& components)
{
    const auto flavor = photonFlavor(components);
    return ucPhotonConfigReady(config, flavor.realtime, flavor.fusion, flavor.voice);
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
    enum class Current { None, Realtime, Fusion };
    Current current = Current::None;
    UcPhotonConfig config;
    const auto lines = section.split('\n');
    for (qsizetype i = 0; i + 1 < lines.size(); ++i) {
        const auto& line = lines.at(i);
        if (line == "[Realtime]") {
            if (current != Current::None)
                return std::nullopt;
            current = Current::Realtime;
            continue;
        }
        if (line == "[Fusion]") {
            if (current == Current::Fusion)
                return std::nullopt;
            current = Current::Fusion;
            continue;
        }
        if (current == Current::None)
            return std::nullopt;
        const auto split = line.indexOf('=');
        if (split <= 0)
            return std::nullopt;
        const auto name = line.left(split);
        const auto value = line.mid(split + 1);
        if (current == Current::Realtime) {
            if (name == "PhotonAppIdRealtime")
                config.realtimeAppId = QString::fromUtf8(value);
            else if (name == "PhotonAppIdVoice")
                config.voiceAppId = QString::fromUtf8(value);
            else if (name == "Nickname")
                config.nickname = QString::fromUtf8(value);
            else if (name == "ForcedAuthType" && value == "0") {
            } else if (name == "VerboseLog" && value == "1")
                config.verboseLog = true;
            else if (name == "KeepGameApp" && value == "1")
                config.keepGameApp = true;
            else
                return std::nullopt;
        } else if (current == Current::Fusion) {
            if (name == "PhotonAppIdFusion")
                config.fusionAppId = QString::fromUtf8(value);
            else if (name == "ForcedAuthType" && value == "0") {
            } else if (name == "VerboseLog" && value == "1")
                config.verboseLog = true;
            else
                return std::nullopt;
        }
    }
    // Only rewrite our exact format. This rejects duplicates, extra keys,
    // non-canonical ordering and externally modified values.
    if (ucPhotonSections(config) != section)
        return std::nullopt;
    return config;
}

} // namespace arachnel::core
