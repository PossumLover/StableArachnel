#include "online_fix_overlay.h"

#include <QDir>
#include <QFile>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

#if defined(Q_OS_WIN)
#include "steam_shortcut_service.h"

QString arachnel::core::findSteamInstallPath()
{
    return {};
}
#endif

using namespace arachnel::core;

namespace {

bool putFile(const QString& path, const QByteArray& data = "fixture")
{
    QFile file(path);
    return QDir().mkpath(QFileInfo(path).absolutePath())
        && file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
}

QByteArray readFile(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly | QIODevice::Text) ? file.readAll() : QByteArray();
}

QByteArray peHeader(int bits)
{
    QByteArray header(0x46, '\0');
    header.replace(0, 2, "MZ");
    header[0x3c] = 0x40;
    header.replace(0x40, 4, QByteArray("PE\0\0", 4));
    header.replace(0x44, 2, bits == 32 ? QByteArray("\x4c\x01", 2) : QByteArray("\x64\x86", 2));
    return header;
}

LaunchInfo launchInfo(const QString& exe, const QString& workingDirectory)
{
    return {exe, workingDirectory, {QStringLiteral("-game")}, {QStringLiteral("--prefix")},
            QStringLiteral("WINMM=b"), {{QStringLiteral("LD_PRELOAD"), QStringLiteral("fixture.so")},
                                       {QStringLiteral("ARACHNEL_USE_STEAM_RUNTIME"), QStringLiteral("old")},
                                       {QStringLiteral("PROTON_ENABLE_WAYLAND"), QStringLiteral("0")}}};
}

void compareCommand(const LaunchInfo& actual, const LaunchInfo& original)
{
    QCOMPARE(actual.executable, original.executable);
    QCOMPARE(actual.workingDirectory, original.workingDirectory);
    QCOMPARE(actual.arguments, original.arguments);
    QCOMPARE(actual.argumentsPrefix, original.argumentsPrefix);
}

bool installKit()
{
    const QDir kit(steamFixKitDir());
    return putFile(kit.filePath("SteamFix64.dll"), "kit fix")
        && putFile(kit.filePath("winmm.dll"), "kit loader");
}

} // namespace

class OnlineFixOverlayTests : public QObject {
    Q_OBJECT

    QTemporaryDir appNameSeed;
    QString appData;

private slots:
    void initTestCase()
    {
        QVERIFY(appNameSeed.isValid());
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setApplicationName(QFileInfo(appNameSeed.path()).fileName());
        appData = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
        QVERIFY(appData.endsWith(QLatin1Char('/') + QCoreApplication::applicationName()));
        QVERIFY(!QDir(appData).exists());
    }

    void cleanup()
    {
        if (!appData.isEmpty())
            QVERIFY(QDir(appData).removeRecursively());
    }

    void scanCandidates_data()
    {
        QTest::addColumn<QString>("file");
        QTest::addColumn<bool>("found");
        QTest::newRow("root") << QString("EpicFix64.dll") << true;
        QTest::newRow("nested-file") << QString("Game/OnlineFix32.dll") << true;
        QTest::newRow("shipping-dir") << QString("Game/Binaries/Win64/EpicFix64.dll") << true;
        QTest::newRow("parked") << QString("Game/EpicFix64.dll.arachnel-off") << true;
        QTest::newRow("unrelated-parked") << QString("Game/unrelated.dll.arachnel-off") << false;
        QTest::newRow("skipped-segment") << QString("Game/eNgInE/Binaries/Win32/OnlineFix64.dll") << false;
        QTest::newRow("depth-limit") << QString("a/b/c/d/e/f/g/OnlineFix64.dll") << false;
        // Binaries/Win* is looked into even at the depth limit: Unreal games keep the
        // active layer there, however deep the project folder is.
        QTest::newRow("shipping-at-limit") << QString("a/b/c/d/e/Binaries/Win32/OnlineFix64.dll") << true;
        // These names count only at the root or in Binaries/Win*, where a layer loads from.
        QTest::newRow("nested-epic") << QString("Game/EpicFix64.dll") << false;
        QTest::newRow("nested-stub64") << QString("Game/StubDRM64.dll") << false;
    }

    void scanCandidates()
    {
        QFETCH(QString, file);
        QFETCH(bool, found);
        QTemporaryDir install;
        QVERIFY(install.isValid());
        const QString path = install.filePath(file);
        QVERIFY(putFile(path));
        const auto scan = scanFixLayout(install.path());
        QCOMPARE(scan.install.fixDirs, found ? QStringList{QFileInfo(path).absolutePath()} : QStringList{});
        QCOMPARE(detectOnlineFixOverlay(scan).present, found);
    }

