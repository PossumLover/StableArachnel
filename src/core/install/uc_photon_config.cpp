#include "uc_photon_config.h"

#include <QCoreApplication>
#include <QSet>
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
    {&UcPhotonConfig::localMode, "localMode", "LocalMode"},
    {&UcPhotonConfig::boltKeepGameApp, "boltKeepGameApp", "Bolt KeepGameApp"},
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
    bool bolt = false;
};

PhotonFlavor photonFlavor(const QStringList& components)
{
    PhotonFlavor flavor;
    for (const auto& component : components) {
        if (component == QStringLiteral("PUN") || component == QStringLiteral("Realtime"))
            flavor.realtime = true;
        else if (component == QStringLiteral("Fusion"))
            flavor.fusion = true;
        else if (component == QStringLiteral("Bolt"))
            flavor.bolt = true;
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

QString ucPhotonModeKey(UcPhotonMode mode)
{
    switch (mode) {
    case UcPhotonMode::Automatic: return QStringLiteral("automatic");
    case UcPhotonMode::Local: return QStringLiteral("local");
    case UcPhotonMode::Cloud: return QStringLiteral("cloud");
    case UcPhotonMode::KeepGameApp: return QStringLiteral("keep-game-app");
    }
    return QStringLiteral("automatic");
}

UcPhotonMode ucPhotonPreferenceMode(const UcPhotonConfig& config)
{
    if (config.mode)
        return *config.mode;
    if (config.localMode)
        return UcPhotonMode::Local;
    if (config.keepGameApp || config.boltKeepGameApp)
        return UcPhotonMode::KeepGameApp;
    if (!config.realtimeAppId.isEmpty() || !config.voiceAppId.isEmpty() || !config.fusionAppId.isEmpty())
        return UcPhotonMode::Cloud;
    return UcPhotonMode::Automatic;
}

UcPhotonConfig ucPhotonPreferenceForInstall(const UcPhotonConfig& saved, const UcPhotonConfig& installed)
{
    auto preference = normalizeUcPhotonConfig(saved);
    const auto savedMode = ucPhotonPreferenceMode(preference);
    if (saved.mode || savedMode != UcPhotonMode::Automatic) {
        preference.mode = savedMode;
        return preference;
    }

    // Legacy INIs contain the resolved shared GUIDs, even when the library
    // has no override. Import only custom GUIDs and explicit pass-through.
    if (installed.realtimeAppId.compare(QString::fromLatin1(kDefaultRealtimeAppId), Qt::CaseInsensitive) != 0)
        preference.realtimeAppId = installed.realtimeAppId;
    if (installed.voiceAppId.compare(QString::fromLatin1(kDefaultVoiceAppId), Qt::CaseInsensitive) != 0)
        preference.voiceAppId = installed.voiceAppId;
    if (installed.fusionAppId.compare(QString::fromLatin1(kDefaultFusionAppId), Qt::CaseInsensitive) != 0)
        preference.fusionAppId = installed.fusionAppId;
    if (!installed.nickname.isEmpty())
        preference.nickname = installed.nickname;
    preference.verboseLog = preference.verboseLog || installed.verboseLog;
    if (installed.localMode)
        preference.mode = UcPhotonMode::Automatic;
    else if (installed.keepGameApp || installed.boltKeepGameApp)
        preference.mode = UcPhotonMode::KeepGameApp;
    else
        preference.mode = ucPhotonPreferenceMode(preference);
    return preference;
}

bool ucPhotonSupportsLocal(const QStringList& components)
{
    const auto flavor = photonFlavor(components);
    return !flavor.fusion && (flavor.realtime || flavor.bolt);
}

bool ucPhotonSupportsCloud(const QStringList& components)
{
    const auto flavor = photonFlavor(components);
    return flavor.fusion || (flavor.realtime && !flavor.bolt);
}

ResolvedPhotonConfig resolveUcPhotonConfig(const UcPhotonConfig& overrides,
                                           const QStringList& components)
{
    if (components.isEmpty())
        return {};
    const auto flavor = photonFlavor(components);
    const bool localSupported = ucPhotonSupportsLocal(components);
    const bool cloudSupported = ucPhotonSupportsCloud(components);
    auto mode = ucPhotonPreferenceMode(overrides);
    if (mode == UcPhotonMode::Automatic || (mode == UcPhotonMode::Local && !localSupported))
        mode = localSupported ? UcPhotonMode::Local : UcPhotonMode::Cloud;
    if (mode == UcPhotonMode::Cloud && !cloudSupported) {
        if (!flavor.bolt)
            return {};
        mode = UcPhotonMode::KeepGameApp;
    }

    auto effective = normalizeUcPhotonConfig(overrides);
    if (!ucPhotonValidationError(effective).isEmpty())
        return {};
    effective.mode.reset(); // The INI contains only the effective settings.
    effective.localMode = mode == UcPhotonMode::Local;
    effective.keepGameApp = mode == UcPhotonMode::KeepGameApp && !flavor.bolt;
    effective.boltKeepGameApp = mode == UcPhotonMode::KeepGameApp && flavor.bolt;
    if (mode != UcPhotonMode::Cloud) {
        effective.realtimeAppId.clear();
        effective.voiceAppId.clear();
        effective.fusionAppId.clear();
        if (mode == UcPhotonMode::KeepGameApp)
            effective.nickname.clear();
    } else {
        if (!flavor.realtime)
            effective.realtimeAppId.clear();
        else if (effective.realtimeAppId.isEmpty())
            effective.realtimeAppId = QString::fromLatin1(kDefaultRealtimeAppId);
        if (!flavor.voice)
            effective.voiceAppId.clear();
        else if (effective.voiceAppId.isEmpty())
            effective.voiceAppId = QString::fromLatin1(kDefaultVoiceAppId);
        if (!flavor.fusion)
            effective.fusionAppId.clear();
        else if (effective.fusionAppId.isEmpty())
            effective.fusionAppId = QString::fromLatin1(kDefaultFusionAppId);
    }
    if (!ucPhotonValidationError(effective).isEmpty())
        return {};
    return {effective, true, mode};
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
    if (config.mode)
        values.insert(QStringLiteral("mode"), ucPhotonModeKey(*config.mode));
    return values;
}

UcPhotonConfig ucPhotonConfigFromMap(const QVariantMap& values)
{
    UcPhotonConfig config;
    for (const auto& field : fields)
        config.*field.value = values.value(QString::fromLatin1(field.key)).toString();
    for (const auto& flag : flags)
        config.*flag.value = values.value(QString::fromLatin1(flag.key)).toBool();
    const auto mode = values.value(QStringLiteral("mode")).toString();
    for (const auto candidate : {UcPhotonMode::Automatic, UcPhotonMode::Local,
                                 UcPhotonMode::Cloud, UcPhotonMode::KeepGameApp}) {
        if (mode == ucPhotonModeKey(candidate))
            config.mode = candidate;
    }
    return config;
}

QByteArray ucPhotonSections(const UcPhotonConfig& raw)
{
    const auto config = normalizeUcPhotonConfig(raw);
    QByteArray out;
    if (config.keepGameApp && !config.localMode) {
        out += "[Realtime]\nKeepGameApp=1\n";
        if (config.verboseLog)
            out += "VerboseLog=1\n";
        if (config.boltKeepGameApp)
            out += "[Bolt]\nKeepGameApp=1\n";
        return out;
    }

    const bool realtimeSection = config.localMode || !config.realtimeAppId.isEmpty() || !config.voiceAppId.isEmpty()
        || !config.nickname.isEmpty() || (config.verboseLog && config.fusionAppId.isEmpty());
    if (realtimeSection) {
        out += "[Realtime]\n";
        if (config.localMode)
            out += "LocalMode=1\n";
        if (config.keepGameApp)
            out += "KeepGameApp=1\n";
        if (!config.realtimeAppId.isEmpty())
            appendLine(out, "PhotonAppIdRealtime", config.realtimeAppId);
        if (!config.voiceAppId.isEmpty())
            appendLine(out, "PhotonAppIdVoice", config.voiceAppId);
        if (!config.nickname.isEmpty())
            appendLine(out, "Nickname", config.nickname);
        if (!config.localMode)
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
    if (config.boltKeepGameApp)
        out += "[Bolt]\nKeepGameApp=1\n";
    return out;
}

std::optional<UcPhotonConfig> parseUcPhotonSections(const QByteArray& section)
{
    if (section.isEmpty())
        return UcPhotonConfig{};
    if (!section.endsWith('\n'))
        return std::nullopt;
    UcPhotonConfig config;
    QByteArray current;
    QSet<QByteArray> sections;
    QSet<QByteArray> keys;
    auto lines = section.split('\n');
    lines.removeLast();
    for (const auto& line : lines) {
        if (line == "[Realtime]" || line == "[Fusion]" || line == "[Bolt]") {
            if (sections.contains(line) || (!current.isEmpty() && keys.isEmpty()))
                return std::nullopt;
            current = line;
            sections.insert(line);
            keys.clear();
            continue;
        }

        const auto split = line.indexOf('=');
        if (current.isEmpty() || split <= 0)
            return std::nullopt;
        const auto key = line.first(split);
        const auto value = line.sliced(split + 1);
        if (keys.contains(key))
            return std::nullopt;
        keys.insert(key);
        const bool realtime = current == "[Realtime]";
        const bool fusion = current == "[Fusion]";
        if (key == "VerboseLog" && value == "1") {
            config.verboseLog = true;
        } else if (key == "KeepGameApp" && value == "1" && !fusion) {
            if (realtime)
                config.keepGameApp = true;
            else
                config.boltKeepGameApp = true;
        } else if (key == "LocalMode" && value == "1" && realtime) {
            config.localMode = true;
        } else if (key == "ForcedAuthType" && value == "0" && (realtime || fusion)) {
            continue;
        } else {
            const auto decoded = QString::fromUtf8(value);
            if (decoded.isEmpty() || decoded.toUtf8() != value || cleanPhotonField(decoded) != decoded)
                return std::nullopt;
            if (realtime && key == "PhotonAppIdRealtime")
                config.realtimeAppId = decoded;
            else if (realtime && key == "PhotonAppIdVoice")
                config.voiceAppId = decoded;
            else if (realtime && key == "Nickname")
                config.nickname = decoded;
            else if (fusion && key == "PhotonAppIdFusion")
                config.fusionAppId = decoded;
            else
                return std::nullopt;
        }
    }

    if (keys.isEmpty() || !ucPhotonValidationError(config).isEmpty()
        || (sections.contains("[Bolt]") && !config.boltKeepGameApp))
        return std::nullopt;

    // Keep the legacy grammar for existing configurations. The newer modes
    // allow an optional nickname and verbose logging without cloud auth settings,
    // and may be inserted into an existing set of Photon sections.
    if (!config.localMode && !config.boltKeepGameApp && ucPhotonSections(config) != section)
        return std::nullopt;
    if (config.keepGameApp && !config.localMode
        && (!config.realtimeAppId.isEmpty() || !config.voiceAppId.isEmpty()
            || !config.fusionAppId.isEmpty() || !config.nickname.isEmpty()))
        return std::nullopt;
    return config;
}

} // namespace arachnel::core
