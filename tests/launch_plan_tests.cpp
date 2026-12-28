// The decisions launchAfterRuntime makes before it starts a game, pinned so the
// function can be split without changing what a launch does.
#include "launch_plan.h"
#include "launch_resolver.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

using namespace arachnel::core;

namespace {

void writeFile(const QString& path, const QByteArray& bytes = "x")
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(bytes);
}

GameLaunchOption option(const QString& id, const QString& exe, const QString& workDir = {},
                        const QStringList& args = {})
{
    GameLaunchOption opt;
    opt.id = id;
    opt.executable = exe;
    opt.workingDirectory = workDir;
    opt.arguments = args;
    return opt;
}

} // namespace

class LaunchPlanTests : public QObject
{
    Q_OBJECT

private slots:
    void offlineSteamEnvironment()
    {
        LaunchInfo info;
        info.environmentExtras.insert("SteamOverlayGameId", "480");
        applyOfflineSteamEnvironment(info, "2701700");
        QCOMPARE(info.environmentExtras.value("SteamAppId"), "2701700");
        QCOMPARE(info.environmentExtras.value("SteamGameId"), "2701700");
        QVERIFY(!info.environmentExtras.contains("SteamOverlayGameId"));
#if defined(Q_OS_LINUX)
        QCOMPARE(info.wineDllOverrides, "steam_api64,steam_api=n,b;lsteamclient=d");
        QCOMPARE(info.environmentExtras.value("ENABLE_VK_LAYER_VALVE_steam_overlay_1"), "0");
#else
        QCOMPARE(info.wineDllOverrides, "steam_api64,steam_api=n,b");
#endif
    }

    void selectedOptionFillsAnEmptyLaunch()
    {
        QTemporaryDir dir;
        const QString exe = dir.filePath(QStringLiteral("bin/game.exe"));
        writeFile(exe);
        LaunchInfo info;
        applySelectedLaunchOption(info, {option("a", dir.filePath("other.exe")),
                                         option("b", exe, {}, {"-windowed"})},
                                  QStringLiteral("b"));
        QCOMPARE(info.executable, exe);
        QCOMPARE(info.workingDirectory, QFileInfo(exe).absolutePath());
        QCOMPARE(info.arguments, QStringList{"-windowed"});
    }

    void selectedOptionKeepsItsOwnWorkingDirectory()
    {
        QTemporaryDir dir;
        const QString exe = dir.filePath(QStringLiteral("game.exe"));
        writeFile(exe);
        LaunchInfo info;
        applySelectedLaunchOption(info, {option("b", exe, dir.filePath("data"))}, "b");
        QCOMPARE(info.workingDirectory, dir.filePath("data"));
    }

    void selectedOptionReplacesAMissingPluginExecutable()
    {
        QTemporaryDir dir;
        const QString exe = dir.filePath(QStringLiteral("game.exe"));
        writeFile(exe);
        LaunchInfo info;
        info.executable = dir.filePath(QStringLiteral("gone.exe"));
        info.arguments = {"-plugin"};
        applySelectedLaunchOption(info, {option("b", exe)}, "b");
        QCOMPARE(info.executable, exe);
        QCOMPARE(info.arguments, QStringList{});
    }

    void selectedOptionLeavesAWorkingPluginLaunchAlone()
    {
        QTemporaryDir dir;
        const QString pluginExe = dir.filePath(QStringLiteral("plugin.exe"));
        const QString optionExe = dir.filePath(QStringLiteral("option.exe"));
        writeFile(pluginExe);
        writeFile(optionExe);
        LaunchInfo info;
        info.executable = pluginExe;
        applySelectedLaunchOption(info, {option("b", optionExe)}, "b");
        QCOMPARE(info.executable, pluginExe);
    }

    void selectedOptionWithoutItsFileIsSkipped()
    {
        QTemporaryDir dir;
        LaunchInfo info;
        applySelectedLaunchOption(info, {option("b", dir.filePath("gone.exe"))}, "b");
        QVERIFY(info.executable.isEmpty());
        applySelectedLaunchOption(info, {option("b", dir.filePath("gone.exe"))}, QString());
        QVERIFY(info.executable.isEmpty());
    }

    void usableExecutableMustExist()
    {
        QTemporaryDir dir;
        LaunchInfo info;
        QVERIFY(!hasUsableExecutable(info));
        info.executable = dir.filePath(QStringLiteral("gone.exe"));
        QVERIFY(!hasUsableExecutable(info));
        writeFile(info.executable);
        QVERIFY(hasUsableExecutable(info));
    }