    void inactiveLaunchIsUnchanged()
    {
        QTemporaryDir install;
        QVERIFY(install.isValid());
        QVERIFY(putFile(install.filePath("OnlineFix64.dll.arachnel-off")));
        const auto original = launchInfo(install.filePath("Game.exe"), install.path());
        auto info = original;
        applyOnlineFixLaunchInfo(install.path(), &info, QStringLiteral("123"));
        applyOnlineFixLaunchInfo(QString(), &info);
        applyOnlineFixLaunchInfo(install.path(), nullptr);
        compareCommand(info, original);
        QCOMPARE(info.environmentExtras, original.environmentExtras);
        QCOMPARE(info.wineDllOverrides, original.wineDllOverrides);
        QVERIFY(!QFile::exists(install.filePath("steam_appid.txt")));
        QVERIFY(!QDir(install.filePath("FreeTP")).exists());
    }

    void steamFixLaunchUsesOverrideForIdButNotArchitecture()
    {
        QTemporaryDir install;
        QVERIFY(install.isValid());
        const auto original = launchInfo(install.filePath("Launcher/Launcher.exe"), install.filePath("Work"));
        auto info = original;
        const QString gameExe = install.filePath("Game/Game.exe");
        QVERIFY(putFile(original.executable, peHeader(32)));
        QVERIFY(putFile(gameExe, peHeader(64)));
        for (const QString& dir : {install.path(), original.workingDirectory,
                                   QFileInfo(original.executable).absolutePath(), QFileInfo(gameExe).absolutePath()}) {
            QVERIFY(putFile(QDir(dir).filePath("SteamFix32.dll")));
            QVERIFY(putFile(QDir(dir).filePath("SteamFix64.dll")));
            QVERIFY(putFile(QDir(dir).filePath("winmm.txt"), "SteamFix64.dll\n"));
            QVERIFY(putFile(QDir(dir).filePath("SteamFix.ini"), "[Main]\nRealAppId=2\nFakeAppId=700\n"));
        }
        QVERIFY(putFile(install.filePath("Game/SteamFix.ini"), "[Main]\nRealAppId=3\nFakeAppId=701\n"));
        QVERIFY(putFile(install.filePath("dlllist.txt"), "Patch.dll\nWINMM.dll\nignored.txt\n"));
        QVERIFY(putFile(install.filePath("CustomThing.dll")));
        QVERIFY(putFile(install.filePath("Ordinary.dll")));
        QVERIFY(putFile(install.filePath("Work/SteamOverlay32.dll"), "new alias"));
        QVERIFY(putFile(install.filePath("Work/GameOverlayRenderer.dll"), "stale alias"));
        QVERIFY(putFile(QDir(appData).filePath("plugins/steamidra/online_fix_kit/cmd_stub.exe"), "stub"));

        applyOnlineFixLaunchInfo(scanFixLayout(install.path()), &info, QStringLiteral(" 123 "), gameExe);

        compareCommand(info, original);
        QCOMPARE(info.wineDllOverrides, QStringLiteral(
            "WINMM=b;d3d11=n;d3d10=n;d3d10core=n;dxgi=n;openvr_api_dxvk=n;d3d12=n;d3d12core=n;d3d9=n;d3d8=n;"
            "onlinefix64=n,b;onlinefix=n,b;steamoverlay64=n,b;steamoverlay32=n,b;"
            "dnet=n,b;steam_api64=n,b;steam_api=n,b;winhttp=n,b;steamfix64=n,b;steamfix32=n,b;epicfix64=n,b;"
            "patch=n,b;customthing=n,b"));
        auto expectedEnv = original.environmentExtras;
        expectedEnv.remove("ARACHNEL_USE_STEAM_RUNTIME");
#if defined(Q_OS_LINUX)
        expectedEnv.insert("SteamAppId", QString());
        expectedEnv.insert("SteamGameId", QStringLiteral("701"));
        expectedEnv.insert("SteamOverlayGameId", QStringLiteral("701"));
        expectedEnv.insert("ENABLE_VK_LAYER_VALVE_steam_overlay_1", QStringLiteral("1"));
        QVERIFY(info.environmentExtras.value("LD_PRELOAD").startsWith("fixture.so:"));
        expectedEnv.insert("LD_PRELOAD", info.environmentExtras.value("LD_PRELOAD"));
#endif
        QCOMPARE(info.environmentExtras, expectedEnv);
        for (const QString& subdir : {QStringLiteral("."), QStringLiteral("Work"), QStringLiteral("Launcher")}) {
            const QDir dir(install.filePath(subdir));
            QCOMPARE(readFile(dir.filePath("winmm.txt")), QByteArray("SteamFix32.dll\n"));
            QCOMPARE(readFile(dir.filePath("cmd.exe")), QByteArray("stub"));
            QVERIFY(QFile::exists(dir.filePath("FreeTP/UserData/AnonFolderSave.txt")));
            QSettings ini(dir.filePath("SteamFix.ini"), QSettings::IniFormat);
            // RealAppId always follows the launch's app ID, so a stale one is corrected too.
            QCOMPARE(ini.value("Main/RealAppId").toString(), QStringLiteral("123"));
        }
        QCOMPARE(readFile(install.filePath("Work/GameOverlayRenderer.dll")), QByteArray("new alias"));
        QCOMPARE(readFile(install.filePath("steam_appid.txt")), QByteArray("701\n"));
        QCOMPARE(readFile(install.filePath("Work/steam_appid.txt")), QByteArray("701\n"));
        QCOMPARE(readFile(install.filePath("Game/steam_appid.txt")), QByteArray("701\n"));
        QVERIFY(!QFile::exists(install.filePath("Launcher/steam_appid.txt")));
        // The override decides where the AppID goes, but the program started is the 32-bit
        // launcher, so winmm.txt and the promo files are set up for it. The game's own
        // folder keeps what it had.
        QCOMPARE(readFile(install.filePath("Game/winmm.txt")), QByteArray("SteamFix64.dll\n"));
        QVERIFY(!QDir(install.filePath("Game/FreeTP")).exists());
    }

