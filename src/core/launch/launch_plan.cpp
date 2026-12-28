#include "launch_plan.h"

#include "launch_resolver.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>

#include <algorithm>

namespace arachnel::core {

bool hasUsableExecutable(const LaunchInfo& info)
{
    return !info.executable.isEmpty() && QFileInfo::exists(info.executable);
}

const GameLaunchOption* findSelectedLaunchOption(const QVector<GameLaunchOption>& options,
                                                 const QString& selectedId)
{
    if (selectedId.isEmpty())
        return nullptr;
    for (const GameLaunchOption& opt : options) {
        if (opt.id == selectedId && !opt.executable.isEmpty() && QFileInfo::exists(opt.executable))
            return &opt;
    }
    return nullptr;
}

void applySelectedLaunchOption(LaunchInfo& info, const QVector<GameLaunchOption>& options,
                               const QString& selectedId)
{
    if (hasUsableExecutable(info))
        return;
    if (const auto* opt = findSelectedLaunchOption(options, selectedId)) {
        info.executable = opt->executable;
        info.workingDirectory = opt->workingDirectory.isEmpty()
                                    ? QFileInfo(opt->executable).absolutePath()
                                    : opt->workingDirectory;
        info.arguments = opt->arguments;
    }
}

void applyOfflineSteamEnvironment(LaunchInfo& info, const QString& appId)
{
    info.environmentExtras.insert(QStringLiteral("SteamAppId"), appId);
    info.environmentExtras.insert(QStringLiteral("SteamGameId"), appId);
    info.environmentExtras.remove(QStringLiteral("SteamOverlayGameId"));
    info.wineDllOverrides = QStringLiteral("steam_api64,steam_api=n,b");
#if defined(Q_OS_LINUX)
    // Proton's steam.exe can register the launch before the game loads its API.
    info.wineDllOverrides += QStringLiteral(";lsteamclient=d");
    info.environmentExtras.insert(QStringLiteral("ENABLE_VK_LAYER_VALVE_steam_overlay_1"), QStringLiteral("0"));
#endif
}

bool launchesThroughSteamStore(const QStringList& arguments)
{
    return std::any_of(arguments.cbegin(), arguments.cend(), [](const QString& arg) {
        return arg.startsWith(QStringLiteral("steam://rungameid/"), Qt::CaseInsensitive);
    });
}

QString fakeSteamAppIdIn(const QString& fixDir)
{
    const auto readFakeAppId = [](const QString& path) -> QString {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
            return {};
        const QString text = QString::fromUtf8(file.readAll());
        for (const QString& line : text.split(QLatin1Char('\n'))) {
            const QString t = line.trimmed();
            if (t.startsWith(QLatin1String("FakeAppId="), Qt::CaseInsensitive))
                return t.section(QLatin1Char('='), 1).trimmed();
        }
        return {};
    };
    const QDir dir(fixDir);
    const QString onlineFixIni = dir.filePath(QStringLiteral("OnlineFix.ini"));
    const QString steamFixIni = dir.filePath(QStringLiteral("SteamFix.ini"));
    QString id;
    if (QFileInfo::exists(onlineFixIni))
        id = readFakeAppId(onlineFixIni);
    else if (QFileInfo::exists(steamFixIni))
        id = readFakeAppId(steamFixIni);
    return id.isEmpty() ? QStringLiteral("480") : id;
}

bool isSteamFixLayer(const QString& fixDir, const QHash<QString, QString>& environmentExtras)
{
    const QDir dir(fixDir);
    if (dir.exists(QStringLiteral("SteamFix.ini")) || dir.exists(QStringLiteral("SteamFix64.dll"))
        || dir.exists(QStringLiteral("SteamFix32.dll")))
        return true;
#if defined(Q_OS_LINUX)
    // A SteamFix layer beside the executable can belong to a different fix than the one
    // the install scan found; applyOnlineFixLaunchInfo marks it with a null SteamAppId.
    const auto appId = environmentExtras.constFind(QStringLiteral("SteamAppId"));
    return appId != environmentExtras.constEnd() && appId.value().isNull();
#else
    Q_UNUSED(environmentExtras);
    return false;
#endif
}

bool addVrArguments(LaunchInfo& info, const QStringList& userLaunchArgs,
                    const QStringList& suggestedArgs)
{
    if (suggestedArgs.isEmpty())
        return false;
    for (const auto& arg : userLaunchArgs + info.arguments) {
        const auto flag = arg.section(QLatin1Char('='), 0, 0).toLower();
        if (flag == "-vr" || flag == "/vr" || flag == "-vrmode" || flag == "/vrmode")
            return false;
    }
    info.arguments += suggestedArgs;
    return true;
}

QStringList launchEnvironmentSummary(const ResolvedLaunch& resolved)
{
    QStringList lines;
    const QString wineDll = resolved.environment.value(QStringLiteral("WINEDLLOVERRIDES"));
    if (!wineDll.isEmpty())
        lines << QStringLiteral("WINEDLLOVERRIDES: %1").arg(wineDll);
    const QString preload = resolved.environment.value(QStringLiteral("LD_PRELOAD"));
    if (!preload.isEmpty())
        lines << QStringLiteral("LD_PRELOAD: %1").arg(preload);
    const QString steamAppId = resolved.environment.value(QStringLiteral("SteamAppId"));
    const QString steamGameId = resolved.environment.value(QStringLiteral("SteamGameId"));
    if (resolved.unsetSteamAppId) {
        lines << QStringLiteral("SteamAppId left unset for SteamFix");
    } else if (!steamAppId.isEmpty() || !steamGameId.isEmpty()) {
        lines << QStringLiteral("SteamAppId=%1 SteamGameId=%2")
                     .arg(steamAppId.isEmpty() ? QStringLiteral("-") : steamAppId,
                          steamGameId.isEmpty() ? QStringLiteral("-") : steamGameId);
    }
    return lines;
}

} // namespace arachnel::core
