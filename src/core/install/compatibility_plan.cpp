#include "compatibility_plan.h"
#include "catalog_types.h"

#include <QJsonDocument>
#include <QSettings>
#include <QUrl>

namespace arachnel::core {
namespace {

QString preference(const QString& id)
{
    return QStringLiteral("compatibility/automatic/") + QString::fromLatin1(QUrl::toPercentEncoding(id));
}

QString multiplayerReport(const QString& id, const QString& platform, int bits)
{
    if (bits != 64)
        return {};
    if (id == "3618030" && (platform == "windows" || platform == "linux"))
        return QStringLiteral("flock-around");
    if (platform != "windows")
        return {};
    if (id == "3883570")
        return QStringLiteral("joined");
    if (id == "1203620")
        return QStringLiteral("servers");
    return {};
}

bool eligible(const QVariantMap& info, const QString& appId)
{
    return appId.toUInt() && info.value("windowsExecutable").toBool()
        && !info.value("installUnavailable").toBool()
        && !info.value("compatibilityMode").toString().startsWith("refix")
        && !info.value("unsteamEnabled").toBool();
}

bool singlePlayerOnly(const QVariantMap& info)
{
    if (info.value("playModeMask").toInt() != kPlayModeSingle)
        return false;
    // Steamworks is used for achievements and other single-player features too.
    auto services = info.value("multiplayerComponents").toStringList();
    services.removeAll(QStringLiteral("Steamworks"));
    return services.isEmpty() && info.value("photonComponents").toStringList().isEmpty();
}

} // namespace

CompatibilityPlan chooseCompatibility(const QVariantMap& info, const QString& appId,
                                      const QString& platform, const QJsonObject& results)
{
    const auto current = info.value("compatibilityMode").toString();
    if (!eligible(info, appId))
        return {};
    const QString key = platform + "/" + appId + "/";
    const auto report = multiplayerReport(appId, platform, info.value("windowsBits").toInt());
    const bool api = info.value("adjacentSteamApi").toBool()
        || info.value("steamApiPaths").toStringList().size() == 1;
    const bool fix = info.value("onlineFixCanToggle").toBool() || current == "online-fix";
    const auto usable = [&](const QString& mode) {
        if (results.value(key + mode).toString() == "failed")
            return false;
        if (mode == "online-fix") return fix;
        if (mode == "uc-online2" || mode == "offline") return api || current == mode;
        return mode == "original";
    };
    for (const auto& mode : QStringList{current, "original", "uc-online2", "online-fix"}) {
        if (results.value(key + mode).toString() == "worked" && usable(mode))
            return {mode, "personal", report};
    }
    if (!report.isEmpty() && usable("uc-online2"))
        return {"uc-online2", "report", report};
    if (report.isEmpty() && singlePlayerOnly(info) && usable("offline"))
        return {"offline", "single", {}};
    // Losing catalog metadata temporarily must not move an offline save to a different profile.
    if (current == "offline" && !info.value("playModeMask").toInt() && usable(current))
        return {current, "keep", report};
    if (usable("uc-online2"))
        return {"uc-online2", "api", report};
    if (usable("online-fix"))
        return {"online-fix", "package", report};
    if (usable("original"))
        return {"original", "fallback", report};
    return {current, "exhausted", report};
}

void addCompatibilityPlan(QVariantMap& info, const QString& entryId, const QString& appId)
{
    if (appId.isEmpty() || !info.value("windowsExecutable").toBool())
        return;
#ifdef Q_OS_WIN
    const QString platform = QStringLiteral("windows");
#elif defined(Q_OS_LINUX)
    const QString platform = QStringLiteral("linux");
#else
    const QString platform = QStringLiteral("osx");
#endif
    const QSettings settings;
    const auto results = QJsonDocument::fromJson(settings.value("compatibility/playtests").toByteArray()).object();
    const auto plan = chooseCompatibility(info, appId, platform, results);
    if (plan.target.isEmpty())
        return;
    const QString current = info.value("compatibilityMode").toString();
    const bool played = !info.value("lastPlayedAt").toString().isEmpty() || info.value("playtimeMs").toLongLong();
    const bool fresh = !played && (current == "online-fix"
        || (current == "original" && !info.value("onlineFixPresent").toBool()));
    const auto key = preference(entryId);
    info.insert("automaticMode", settings.value(key, fresh).toBool());
    info.insert("preservingPlayedMode", played && !settings.contains(key));
    info.insert("automaticTarget", plan.target);
    info.insert("automaticReason", plan.reason);
    info.insert("compatibilityReport", plan.report);
    info.insert("playtestKey", platform + "/" + appId + "/" + current);
}

void rememberAutomaticMode(const QString& entryId, bool automatic)
{
    QSettings().setValue(preference(entryId), automatic);
}

} // namespace arachnel::core