    void workingDirectoryFallbackKeepsAppIdLocal()
    {
        QTemporaryDir install;
        QTemporaryDir external;
        QVERIFY(install.isValid());
        QVERIFY(external.isValid());
        auto original = launchInfo(install.filePath("Game.exe"), external.path());
        original.wineDllOverrides = QStringLiteral(" ");
        auto info = original;
        QVERIFY(putFile(external.filePath("OnlineFix64.dll")));
        QVERIFY(putFile(external.filePath("OnlineFix.ini"), "[Main]\n"));
        QVERIFY(putFile(external.filePath("SteamOverlay64.dll")));
        QVERIFY(putFile(external.filePath("GameOverlayRenderer64.dll")));
        QVERIFY(putFile(install.filePath("GameOverlayRenderer.dll")));
        QVERIFY(putFile(external.filePath("steam_appid.txt"), "111\n"));
        QVERIFY(putFile(original.executable, peHeader(64)));

        applyOnlineFixLaunchInfo(install.path(), &info, QStringLiteral("123"));

        compareCommand(info, original);
        QVERIFY(info.wineDllOverrides.startsWith("d3d11=n;"));
        auto expectedEnv = original.environmentExtras;
        // The runtime choice comes from the install scan, not from a working directory
        // outside the install.
        expectedEnv.remove("ARACHNEL_USE_STEAM_RUNTIME");
#if defined(Q_OS_LINUX)
        expectedEnv.insert("SteamAppId", QStringLiteral("480"));
        expectedEnv.insert("SteamGameId", QStringLiteral("480"));
        expectedEnv.insert("SteamOverlayGameId", QStringLiteral("480"));
        expectedEnv.insert("ENABLE_VK_LAYER_VALVE_steam_overlay_1", QStringLiteral("0"));
        expectedEnv.insert("LD_PRELOAD", QString());
#endif
        QCOMPARE(info.environmentExtras, expectedEnv);
        QCOMPARE(readFile(install.filePath("steam_appid.txt")), QByteArray("480\n"));
        QCOMPARE(readFile(external.filePath("steam_appid.txt")), QByteArray("111\n"));
        // A working directory outside the install that holds the active layer is still
        // set up for it (RealAppId, FreeTP, its overlay). Only steam_appid.txt stays
        // inside the install, where the game looks for it.
        QSettings ini(external.filePath("OnlineFix.ini"), QSettings::IniFormat);
        QCOMPARE(ini.value("Main/RealAppId").toString(), QStringLiteral("123"));
        QVERIFY(QFile::exists(external.filePath("FreeTP/UserData/AnonFolderSave.txt")));
        QVERIFY(!QFile::exists(external.filePath("GameOverlayRenderer64.dll")));
        QVERIFY(!QFile::exists(install.filePath("GameOverlayRenderer.dll")));
    }

#if defined(Q_OS_WIN)
    void ownOverlaySetsRuntimeFlag()
    {
        QTemporaryDir install;
        QVERIFY(install.isValid());
        QVERIFY(putFile(install.filePath("OnlineFix.dll")));
        QVERIFY(putFile(install.filePath("OnlineFix.ini"), "[Main]\nFakeAppId=777\n"));
        const auto original = launchInfo({}, {});
        auto info = original;
        applyOnlineFixLaunchInfo(install.path(), &info);
        compareCommand(info, original);
        auto expectedEnv = original.environmentExtras;
        // The runtime flag is a hint the launch resolver reads and never passes to the
        // game, so setting it on Windows changes nothing.
        expectedEnv.insert("ARACHNEL_USE_STEAM_RUNTIME", QStringLiteral("1"));
        QCOMPARE(info.environmentExtras, expectedEnv);
        QCOMPARE(readFile(install.filePath("steam_appid.txt")), QByteArray("777\n"));
    }
#endif

