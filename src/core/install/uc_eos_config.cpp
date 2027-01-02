#include "uc_eos_config.h"

#include <QByteArray>
#include <QCoreApplication>

namespace arachnel::core {

namespace {

struct EosField {
    QString UcEosConfig::*value;
    const char* key;
    const char* name;
    int maxBytes;
};

constexpr EosField fields[] = {
    {&UcEosConfig::productId, "productId", "ProductId", 63},
    {&UcEosConfig::sandboxId, "sandboxId", "SandboxId", 63},
    {&UcEosConfig::deploymentId, "deploymentId", "DeploymentId", 63},
    {&UcEosConfig::clientId, "clientId", "ClientId", 127},
    {&UcEosConfig::clientSecret, "clientSecret", "ClientSecret", 255},
    {&UcEosConfig::displayName, "displayName", "DisplayName", 63},
};

struct EosFlag {
    bool UcEosConfig::*value;
    const char* key;
    const char* name;
};

constexpr EosFlag flags[] = {
    {&UcEosConfig::keepGameApp, "keepGameApp", "KeepGameApp"},
    {&UcEosConfig::noPresence, "noPresence", "NoPresence"},
    {&UcEosConfig::verboseLog, "verboseLog", "VerboseLog"},
    {&UcEosConfig::anonAuth, "anonAuth", "AnonAuth"},
    {&UcEosConfig::steamAccounts, "steamAccounts", "SteamAccounts"},
};

QString cleanEosField(const QString& value)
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

} // namespace

bool ucEosDefaultsNoPresence(const QString& appId)
{
    // Far Far West (3124540) and StarRupture (1631270) fail CreateLobby with
    // EOS_InvalidUser when presence is enabled for the anonymous Device ID user.
    return appId == QStringLiteral("3124540") || appId == QStringLiteral("1631270");
}

bool ucEosDefaultsSteamAccounts(const QString& appId)
{
    // 7 Days to Die verifies its EOS ID token; Absolum checks the linked Steam ID.
    return appId == QStringLiteral("251570") || appId == QStringLiteral("1904480");
}

QString ucEosLengthError(const UcEosConfig& config)
{
    for (const auto& field : fields) {
        if (cleanEosField(config.*field.value).toUtf8().size() > field.maxBytes)
            return QCoreApplication::translate("Core", "%1 must fit in %2 UTF-8 bytes. Settings were not saved.")
                .arg(QString::fromLatin1(field.name)).arg(field.maxBytes);
    }
    return {};
}

UcEosConfig normalizeUcEosConfig(const UcEosConfig& config)
{
    auto normalized = config;
    for (const auto& field : fields) {
        auto& value = normalized.*field.value;
        value = cleanEosField(value);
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

bool ucEosConfigComplete(const UcEosConfig& config)
{
    const auto normalized = normalizeUcEosConfig(config);
    return !normalized.productId.isEmpty() && !normalized.sandboxId.isEmpty()
        && !normalized.deploymentId.isEmpty() && !normalized.clientId.isEmpty()
        && !normalized.clientSecret.isEmpty();
}

bool ucEosUsesCustomApp(const UcEosConfig& config)
{
    return !config.keepGameApp && config.useCustomApp.value_or(true) && ucEosConfigComplete(config);
}

bool ucEosConfigEmpty(const UcEosConfig& config)
{
    return normalizeUcEosConfig(config) == UcEosConfig{};
}

QVariantMap ucEosConfigMap(const UcEosConfig& raw)
{
    const auto config = normalizeUcEosConfig(raw);
    QVariantMap values;
    for (const auto& field : fields) {
        if (field.value != &UcEosConfig::clientSecret)
            values.insert(QString::fromLatin1(field.key), config.*field.value);
    }
    values.insert(QStringLiteral("hasClientSecret"), !config.clientSecret.isEmpty());
    for (const auto& flag : flags)
        values.insert(QString::fromLatin1(flag.key), config.*flag.value);
    if (config.useCustomApp.has_value())
        values.insert(QStringLiteral("useCustomApp"), *config.useCustomApp);
    if (config.disableSteamAccounts)
        values.insert(QStringLiteral("disableSteamAccounts"), true);
    return values;
}

UcEosConfig ucEosConfigFromMap(const QVariantMap& values)
{
    UcEosConfig config;
    for (const auto& field : fields)
        config.*field.value = values.value(QString::fromLatin1(field.key)).toString();
    for (const auto& flag : flags)
        config.*flag.value = values.value(QString::fromLatin1(flag.key)).toBool();
    if (values.contains(QStringLiteral("useCustomApp")))
        config.useCustomApp = values.value(QStringLiteral("useCustomApp")).toBool();
    config.disableSteamAccounts = values.value(QStringLiteral("disableSteamAccounts")).toBool();
    return config;
}

QByteArray ucEosSection(const UcEosConfig& raw)
{
    const auto config = normalizeUcEosConfig(raw);
    // A parsed or older configuration has no explicit mode; keep its legacy grammar.
    // An explicit built-in or game-app selection leaves the stored credentials out of the INI.
    const bool complete = ucEosConfigComplete(config)
        && (!config.useCustomApp.has_value() || ucEosUsesCustomApp(config));
    QByteArray body;
    for (const auto& field : fields) {
        if (!complete && field.value != &UcEosConfig::displayName)
            continue;
        const auto& value = config.*field.value;
        if (!value.isEmpty())
            body += QByteArray(field.name) + '=' + value.toUtf8() + '\n';
    }
    for (const auto& flag : flags) {
        if (config.*flag.value)
            body += QByteArray(flag.name) + "=1\n";
        else if (flag.value == &UcEosConfig::steamAccounts && config.disableSteamAccounts)
            body += "SteamAccounts=0\n";
    }
    return body.isEmpty() ? QByteArray() : QByteArray("[EOS]\n") + body;
}

std::optional<UcEosConfig> parseUcEosSection(const QByteArray& section)
{
    const QByteArray tag("[EOS]\n");
    if (!section.startsWith(tag))
        return std::nullopt;
    UcEosConfig config;
    for (const auto& line : section.mid(tag.size()).split('\n')) {
        const auto split = line.indexOf('=');
        if (split <= 0)
            continue;
        const auto name = line.left(split);
        const auto value = line.mid(split + 1);
        for (const auto& field : fields) {
            if (name == field.name)
                config.*field.value = QString::fromUtf8(value);
        }
        for (const auto& flag : flags) {
            if (name == flag.name) {
                config.*flag.value = value == "1";
                if (flag.value == &UcEosConfig::steamAccounts)
                    config.disableSteamAccounts = value == "0";
            }
        }
    }
    // New flags may be inserted anywhere within the EOS section.
    auto canonical = section;
    for (const auto& name : {QByteArray("AnonAuth=1\n"), QByteArray("SteamAccounts=1\n"),
                             QByteArray("SteamAccounts=0\n")}) {
        const auto line = canonical.indexOf('\n' + name);
        if (line >= 0) {
            canonical.remove(line + 1, name.size());
            canonical.append(name);
        }
    }
    // Reject duplicates, extra lines, incomplete credentials and invalid flags.
    if (ucEosSection(config) != canonical)
        return std::nullopt;
    return config;
}

} // namespace arachnel::core