    void steamStoreLaunchIsRecognised()
    {
        QVERIFY(launchesThroughSteamStore({"-a", "steam://rungameid/570"}));
        QVERIFY(launchesThroughSteamStore({"STEAM://RUNGAMEID/570"}));
        QVERIFY(!launchesThroughSteamStore({"-steam", "steam://open/games"}));
        QVERIFY(!launchesThroughSteamStore({}));
    }

    void fakeAppIdDefaultsToSpacewar()
    {
        QTemporaryDir dir;
        QCOMPARE(fakeSteamAppIdIn(dir.path()), QStringLiteral("480"));
    }

    void fakeAppIdIsReadFromEitherIni()
    {
        QTemporaryDir a;
        writeFile(a.filePath("OnlineFix.ini"), "[Main]\r\n  fakeappid=1234 \r\nRealAppId=5\n");
        QCOMPARE(fakeSteamAppIdIn(a.path()), QStringLiteral("1234"));

        // The key must be written as the fixes write it: no space before '='.
        QTemporaryDir spaced;
        writeFile(spaced.filePath("OnlineFix.ini"), "FakeAppId = 1234\n");
        QCOMPARE(fakeSteamAppIdIn(spaced.path()), QStringLiteral("480"));

        QTemporaryDir b;
        writeFile(b.filePath("SteamFix.ini"), "FakeAppId=999\n");
        QCOMPARE(fakeSteamAppIdIn(b.path()), QStringLiteral("999"));
    }

    void onlineFixIniWinsEvenWithoutAnId()
    {
        QTemporaryDir dir;
        writeFile(dir.filePath("OnlineFix.ini"), "RealAppId=5\n");
        writeFile(dir.filePath("SteamFix.ini"), "FakeAppId=999\n");
        QCOMPARE(fakeSteamAppIdIn(dir.path()), QStringLiteral("480"));
    }

    void steamFixLayerIsFoundByAnyOfItsFiles()
    {
        for (const char* name : {"SteamFix.ini", "SteamFix64.dll", "SteamFix32.dll"}) {
            QTemporaryDir dir;
            writeFile(dir.filePath(QString::fromLatin1(name)));
            QVERIFY2(isSteamFixLayer(dir.path(), {}), name);
        }
        QTemporaryDir plain;
        writeFile(plain.filePath("OnlineFix64.dll"));
        QVERIFY(!isSteamFixLayer(plain.path(), {}));
    }

    void vrArgumentsAreAddedOnce()
    {
        LaunchInfo info;
        info.arguments = {"-a"};
        QVERIFY(addVrArguments(info, {}, {"-vr", "-hmd"}));
        QCOMPARE(info.arguments, (QStringList{"-a", "-vr", "-hmd"}));
        QVERIFY(!addVrArguments(info, {}, {"-vr"}));
        QCOMPARE(info.arguments.size(), 3);
    }

    void vrArgumentsRespectWhatTheUserAlreadyPassed()
    {
        LaunchInfo info;
        QVERIFY(!addVrArguments(info, {"-VRMODE=openvr"}, {"-vr"}));
        QVERIFY(addVrArguments(info, {"/tmp/sprout-vr/logs"}, {"-vr"}));
        info.arguments = {"-VRMODE"};
        QVERIFY(!addVrArguments(info, {}, {"-vr"}));
        // The launch's own arguments must match whole.
        info.arguments = {"-vrish"};
        QVERIFY(addVrArguments(info, {}, {"-vr"}));
        LaunchInfo none;
        QVERIFY(!addVrArguments(none, {}, {}));
    }

    void environmentSummaryNamesWhatMatters()
    {
        ResolvedLaunch resolved;
        QCOMPARE(launchEnvironmentSummary(resolved), QStringList{});

        resolved.environment.insert(QStringLiteral("WINEDLLOVERRIDES"), QStringLiteral("winmm=n,b"));
        resolved.environment.insert(QStringLiteral("LD_PRELOAD"), QStringLiteral("x.so"));
        resolved.environment.insert(QStringLiteral("SteamAppId"), QStringLiteral("480"));
        QCOMPARE(launchEnvironmentSummary(resolved),
                 (QStringList{"WINEDLLOVERRIDES: winmm=n,b", "LD_PRELOAD: x.so",
                              "SteamAppId=480 SteamGameId=-"}));

        resolved.unsetSteamAppId = true;
        QCOMPARE(launchEnvironmentSummary(resolved).last(),
                 QStringLiteral("SteamAppId left unset for SteamFix"));
    }
};

QTEST_GUILESS_MAIN(LaunchPlanTests)
#include "launch_plan_tests.moc"