    void conversionPreflight_data()
    {
        QTest::addColumn<QString>("scenario");
        QTest::addColumn<QString>("expected");
        QTest::newRow("missing-install") << QString("missing") << QString("Install folder is missing");
        QTest::newRow("missing-kit") << QString("kit") << QString("No SteamFix kit in %1");
        QTest::newRow("32-bit") << QString("32") << QString("The SteamFix kit is 64-bit and this game is 32-bit");
        QTest::newRow("outside") << QString("outside") << QString("Fix directory outside install: %1");
        QTest::newRow("parked-steamfix") << QString("parked") << QString("No active Online Fix to convert");
        QTest::newRow("unknown-id") << QString("unknown") << QString("Unknown Steam app id for this game");
    }

    void conversionPreflight()
    {
        QFETCH(QString, scenario);
        QFETCH(QString, expected);
        QTemporaryDir install;
        QTemporaryDir external;
        QVERIFY(install.isValid());
        QVERIFY(external.isValid());
        const QString fix = install.filePath("OnlineFix64.dll");
        QVERIFY(putFile(fix));
        if (scenario != "kit")
            QVERIFY(installKit());
        else
            expected = expected.arg(steamFixKitDir());
        auto scan = scanFixLayout(install.path());
        QString exe;
        if (scenario == "missing")
            scan.install.path = install.filePath("missing");
        if (scenario == "32") {
            exe = install.filePath("Game.exe");
            QVERIFY(putFile(exe, peHeader(32)));
        }
        if (scenario == "outside") {
            exe = external.filePath("Game.exe");
            QVERIFY(putFile(external.filePath("OnlineFix.dll")));
            expected = expected.arg(external.path());
        }
        if (scenario == "parked")
            QVERIFY(putFile(install.filePath("SteamFix32.dll.arachnel-off")));

        QString summary = QStringLiteral("unchanged");
        QString error;
        QVERIFY(!convertOnlineFixToSteamFix("test", scan, exe, {}, &summary, &error));
        QCOMPARE(error, expected);
        QCOMPARE(summary, QStringLiteral("unchanged"));
        QCOMPARE(readFile(fix), QByteArray("fixture"));
        QVERIFY(!QFile::exists(install.filePath("SteamFix64.dll")));
        QVERIFY(!QDir(QDir(appData).filePath("backups")).exists());
    }

    void conversionMovesFilesAndRecordsUndo()
    {
        QTemporaryDir install;
        QVERIFY(install.isValid());
        QVERIFY(installKit());
        const QDir game(install.filePath("Game"));
        QVERIFY(putFile(game.filePath("OnlineFix.dll")));
        const QByteArray onlineIni("[Main]\nRealAppId=123\nFakeAppId=700\n");
        QVERIFY(putFile(game.filePath("OnlineFix.ini"), onlineIni));
        QVERIFY(putFile(game.filePath("dlllist.txt")));
        QVERIFY(putFile(game.filePath("winmm.dll"), "old loader"));
        QVERIFY(putFile(game.filePath("winmm.dll.arachnel-off"), "parked Unsteam loader"));
        QVERIFY(putFile(game.filePath("unsteam.dll.arachnel-off")));
        QVERIFY(putFile(game.filePath("SteamOverlay64.dll.arachnel-off")));
        QVERIFY(putFile(game.filePath("EpicFix64.dll")));
        const QDir other(install.filePath("Other"));
        QVERIFY(putFile(other.filePath("OnlineFix64.dll")));

        QString summary;
        QString error = QStringLiteral("unchanged");
        QVERIFY2(convertOnlineFixToSteamFix("test", scanFixLayout(install.path()), game.filePath("Game.exe"),
                                          {}, &summary, &error), qPrintable(error));
        QCOMPARE(error, QStringLiteral("unchanged"));
        const QDir backups(QDir(appData).filePath("backups"));
        const auto entries = backups.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        QCOMPARE(entries.size(), 1);
        const QDir backup(backups.filePath(entries.first()));
        QCOMPARE(summary, QStringLiteral("Switched to SteamFix in 2 folder(s). Backup: %1").arg(backup.path()));
        QCOMPARE(readFile(backup.filePath("Game/OnlineFix.ini")), onlineIni);
        QCOMPARE(readFile(backup.filePath("Game/winmm.dll")), QByteArray("old loader"));
        for (const QString name : {"Game/OnlineFix.dll", "Game/dlllist.txt",
                                   "Game/SteamOverlay64.dll.arachnel-off", "Other/OnlineFix64.dll"}) {
            QCOMPARE(readFile(backup.filePath(name)), QByteArray("fixture"));
            QVERIFY(!QFile::exists(install.filePath(name)));
        }
        QVERIFY(!QFile::exists(game.filePath("OnlineFix.ini")));
        QCOMPARE(readFile(game.filePath("winmm.dll.arachnel-off")), QByteArray("parked Unsteam loader"));
        QCOMPARE(readFile(game.filePath("EpicFix64.dll")), QByteArray("fixture"));
        for (const QDir& dir : {game, other}) {
            QCOMPARE(readFile(dir.filePath("SteamFix64.dll")), QByteArray("kit fix"));
            QCOMPARE(readFile(dir.filePath("winmm.dll")), QByteArray("kit loader"));
            QCOMPARE(readFile(dir.filePath("winmm.txt")), QByteArray("SteamFix64.dll\n"));
            QSettings ini(dir.filePath("SteamFix.ini"), QSettings::IniFormat);
            QCOMPARE(ini.value("Main/RealAppId").toString(), QStringLiteral("123"));
            QCOMPARE(ini.value("Main/FakeAppId").toString(), dir == game ? QStringLiteral("700") : QStringLiteral("480"));
        }
        const auto journal = QString::fromUtf8(readFile(backup.filePath("RESTORE.txt")));
        const auto move = backup.filePath("Game/winmm.dll") + "  ->  " + game.filePath("winmm.dll");
        const auto undo = QStringLiteral("If %1 still exists, delete %2")
                              .arg(backup.filePath("Game/winmm.dll"), game.filePath("winmm.dll"));
        QVERIFY(journal.indexOf(move) >= 0);
        QVERIFY(journal.indexOf(undo) > journal.indexOf(move));
    }

    void conversionRollsBackEarlierFolders()
    {
        QTemporaryDir install;
        QVERIFY(install.isValid());
        QVERIFY(installKit());
        const QDir first(install.filePath("First"));
        const QDir second(install.filePath("Second"));
        QVERIFY(putFile(first.filePath("OnlineFix64.dll"), "first fix"));
        QVERIFY(putFile(first.filePath("winmm.dll"), "first loader"));
        QVERIFY(putFile(second.filePath("OnlineFix64.dll"), "second fix"));
        QVERIFY(putFile(second.filePath("OnlineFix.ini"), "[Main]\n"));
        QVERIFY(second.mkdir("dlllist.txt"));
        auto scan = scanFixLayout(install.path());
        scan.install.fixDirs.removeAll(first.path()); // The executable directory is prepended.
        QString error;
        QVERIFY(!convertOnlineFixToSteamFix("test", scan, first.filePath("Game.exe"),
                                           QStringLiteral("123"), nullptr, &error));
        QCOMPARE(error, QStringLiteral("Could not back up %1").arg(second.filePath("dlllist.txt")));
        QCOMPARE(readFile(first.filePath("OnlineFix64.dll")), QByteArray("first fix"));
        QCOMPARE(readFile(first.filePath("winmm.dll")), QByteArray("first loader"));
        QCOMPARE(readFile(second.filePath("OnlineFix64.dll")), QByteArray("second fix"));
        QCOMPARE(readFile(second.filePath("OnlineFix.ini")), QByteArray("[Main]\n"));
        QVERIFY(QDir(second.filePath("dlllist.txt")).exists());
        for (const QString name : {"SteamFix64.dll", "SteamFix.ini", "winmm.txt"})
            QVERIFY(!first.exists(name));
        QVERIFY(QDir(QDir(appData).filePath("backups")).isEmpty());
    }
};

QTEST_GUILESS_MAIN(OnlineFixOverlayTests)
#include "online_fix_overlay_tests.moc"
