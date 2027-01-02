// Launching: VR detection, launch resolution, logs, game details and running-game tracking.
// Part of core_flow_tests (the class is declared in core_flow_tests.h).
#include "core_flow_tests.h"
#include "artitux_service.h"
#include "artitux_release.h"
#include <QProcess>
#include <QScopeGuard>
#include "steam_api_mode.h"
#include "uc_log_diagnostics.h"
#include "steam_registration.h"
#include "process_launcher.h"
#include "process_tracker.h"
#include "steam_startup.h"
#include <QSettings>
#include <limits>
#include "wivrn_recenter.h"

#if defined(Q_OS_LINUX)
void CoreFlowTests::floorOverride()
{
    wivrn::FloorOverride height;
    wivrn::Pose local{{0, 0, 0, 1}, {1, 1.6f, 2}};
    QVERIFY(!height.restore(local));
    const auto floor = height.apply(local);
    QVERIFY(floor);
    QCOMPARE(floor->position.y, 0.f);
    QVERIFY(!height.apply(*floor));
    auto reset = *floor;
    reset.position.z = -1;
    reset.orientation = {0, 0.6f, 0, 0.8f};
    const auto restored = height.restore(reset);
    QVERIFY(restored);
    QCOMPARE(restored->position.y, 1.6f);
    QCOMPARE(restored->position.z, -1.f);
    QCOMPARE(restored->orientation.y, 0.6f);
    QVERIFY(!height.restore(local));
    local.position.y = 1.7f;
    QVERIFY(height.apply(local));
    QCOMPARE(height.restore(reset)->position.y, 1.7f);
    local.position.y = std::numeric_limits<float>::quiet_NaN();
    QVERIFY(!height.apply(local));
}

void CoreFlowTests::roomAlignment()
{
    wivrn::RoomAlignment alignment;
    wivrn::Pose floor{{0, 0, 0, 1}, {0.6f, 0, -0.77f}};
    wivrn::Pose stage{{0, 0, 0, 1}, {0, 0.12f, 0}};
    QVERIFY(!alignment.update(floor, stage));
    floor.orientation.w = -1;
    QVERIFY(!alignment.update(floor, stage));
    floor.position.x += 0.2f;
    auto target = alignment.update(floor, stage);
    QVERIFY(target);
    QCOMPARE(target->position.x, floor.position.x);
    QCOMPARE(target->position.z, floor.position.z);
    QCOMPARE(target->position.y, stage.position.y);
    QVERIFY(!alignment.update(floor, stage));
    floor.orientation = {0, 0.6f, 0, 0.8f};
    target = alignment.update(floor, stage);
    QVERIFY(target);
    QCOMPARE(target->orientation.y, 0.6f);
    floor.orientation.x = 0.3f;
    QVERIFY(!alignment.update(floor, stage));
    floor.orientation.x = 0;
    floor.position.x = 1;
    QVERIFY(!alignment.update(floor, stage));
    floor.position.z = std::numeric_limits<float>::quiet_NaN();
    QVERIFY(!alignment.update(floor, stage));
}
#endif

void CoreFlowTests::externalVrRuntime()
{
    QTemporaryDir config;
    QVERIFY(config.isValid());
    QProcessEnvironment env;
    QVERIFY(!usesExternalVrRuntime(env, config.path()));
    env.insert("XR_RUNTIME_JSON", "/usr/share/openxr/1/openxr_wivrn.json");
    QVERIFY(usesExternalVrRuntime(env, config.path()));
    QVERIFY(shouldRecenterWiVRn(env, config.path()));
    env.insert("SPROUT_WIVRN_RECENTER", "0");
    QVERIFY(!shouldRecenterWiVRn(env, config.path()));
    env.remove("SPROUT_WIVRN_RECENTER");
    env.insert("XR_RUNTIME_JSON", "/steam/SteamVR/steamxr_linux64.json");
    QVERIFY(!usesExternalVrRuntime(env, config.path()));
    QVERIFY(!shouldRecenterWiVRn(env, config.path()));
    env.insert("VR_OVERRIDE", "/opt/xrizer");
    QVERIFY(usesExternalVrRuntime(env, config.path()));
#if defined(Q_OS_LINUX)
    env.clear();
    QVERIFY(QDir(config.path()).mkpath("openxr/1"));
    QFile manifest(config.filePath("openxr_wivrn.json"));
    QVERIFY(manifest.open(QIODevice::WriteOnly));
    manifest.close();
    QVERIFY(!usesExternalVrRuntime(env, config.path()));
    QVERIFY(manifest.link(config.filePath("openxr/1/active_runtime.json")));
    QVERIFY(usesExternalVrRuntime(env, config.path()));
    QVERIFY(shouldRecenterWiVRn(env, config.path()));
    env.insert("SPROUT_WIVRN_RECENTER", "0");
    QVERIFY(!shouldRecenterWiVRn(env, config.path()));
    QVERIFY(usesExternalVrRuntime(env, config.path()));
    QVERIFY(manifest.remove());
    QVERIFY(!usesExternalVrRuntime(env, config.path()));
#endif
}

void CoreFlowTests::detectVrGameMetadata()
{
    const auto detect = [](const QString& genres, const QString& title,
                           const QVector<GameLaunchOption>& options, const QString& exe = {},
                           const QString& selected = {}, const QStringList& args = {}) {
        return detectVrGame({}, exe, genres, title, options, selected, args);
    };
    QCOMPARE(detect({}, "Game VR", {}).vrMode, VrMode::NotVr);
    const auto explicitLaunch = detect({}, {}, {}, {}, {}, {" /VRMODE=foo "});
    // Asking for VR at launch gives the game a VR mode and a runtime.
    QCOMPARE(explicitLaunch.vrMode, VrMode::VrOptional);
    QCOMPARE(explicitLaunch.runtime, VrRuntimeKind::OpenVR);
    QVERIFY(explicitLaunch.isCurrentLaunchVr);
    QCOMPARE(explicitLaunch.suggestedArgs, QStringList{"-vr"});
    // A lowercase "vr" ending is part of a word, not a VR build.
    const auto dvr = detect({}, {}, {}, "Dvr.exe");
    QVERIFY(!dvr.isCurrentLaunchVr);
    QCOMPARE(dvr.vrMode, VrMode::NotVr);
    const auto vrBuild = detect({}, {}, {}, "GameVR.exe");
    QVERIFY(vrBuild.isCurrentLaunchVr);
    QCOMPARE(vrBuild.vrMode, VrMode::VrOptional);
    QVERIFY(detect({}, {}, {}, "Game_vr.exe").isCurrentLaunchVr);

    GameLaunchOption desktop;
    desktop.id = "desktop";
    GameLaunchOption vr = desktop;
    vr.id = "vr";
    vr.executable = "game_vr.exe";
    QCOMPARE(detect({}, {}, {desktop, vr}).vrMode, VrMode::VrOptional);
    const auto only = detect("VR-only", {}, {desktop, vr}, "game.exe", "vr");
    QCOMPARE(only.vrMode, VrMode::VrOnly);
    QVERIFY(!only.isCurrentLaunchVr);
    QVERIFY(detect("VR-only", {}, {desktop, vr}, "game.exe", "missing").isCurrentLaunchVr);
    QVERIFY(detect("VR-only", {}, {}, "game.exe").isCurrentLaunchVr);
    QVERIFY(detect("Virtual Reality", {}, {}).isCurrentLaunchVr);
    QCOMPARE(detect("VR supported", {}, {}).vrMode, VrMode::VrOptional);
    vr.type = "VR";
    vr.executable = "Maestro.exe";
    QVERIFY(detect({}, "Maestro", {vr}, vr.executable).isCurrentLaunchVr);
    QVERIFY(detect({}, {}, {desktop, vr}, "game.exe", "vr").isCurrentLaunchVr);
}

void CoreFlowTests::detectVrGameFiles_data()
{
    QTest::addColumn<QStringList>("files");
    QTest::addColumn<VrMode>("mode");
    QTest::addColumn<VrRuntimeKind>("runtime");
    QTest::addColumn<QString>("library");
    QTest::addColumn<bool>("hasLibraries");
    QTest::addColumn<QStringList>("args");
    // Every row launches with -vr, so even a game with no VR files gets a VR mode;
    // what this row checks is that neither file is picked up.
    QTest::newRow("ignored paths") << QStringList{"Saved/GameVR.exe", "a/b/c/d/e/f/g/openxr.dll"}
        << VrMode::VrOptional << VrRuntimeKind::OpenVR << QString() << false << QStringList{"-vr"};
    QTest::newRow("both executables") << QStringList{"Game.exe", "GameVR.exe"}
        << VrMode::VrOptional << VrRuntimeKind::OpenVR << QString() << false << QStringList{"-vr"};
    QTest::newRow("unadvertised OpenVR") << QStringList{"openvr_api.dll"}
        << VrMode::VrOptional << VrRuntimeKind::OpenVR << QString("openvr_api.dll") << true << QStringList{"-vr"};
    QTest::newRow("OpenXR wins over OpenVR") << QStringList{"openvr_api.dll", "OpenXR_Loader.dll"}
        << VrMode::VrOptional << VrRuntimeKind::OpenXR << QString("OpenXR_Loader.dll") << true << QStringList{"-vr"};
    QTest::newRow("Oculus directory") << QStringList{"OculusVR/placeholder"}
        << VrMode::VrOptional << VrRuntimeKind::Oculus << QString() << true << QStringList{"-vr"};
    QTest::newRow("Unity subsystem") << QStringList{"UnityEngine.XRModule.dll"}
        << VrMode::VrOptional << VrRuntimeKind::OpenVR << QString() << true << QStringList{"-vrmode", "openvr"};
    QTest::newRow("Unreal wins suggested args") << QStringList{"Engine/Binaries/placeholder", "Game_Data/placeholder", "GameVR.exe"}
        << VrMode::VrOnly << VrRuntimeKind::OpenVR << QString() << false << QStringList{"-vr"};
}

void CoreFlowTests::detectVrGameFiles()
{
    QFETCH(QStringList, files);
    QFETCH(VrMode, mode);
    QFETCH(VrRuntimeKind, runtime);
    QFETCH(QString, library);
    QFETCH(bool, hasLibraries);
    QFETCH(QStringList, args);
    QTemporaryDir install;
    QVERIFY(install.isValid());
    const QDir root(install.path());
    for (const QString& name : files) {
        QFile file(root.filePath(name));
        QVERIFY(QDir().mkpath(QFileInfo(file).absolutePath()));
        QVERIFY(file.open(QIODevice::WriteOnly));
    }
    const auto detection = detectVrGame(install.path(), {}, {}, {}, {}, {}, {"-vr"});
    QCOMPARE(detection.vrMode, mode);
    QCOMPARE(detection.runtime, runtime);
    QCOMPARE(detection.detectedLibrary, library);
    QCOMPARE(detection.hasVrLibraries, hasLibraries);
    QCOMPARE(detection.suggestedArgs, args);
}

#ifdef Q_OS_WIN
void CoreFlowTests::detachedLaunchUsesChildEnvironment()
{
    QTemporaryDir files;
    QVERIFY(files.isValid());
    const auto parentId = qgetenv("SteamAppId");
    ResolvedLaunch launch;
    launch.program = QDir(qEnvironmentVariable("SystemRoot")).filePath("System32/cmd.exe");
    launch.workingDirectory = files.path();
    launch.arguments = {"/d", "/c", "echo", "%SteamAppId%-%SteamGameId%", ">ids.txt"};
    launch.requireChildEnvironment = true;
    launch.environment = QProcessEnvironment::systemEnvironment();
    launch.environment.insert("SteamAppId", "892970");
    launch.environment.insert("SteamGameId", "480");
    qint64 pid = 0;
    QString error;
    QVERIFY2(ProcessLauncher::launch(launch, &error, &pid), qPrintable(error));
    QVERIFY(pid > 0);
    QTRY_VERIFY(!ProcessTracker::isProcessRunning(pid));
    ProcessTracker::release(pid);
    QFile result(files.filePath("ids.txt"));
    QVERIFY(result.open(QIODevice::ReadOnly));
    QCOMPARE(result.readAll().trimmed(), "892970-480");
    QCOMPARE(qgetenv("SteamAppId"), parentId);
}
#endif

void CoreFlowTests::resolveNativeLaunch()
{
    QTemporaryDir files;
    QVERIFY(files.isValid());
    SettingsStore settings;
    LibraryGame game;
    LaunchInfo info;
    info.environmentExtras.insert("SteamAppId", QString());
    const auto empty = resolveLaunch(info, game, settings);
    QVERIFY(empty.program.isEmpty());
    QVERIFY(!empty.unsetSteamAppId);

    info.executable = files.filePath("plugin-game");
    info.workingDirectory = files.filePath("plugin-data");
    info.argumentsPrefix = {"prefix"};
    info.arguments = {"plugin"};
    info.environmentExtras.insert("LD_PRELOAD", "::plugin.so ");
    info.environmentExtras.insert("LD_LIBRARY_PATH", "plugin/lib");
    info.environmentExtras.insert("ARACHNEL_USE_STEAM_RUNTIME", "legacy");
    info.environmentExtras.insert("WINEDLLOVERRIDES", "plugin=n");
    info.wineDllOverrides = "wine=n";
    game.executableOverride = files.filePath("unins000.exe");
    const auto plugin = resolveLaunch(info, game, settings);
    // The plugin's executable is taken as given, existing or not: starting it reports any failure.
    QVERIFY(!QFileInfo::exists(info.executable));
    QCOMPARE(plugin.program, info.executable);
    QCOMPARE(plugin.workingDirectory, info.workingDirectory);

    settings.setGlobalLaunchArgs(
        "SteamAppId=100 LD_PRELOAD=global.so WINEDLLOVERRIDES=global=n "
        "SPROUT_TEST_VAR=global /global-wrapper %command% global");
    game.executableOverride = QStringLiteral(" %1 ").arg(files.filePath("bin/override-game"));
    game.launchArgs = "SteamAppId=200 LD_PRELOAD=game.so SPROUT_TEST_VAR=game "
                      "/game-wrapper --flag %command% \"game arg\"";
    const auto resolved = resolveLaunch(info, game, settings);
    QVERIFY(!resolved.viaProton);
    QCOMPARE(resolved.program, QStringLiteral("/game-wrapper"));
    QCOMPARE(resolved.workingDirectory, files.filePath("bin"));
    QCOMPARE(resolved.arguments, (QStringList{"--flag", game.executableOverride.trimmed(),
                                              "prefix", "plugin", "global", "game arg"}));
    QCOMPARE(resolved.environment.value("SPROUT_TEST_VAR"), QStringLiteral("game"));
    QCOMPARE(resolved.environment.value("LD_PRELOAD"), QStringLiteral("plugin.so:global.so:game.so"));
    QCOMPARE(resolved.environment.value("LD_LIBRARY_PATH"), QStringLiteral("plugin/lib"));
#ifdef Q_OS_LINUX
    QCOMPARE(resolved.environment.value("WINEDLLOVERRIDES"), QStringLiteral("plugin=n;wine=n;global=n"));
#else
    QCOMPARE(resolved.environment.value("WINEDLLOVERRIDES"), QStringLiteral("plugin=n;global=n"));
#endif
    QVERIFY(!resolved.environment.contains("ARACHNEL_USE_STEAM_RUNTIME"));
    QVERIFY(resolved.unsetSteamAppId);
    QVERIFY(!resolved.environment.contains("SteamAppId"));
}

void CoreFlowTests::resolveProtonLaunch()
{
#ifndef Q_OS_LINUX
    QSKIP("Proton resolution is Linux-only");
#else
    ProtonManager manager;
    const QString installDir = manager.protonInstallRoot() + QStringLiteral("/flow-test-proton");
    QVERIFY(QDir().mkpath(installDir));
    QFile proton(installDir + QStringLiteral("/proton"));
    QVERIFY(proton.open(QIODevice::WriteOnly));
    proton.close();
    SettingsStore settings;
    LibraryGame game;
    game.id = "flow-test-game";
    game.protonId = manager.idForInstallDir(installDir);
    QVERIFY(!game.protonId.isEmpty());
    LaunchInfo info;
    info.executable = installDir + QStringLiteral("/Game.exe");
    info.argumentsPrefix = {"prefix"};
    info.arguments = {"plugin"};
    info.wineDllOverrides = "wine=n";
    info.environmentExtras.insert("WINEDLLOVERRIDES", "plugin=n");
    info.environmentExtras.insert("LD_PRELOAD", "::overlay.so");
    info.environmentExtras.insert("LD_LIBRARY_PATH", "ignore-me");
    game.launchArgs = "WINEDLLOVERRIDES=game=n %command% game";

    const auto resolved = resolveLaunch(info, game, settings, &manager);
    QVERIFY(resolved.viaProton);
    QCOMPARE(resolved.program, proton.fileName());
    QCOMPARE(resolved.workingDirectory, installDir);
    QCOMPARE(resolved.arguments, (QStringList{"prefix", "waitforexitandrun", info.executable,
                                              "plugin", "game"}));
    QCOMPARE(resolved.environment.value("LD_PRELOAD"), QStringLiteral("overlay.so"));
    QVERIFY(!resolved.environment.contains("LD_LIBRARY_PATH"));
    // Plugin extras, the launch's overrides, then the user's, as on native Linux.
    QCOMPARE(resolved.environment.value("WINEDLLOVERRIDES"), QStringLiteral("plugin=n;wine=n;game=n"));
    QCOMPARE(resolved.environment.value("WINEDEBUG"), QStringLiteral("-all,+msgbox"));

    game.launchArgs = "/usr/bin/mangohud %command% game";
    const auto wrapped = resolveLaunch(info, game, settings, &manager);
    QVERIFY(wrapped.viaProton);
    QCOMPARE(wrapped.program, QStringLiteral("/usr/bin/mangohud"));
    QCOMPARE(wrapped.arguments, QStringList{proton.fileName()} + resolved.arguments);
    QCOMPARE(wrapped.protonProgram, proton.fileName());
#endif
}

void CoreFlowTests::resolveProtonArtituxLaunch()
{
#ifndef Q_OS_LINUX
    QSKIP("Proton resolution is Linux-only");
#else
    ProtonManager manager;
    const QString installDir = manager.protonInstallRoot() + QStringLiteral("/artitux-test-proton");
    QVERIFY(QDir().mkpath(installDir));
    QFile proton(installDir + QStringLiteral("/proton"));
    QVERIFY(proton.open(QIODevice::WriteOnly));
    proton.close();

    QTemporaryDir wrapperDir;
    QVERIFY(wrapperDir.isValid());
    const QString wrapper = wrapperDir.filePath(QStringLiteral("artitux"));
    QFile wrapperFile(wrapper);
    QVERIFY(wrapperFile.open(QIODevice::WriteOnly));
    QVERIFY(wrapperFile.write("#!/bin/sh\nexit 0\n") > 0);
    wrapperFile.close();
    QVERIFY(QFile::setPermissions(wrapper, QFileDevice::ReadOwner | QFileDevice::WriteOwner
                                               | QFileDevice::ExeOwner));

    SettingsStore settings;
    LibraryGame game;
    game.id = "artitux-test-game";
    game.protonId = manager.idForInstallDir(installDir);
    QVERIFY(!game.protonId.isEmpty());
    game.launchArgs = "/usr/bin/mangohud %command% game";

    LaunchInfo info;
    info.executable = installDir + QStringLiteral("/Game.exe");
    info.argumentsPrefix = {"prefix"};
    info.arguments = {"plugin"};
    info.environmentExtras.insert(QStringLiteral("LD_PRELOAD"), QStringLiteral("::overlay.so"));

    settings.setArtituxEnabled(true);
    // Global default wraps only games the catalog marks with DRM.
    const auto unflagged = resolveLaunch(info, game, settings, &manager, wrapper);
    QVERIFY(unflagged.viaProton);
    QVERIFY(!unflagged.artituxApplied);
    QVERIFY(unflagged.artituxError.isEmpty());
    QCOMPARE(unflagged.program, QStringLiteral("/usr/bin/mangohud"));

    game.drmFlagged = true;
    const auto resolved = resolveLaunch(info, game, settings, &manager, wrapper);
    QVERIFY(resolved.viaProton);
    QVERIFY(resolved.artituxApplied);
    QVERIFY(resolved.artituxError.isEmpty());
    QCOMPARE(resolved.program, wrapper);
    QCOMPARE(resolved.arguments,
             (QStringList{"/usr/bin/mangohud", proton.fileName(), QStringLiteral("prefix"),
                          QStringLiteral("waitforexitandrun"), info.executable,
                          QStringLiteral("plugin"), QStringLiteral("game")}));
    QCOMPARE(resolved.environment.value(QStringLiteral("LD_PRELOAD")), QStringLiteral("overlay.so"));

    // The per-game choice wins over the global default in both directions.
    game.artituxMode = QStringLiteral("off");
    const auto off = resolveLaunch(info, game, settings, &manager, wrapper);
    QVERIFY(!off.artituxApplied);
    QVERIFY(off.artituxError.isEmpty());
    QCOMPARE(off.program, QStringLiteral("/usr/bin/mangohud"));
    QCOMPARE(off.arguments.first(), proton.fileName());

    settings.setArtituxEnabled(false);
    game.artituxMode = QStringLiteral("on");
    game.drmFlagged = false;
    const auto on = resolveLaunch(info, game, settings, &manager, wrapper);
    QVERIFY(on.artituxApplied);
    QCOMPARE(on.program, wrapper);

    const auto missing = resolveLaunch(info, game, settings, &manager, {});
    QVERIFY(!missing.artituxApplied);
    QVERIFY(!missing.artituxError.isEmpty());
    QCOMPARE(missing.program, QStringLiteral("/usr/bin/mangohud"));

    // Native Linux games are not wrapped.
    game.launchArgs.clear();
    LaunchInfo nativeInfo;
    nativeInfo.executable = installDir + QStringLiteral("/native-game");
    const auto native = resolveLaunch(nativeInfo, game, settings, &manager, wrapper);
    QVERIFY(!native.viaProton);
    QVERIFY(!native.artituxApplied);
    QVERIFY(native.artituxError.isEmpty());
    QCOMPARE(native.program, nativeInfo.executable);
#endif
}

void CoreFlowTests::artituxCheckParsing()
{
    const QString sample = QStringLiteral(
        "artitux 1.1.10\n"
        "  library      ok    /home/u/.local/share/artitux/Artitux.so\n"
        "  UMIP         FAIL  enabled (see \"Requirements\" in the README)\n"
        "  CPUID        ok    CPUID faulting is supported\n"
        "  XCR0         info  not 0x7; VBS 2.0 needs clearcpuid=avx512f (see docs/vbs-2.0.md)\n"
        "  FSGSBASE     ok    enabled for user space\n"
        "  CPUs         info  16 available\n"
        "artitux: extra line ignored\n");
    QString version;
    const auto checks = parseArtituxChecks(sample, &version);
    QCOMPARE(version, QStringLiteral("1.1.10"));
    QCOMPARE(checks.size(), 6);
    QCOMPARE(checks.at(0).name, QStringLiteral("library"));
    QCOMPARE(checks.at(0).status, QStringLiteral("ok"));
    QVERIFY(checks.at(0).detail.endsWith(QStringLiteral("Artitux.so")));
    QCOMPARE(checks.at(1).name, QStringLiteral("UMIP"));
    QCOMPARE(checks.at(1).status, QStringLiteral("FAIL"));
    QVERIFY(checks.at(1).detail.contains(QStringLiteral("enabled")));
    QCOMPARE(checks.at(3).name, QStringLiteral("XCR0"));
    QCOMPARE(checks.at(3).status, QStringLiteral("info"));
    QVERIFY(checks.at(3).detail.contains(QStringLiteral("VBS 2.0")));

    const QVariantList variant = artituxChecksToVariantList(checks);
    QCOMPARE(variant.size(), 6);
    QCOMPARE(variant.at(0).toMap().value(QStringLiteral("name")).toString(),
             QStringLiteral("library"));
    QCOMPARE(variant.at(1).toMap().value(QStringLiteral("status")).toString(),
             QStringLiteral("FAIL"));
}

void CoreFlowTests::artituxCheckLifecycle()
{
    ArtituxService service;
    QVERIFY(!service.requested({}, true, false));
    QVERIFY(!service.requested({}, false, true));
    QVERIFY(service.requested({}, true, true));
    QVERIFY(service.requested(QStringLiteral("ON"), false, false));
    QVERIFY(!service.requested(QStringLiteral("off"), true, true));
#ifdef Q_OS_LINUX
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const auto path = dir.filePath(QStringLiteral("check"));
    const auto old = qgetenv("SPROUT_ARTITUX_WRAPPER");
    const auto restore = qScopeGuard([old] {
        if (old.isNull())
            qunsetenv("SPROUT_ARTITUX_WRAPPER");
        else
            qputenv("SPROUT_ARTITUX_WRAPPER", old);
    });
    qputenv("SPROUT_ARTITUX_WRAPPER", path.toUtf8());
    const auto check = [&](const QByteArray& output) {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QVERIFY(file.write("#!/bin/sh\n" + output) > 0);
        QVERIFY(file.setPermissions(QFileDevice::ReadOwner | QFileDevice::ExeOwner
                                    | QFileDevice::WriteOwner));
        file.close();
        const auto previous = service.report();
        service.refresh();
        QCOMPARE(service.report(), previous);
        QTRY_VERIFY_WITH_TIMEOUT(!service.busy(), 5000);
        QVERIFY(service.checked());
    };
    check("echo 'artitux 1.0'\necho '  library ok present'\n");
    QVERIFY(service.ready());
    QVERIFY(!service.version().isEmpty());
    QVERIFY(shouldUseProton(QStringLiteral("game.EXE")));
    QVERIFY(!shouldUseProton(QStringLiteral("native-game")));
    const QString previousReport = service.report();
    // A child that outlives cancellation would create the second marker.
    QFile slow(path);
    QVERIFY(slow.open(QIODevice::WriteOnly | QIODevice::Truncate));
    QVERIFY(slow.write("#!/bin/sh\ncd \"$(dirname \"$0\")\"\n"
                       "(touch started; sleep 0.5; touch leaked) &\nwait\n") > 0);
    slow.close();
    service.refresh();
    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(dir.filePath("started")), 3000);
    service.cancel();
    QTRY_VERIFY_WITH_TIMEOUT(!service.busy(), 3000);
    QTest::qWait(600);
    QVERIFY(!QFileInfo::exists(dir.filePath("leaked")));
    QCOMPARE(service.report(), previousReport);
    QVERIFY(service.ready());
    check("echo 'artitux 1.0'\necho '  library ok present'\n");
    const QString success = service.statusText();
    check("echo '  library ok present'\nexit 2\n");
    QVERIFY(!service.ready());
    QVERIFY(service.version().isEmpty());
    QVERIFY(service.statusText() != success);
    QVERIFY(!service.errorText().isEmpty());
    check("echo '  library FAIL missing'\nexit 1\n");
    QVERIFY(!service.ready());
    QVERIFY(service.errorText().isEmpty());
    check("echo 'unrecognized output'\n");
    QVERIFY(!service.ready());
    QVERIFY(!service.errorText().isEmpty());
#endif
}

void CoreFlowTests::artituxReleaseVerification()
{
    QVERIFY(artitux::pinnedInstaller("manifest=$(curl -fsSL \"$asset_url.manifest\")").isEmpty());
    const auto& removal = artitux::removalMakefiles[0];
    QVERIFY(!removal.matches(QByteArray(removal.size, 'x')));
    QVERIFY(!removal.matches(QByteArray(removal.size + 1, 'x')));
#ifdef Q_OS_LINUX
    // Exercise just the verifier as an ordinary process. No pkexec or make.
    for (bool install : {false, true}) {
        const auto files = install ? artitux::moduleFiles : QVector<artitux::Source>{removal};
        const QString script = artitux::moduleStagingScript(files);
        QProcess process;
        process.start(QStringLiteral("/bin/bash"), {QStringLiteral("-c"), script});
        QVERIFY(process.waitForStarted());
        process.write(QByteArray("untrusted").toBase64() + '\n');
        process.closeWriteChannel();
        QVERIFY(process.waitForFinished(5000));
        QCOMPARE(process.exitStatus(), QProcess::NormalExit);
        QVERIFY(process.exitCode() != 0);
        QVERIFY(process.readAllStandardOutput().contains(install ? "artitux_kmod.h" : "Makefile"));
    }
#endif
}

void CoreFlowTests::artituxGameModePersistence()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("library.json"));
    {
        LibraryStore store(path);
        LibraryGame game;
        game.id = "artitux-persist";
        game.title = "Artitux Persist";
        game.installPath = dir.path();
        game.artituxMode = QStringLiteral("on");
        game.drmFlagged = true;
        QVERIFY(!game.forceVrFloor);
        game.forceVrFloor = true;
        store.upsertGame(game);
        store.flush();
    }
    LibraryStore loaded(path);
    loaded.load();
    const LibraryGame* game = loaded.gameById(QStringLiteral("artitux-persist"));
    QVERIFY(game);
    QCOMPARE(game->artituxMode, QStringLiteral("on"));
    QVERIFY(game->drmFlagged);
    QVERIFY(game->forceVrFloor);
    LibraryModel model;
    model.setGames(loaded.games());
    const QVariantMap info = model.gameInfo(QStringLiteral("artitux-persist"));
    QCOMPARE(info.value(QStringLiteral("artituxMode")).toString(), QStringLiteral("on"));
    QCOMPARE(info.value(QStringLiteral("drmFlagged")).toBool(), true);
    QVERIFY(info.value(QStringLiteral("forceVrFloor")).toBool());

    SettingsStore settings;
    QSignalSpy enabledSpy(&settings, &SettingsStore::artituxEnabledChanged);
    settings.setArtituxEnabled(true);
    QVERIFY(settings.artituxEnabled());
    QCOMPARE(enabledSpy.size(), 1);
    settings.save();
    SettingsStore reloaded;
    reloaded.load();
    QVERIFY(reloaded.artituxEnabled());
    settings.setArtituxEnabled(false);
    QVERIFY(!settings.artituxEnabled());
}

static bool liveArtituxEnabled(const char* name)
{
    return qgetenv(name) == "1";
}

void CoreFlowTests::artituxLiveInstallCheck()
{
#ifndef Q_OS_LINUX
    QSKIP("Artitux installation is Linux-only");
#endif
    if (!liveArtituxEnabled("SPROUT_ARTITUX_LIVE_TEST"))
        QSKIP("Set SPROUT_ARTITUX_LIVE_TEST=1 on Linux to run the live Artitux install/check");
    QVERIFY2(qgetenv("SPROUT_ARTITUX_WRAPPER").isEmpty(), "Unset the wrapper override before live testing");
    ArtituxService service;
    QSignalSpy completed(&service, &ArtituxService::operationSucceeded);
    service.installOrUpdate();
    QTRY_VERIFY_WITH_TIMEOUT(!service.busy(), 300000);
    qInfo().noquote() << "Artitux install:" << service.statusText() << service.errorText();
    QVERIFY2(service.available(), qPrintable(service.errorText().isEmpty() ? service.statusText()
                                                                        : service.errorText()));
    QCOMPARE(completed.size(), 1);
    QCOMPARE(completed.takeFirst().first().toString(), QStringLiteral("install"));
    QCOMPARE(service.wrapperPath(), QDir::home().filePath(QStringLiteral(".local/bin/artitux")));
    qInfo().noquote() << "Artitux wrapper:" << service.wrapperPath();
    qInfo().noquote() << "Artitux version:" << service.version();
    qInfo().noquote() << "Artitux kernel module:" << service.kernelModuleState();
    qInfo().noquote() << "Artitux status:" << service.statusText();
    qInfo().noquote() << "Artitux error:" << service.errorText();
    qInfo().noquote() << "Artitux report:\n" << service.report();
    QVERIFY(service.checked());
    QVERIFY(!service.checks().isEmpty());
    QCOMPARE(service.version(), QStringLiteral("v") + service.targetVersion());
    QVERIFY2(service.errorText().isEmpty(), qPrintable(service.errorText()));
    if (liveArtituxEnabled("SPROUT_ARTITUX_LIVE_SYSROOT")
        && service.sysrootRecommended()) {
        service.generateSysroot();
        QTRY_VERIFY_WITH_TIMEOUT(!service.busy(), 1900000);
        qInfo().noquote() << "Sysroot result:" << service.statusText() << service.errorText();
        QVERIFY2(service.errorText().isEmpty(),
                 qPrintable(service.errorText().isEmpty() ? service.statusText()
                                                         : service.errorText()));
        QCOMPARE(completed.size(), 1);
        QCOMPARE(completed.takeFirst().first().toString(), QStringLiteral("sysroot"));
        qInfo().noquote() << "Artitux status after sysroot:" << service.statusText();
        qInfo().noquote() << "Artitux report after sysroot:\n" << service.report();
        QVERIFY(service.checked());
        QVERIFY(!service.sysrootRecommended());
    }
}

void CoreFlowTests::artituxLiveKernelModule()
{
#ifndef Q_OS_LINUX
    QSKIP("The Artitux kernel module is Linux-only");
#else
    if (!liveArtituxEnabled("SPROUT_ARTITUX_LIVE_KMOD"))
        QSKIP("Set SPROUT_ARTITUX_LIVE_KMOD=1 to run the live kernel module install/remove");
    ArtituxService service;
    service.refresh();
    QTRY_VERIFY_WITH_TIMEOUT(!service.busy(), 60000);
    QSignalSpy completed(&service, &ArtituxService::operationSucceeded);
    qInfo().noquote() << "Initial kernel module state:" << service.kernelModuleState();
    if (service.kernelModuleState() == QStringLiteral("missing")) {
        service.installKernelModule();
        QTRY_VERIFY_WITH_TIMEOUT(!service.busy(), 1100000);
        qInfo().noquote() << "Install result:" << service.statusText() << service.errorText();
        QCOMPARE(completed.size(), 1);
        QCOMPARE(completed.takeFirst().first().toString(), QStringLiteral("kmod-install"));
        QVERIFY2(service.kernelModuleState() != QStringLiteral("missing"),
                 qPrintable(service.errorText().isEmpty() ? service.statusText()
                                                         : service.errorText()));
    } else if (!liveArtituxEnabled("SPROUT_ARTITUX_LIVE_KMOD_REMOVE")) {
        QSKIP("Module already installed, no install or removal requested");
    }
    if (liveArtituxEnabled("SPROUT_ARTITUX_LIVE_KMOD_REMOVE")) {
        service.removeKernelModule();
        QTRY_VERIFY_WITH_TIMEOUT(!service.busy(), 1100000);
        qInfo().noquote() << "Remove result:" << service.statusText() << service.errorText();
        QCOMPARE(completed.size(), 1);
        QCOMPARE(completed.takeFirst().first().toString(), QStringLiteral("kmod-remove"));
        QCOMPARE(service.kernelModuleState(), QStringLiteral("missing"));
    }
#endif
}

#ifdef Q_OS_WIN
void CoreFlowTests::steamShimBypassesWrapper()
{
    // Use a test child in place of Proton. On Linux the real shim startup also
    // cleans up stray Wine shims, so resolveProtonLaunch covers wrapping there.
    QTemporaryDir prefix;
    QVERIFY(prefix.isValid());
    QVERIFY(QDir(prefix.path()).mkpath("pfx/drive_c"));
    const QDir appData(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation));
    QVERIFY(appData.mkpath("steam-shim"));
    QFile stub(appData.filePath("steam-shim/steam.exe"));
    QVERIFY(stub.open(QIODevice::WriteOnly));
    stub.close();

    const QString proton = QCoreApplication::applicationFilePath();
    ResolvedLaunch resolved;
    resolved.viaProton = true;
    resolved.program = prefix.filePath("missing-wrapper.exe");
    resolved.protonProgram = proton;
    resolved.arguments = {proton, "waitforexitandrun", "Game.exe"};
    resolved.environment = QProcessEnvironment::systemEnvironment();

    LaunchController controller(nullptr, nullptr, nullptr, nullptr, nullptr, {});
    controller.startSteamShim(prefix.path(), resolved);
    QVERIFY2(controller.m_steamShim, "The shim did not start through the unwrapped Proton command");
    QCOMPARE(controller.m_steamShim->program(), proton);
    QCOMPARE(controller.m_steamShim->arguments(), (QStringList{"run", "C:\\arachnel\\steam.exe"}));
    QTRY_COMPARE(controller.m_steamShim->state(), QProcess::NotRunning);
}
#endif

void CoreFlowTests::refuseDifferentGameWhileRunning()
{
    QTemporaryDir install;
    QVERIFY(install.isValid());
    LibraryGame running;
    running.id = "running-game";
    running.title = "Running Game";
    running.installPath = install.path();
    LibraryGame other = running;
    other.id = "other-game";
    LibraryModel library;
    library.setGames({running, other});

    QStringList notices;
    QString checkpointId;
    LaunchController::Hooks hooks;
    hooks.notice = [&](const QString& notice) { notices.append(notice); };
    hooks.playtimeProgress = [&](const QString& id, qint64, qint64, bool ended) {
        if (ended)
            checkpointId = id;
    };
    LaunchController controller(&library, nullptr, nullptr, nullptr, nullptr, std::move(hooks));
    QSignalSpy ended(&controller, &LaunchController::launchSessionEnded);
    controller.markRunning(running, 0, false, {});

    const QString blocked = QStringLiteral("Stop Running Game before starting another game");
    controller.launchGame(running.id);
    QVERIFY(!controller.m_launchPending);
    QVERIFY(!notices.contains(blocked));

    controller.launchGame(other.id);
    QVERIFY(!controller.m_launchPending);
    QVERIFY(notices.contains(blocked));
    QCOMPARE(controller.runningGameId(), running.id);
    QVERIFY(ended.isEmpty());

    controller.stopRunningGame();
    QCOMPARE(checkpointId, running.id);
    QCOMPARE(ended.size(), 1);
    QCOMPARE(ended.first().first().toString(), running.id);
}

void CoreFlowTests::launchLogTextBeforeLaunch()
{
    LaunchController controller(nullptr, nullptr, nullptr, nullptr, nullptr, {});
    const QStringList lines = controller.launchLogText(QString()).split('\n');
    QCOMPARE(lines.size(), 5);
    QCOMPARE(lines.at(0), QStringLiteral("--- Diagnostics ---"));
    QVERIFY(lines.at(1).startsWith("Arachnel "));
    QVERIFY(lines.at(2).startsWith("Qt "));
    QVERIFY(lines.at(3).startsWith("OS: "));
    QVERIFY(lines.at(4).startsWith("Time: "));
}

void CoreFlowTests::launchLogTextWithCapture()
{
    LibraryGame game;
    game.id = "capture-game";
    LibraryModel library;
    library.setGames({game});
    LaunchController controller(&library, nullptr, nullptr, nullptr, nullptr, {});
    controller.m_logGameId = game.id;
    controller.m_launchLogLines = {"Starting game", "Game started"};

    QFile capture(controller.launchLogFilePath(game.id));
    QVERIFY(!capture.fileName().isEmpty());
    QVERIFY(QDir().mkpath(QFileInfo(capture).absolutePath()));
    QVERIFY(capture.open(QIODevice::WriteOnly));
    const QByteArray output = "  \nstdout line\nstderr line\n  ";
    QCOMPARE(capture.write(output), output.size());
    capture.close();

    const QString text = controller.launchLogText(game.id);
    QVERIFY(text.startsWith(QStringLiteral(
        "Starting game\nGame started\n\n"
        "--- Game output (launch-capture-game.log) ---\n"
        "stdout line\nstderr line\n\n--- Diagnostics ---\n")));
}

void CoreFlowTests::restoreSteamAfterGameExit()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QSettings active(dir.filePath("mock.ini"), QSettings::IniFormat);
    const auto exited = [](quint32 original, qint64 game) { return original == 123 && game == 456; };
    active.setValue("other", "preserved");
    active.setValue("pid", 456);
    QVERIFY(!restoreSteamRegistration(active, 0, 456, exited));
    QVERIFY(!restoreSteamRegistration(active, 456, 456, exited));
    QVERIFY(!restoreSteamRegistration(active, 123, 999, exited));
    QVERIFY(!restoreSteamRegistration(active, 123, 456, [](quint32, qint64) { return false; }));
    QCOMPARE(active.value("pid").toUInt(), 456u);
    QVERIFY(!restoreSteamRegistration(active, 123, 456, [&](quint32, qint64) {
        active.setValue("pid", 789);
        return true;
    }));
    QCOMPARE(active.value("pid").toUInt(), 789u);
    active.setValue("pid", 456);
    QVERIFY(restoreSteamRegistration(active, 123, 456, exited));
    QCOMPARE(active.value("pid").toUInt(), 123u);
    QCOMPARE(active.value("other").toString(), "preserved");
    QVERIFY(!restoreSteamRegistration(active, 123, 456, exited));
}

void CoreFlowTests::steamStartup()
{
    QObject owner;
    SteamStatus status = SteamStatus::Closed;
    int starts = 0, completions = 0, waits = 0;
    bool success = false;
    bool canStart = true;
    auto launch = [&](int polls) {
        awaitSteam(&owner, [&] { return status; }, [&] { ++starts; return canStart; },
                   [&](SteamStatus) { ++waits; },
                   [&](SteamStatus result) { ++completions; success = result == SteamStatus::Ready; }, 1, polls);
    };
    launch(100);
    QCOMPARE(starts, 1);
    QCOMPARE(completions, 0);
    status = SteamStatus::Ready;
    QTRY_COMPARE(completions, 1);
    QVERIFY(success);
    launch(2);
    QCOMPARE(completions, 2);
    QCOMPARE(waits, 1);
    status = SteamStatus::Starting;
    launch(2);
    QTRY_COMPARE(completions, 3);
    QVERIFY(!success);
    QCOMPARE(starts, 1);
    QCOMPARE(waits, 2);
    status = SteamStatus::Closed;
    canStart = false;
    launch(2);
    QCOMPARE(completions, 4);
    QCOMPARE(starts, 2);
    QVERIFY(!success);

    using Action = SteamStartup::Action;
    SteamStartup state;
    for (int i = 0; i < 9; ++i)
        QCOMPARE(state.next(SteamStatus::Mismatch), Action::Wait);
    QCOMPARE(state.next(SteamStatus::Starting), Action::Wait);
    for (int i = 0; i < 9; ++i)
        QCOMPARE(state.next(SteamStatus::Mismatch), Action::Wait);
    QCOMPARE(state.next(SteamStatus::Mismatch), Action::Prompt);
    QCOMPARE(state.next(SteamStatus::Closed), Action::Wait);
    QCOMPARE(state.next(SteamStatus::Starting), Action::Wait);
    for (int i = 0; i < 3; ++i)
        QCOMPARE(state.next(SteamStatus::Closed), Action::Wait);
    QCOMPARE(state.next(SteamStatus::Closed), Action::Start);
    for (int i = 0; i < 59; ++i)
        QCOMPARE(state.next(SteamStatus::Closed), Action::Wait);
    QCOMPARE(state.next(SteamStatus::Closed), Action::Finish);

    canStart = true;
    status = SteamStatus::Mismatch;
    awaitSteam(&owner, [&] { return status; }, [&] { ++starts; return true; },
               [&](SteamStatus progress) {
                   if (progress == SteamStatus::Mismatch) {
                       QCOMPARE(starts, 2);
                       status = SteamStatus::Closed;
                   } else if (progress == SteamStatus::Closed) {
                       status = SteamStatus::Ready;
                   }
               }, [&](SteamStatus result) {
                   ++completions;
                   success = result == SteamStatus::Ready;
               }, 1);
    QTRY_COMPARE(completions, 5);
    QCOMPARE(starts, 3);
    QVERIFY(success);
    status = SteamStatus::Starting;
    launch(100);
    status = SteamStatus::Cancelled;
    QTRY_COMPARE(completions, 6);
    QCOMPARE(starts, 3);
    QVERIFY(!success);
}

void CoreFlowTests::steamExitCleanup()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QSettings active(dir.filePath("exit.ini"), QSettings::IniFormat);
    using Result = SteamExitCleanup::Result;
    SteamExitCleanup cleanup;
    cleanup.original = 123;
    const auto descendant = [](qint64 root, quint32 pid) { return root == 456 && pid == 789; };
    const auto running = [](quint32 pid, qint64 game) { return pid == 123 && !game; };
    const auto exited = [](quint32 pid, qint64 game) { return pid == 123 && game == 789; };

    active.setValue("pid", 789);
    cleanup.observe(456, 789, descendant);
    cleanup.begin(456, 789);
    for (int i = 0; i < 8; ++i)
        QCOMPARE(cleanup.attempt(active, running), Result::Waiting);
    QCOMPARE(active.value("pid").toUInt(), 789u);
    QCOMPARE(cleanup.attempt(active, exited), Result::Restored);
    QCOMPARE(active.value("pid").toUInt(), 123u);

    active.setValue("pid", 999);
    cleanup.observe(456, 999, descendant);
    cleanup.begin(456, 999);
    QCOMPARE(cleanup.attempt(active, running), Result::Done);
    QCOMPARE(active.value("pid").toUInt(), 999u);

    active.setValue("pid", 456);
    cleanup.begin(456, 456);
    QCOMPARE(cleanup.attempt(active, running), Result::Waiting);
    active.setValue("pid", 321);
    QCOMPARE(cleanup.attempt(active, running), Result::Done);
    QCOMPARE(active.value("pid").toUInt(), 321u);

    active.setValue("pid", 456);
    cleanup.begin(456, 456);
    QCOMPARE(cleanup.attempt(active, [](quint32, qint64) { return false; }), Result::Done);
    cleanup.begin(456, 456);
    for (int i = 0; i < 40; ++i)
        QCOMPARE(cleanup.attempt(active, running), Result::Waiting);
    QCOMPARE(cleanup.attempt(active, running), Result::TimedOut);
    QCOMPARE(active.value("pid").toUInt(), 456u);
}

void CoreFlowTests::launchLogTextWithGameDiagnostics()
{
    QTemporaryDir install;
    QVERIFY(install.isValid());
    QFile appId(install.filePath("steam_appid.txt"));
    QVERIFY(appId.open(QIODevice::WriteOnly));
    QCOMPARE(appId.write("  480\n"), 6);
    appId.close();
    QFile playerLog(install.filePath("Player.log"));
    QVERIFY(playerLog.open(QIODevice::WriteOnly));
    const QByteArray output = "  \nUnity started\nUnity stopped\n  ";
    QCOMPARE(playerLog.write(output), output.size());
    playerLog.close();

    LibraryGame game;
    game.id = "diagnostics-game";
    game.title = "Diagnostics Game";
    game.sourceId = "test-source";
    game.installPath = install.path();
    game.executableOverride = install.filePath("Game.exe");
    LibraryModel library;
    library.setGames({game});
    LaunchController controller(&library, nullptr, nullptr, nullptr, nullptr, {});

    QString expected = QStringLiteral(
                           "\nGame: Diagnostics Game (diagnostics-game)\nSource: test-source\n"
                           "Install path: %1\nExecutable override: %2\n"
                           "Online Fix: not installed\nsteam_appid.txt: 480")
                           .arg(game.installPath, game.executableOverride);
#ifndef Q_OS_LINUX
    expected += QStringLiteral("\n--- Player.log (%1) ---\nUnity started\nUnity stopped")
                    .arg(QFileInfo(playerLog).absoluteFilePath());
#endif
    const QString text = controller.launchLogText(game.id);
    QVERIFY(text.startsWith("--- Diagnostics ---\n"));
    QVERIFY(text.endsWith(expected));
}

void CoreFlowTests::normaliseExecutableOverride_data()
{
    QTest::addColumn<bool>("executableExists");
    QTest::newRow("existing path") << true;
    QTest::newRow("missing path") << false;
}

void CoreFlowTests::normaliseExecutableOverride()
{
    QFETCH(bool, executableExists);
    QTemporaryDir install;
    QVERIFY(install.isValid());
    QVERIFY(QDir(install.path()).mkpath("bin"));
    const QString executablePath = install.filePath("bin/Game.exe");
    if (executableExists) {
        QFile executable(executablePath);
        QVERIFY(executable.open(QIODevice::WriteOnly));
    }

    LibraryGame game;
    game.id = "override-game";
    game.installPath = install.path();
    game.executableOverride = executablePath;
    game.executableOverride.replace('/', '\\');
    LaunchController controller(nullptr, nullptr, nullptr, nullptr, nullptr, {});
    controller.prepareInstallForLaunch(game);
    QCOMPARE(game.executableOverride, executableExists ? executablePath : QString());
}

void CoreFlowTests::setExecutableByName_data()
{
    // %1 is the install folder; expected is relative to it.
    QTest::addColumn<QString>("typed");
    QTest::addColumn<QString>("expected");
    QTest::addColumn<bool>("notice");
    QTest::newRow("file name") << "Game.exe" << "Game.exe" << false;
    QTest::newRow("file name in a subfolder") << "Shipping.exe" << "bin/Win64/Shipping.exe" << false;
    QTest::newRow("closest to the top wins") << "Twice.exe" << "bin/Twice.exe" << false;
    QTest::newRow("different case") << " shipping.EXE " << "bin/Win64/Shipping.exe" << false;
    QTest::newRow("without .exe") << "Shipping" << "bin/Win64/Shipping.exe" << false;
    QTest::newRow("relative path") << "bin/Win64/Shipping.exe" << "bin/Win64/Shipping.exe" << false;
    QTest::newRow("relative path, backslashes") << "bin\\Win64\\Shipping.exe" << "bin/Win64/Shipping.exe" << false;
    QTest::newRow("full path") << "%1/Game.exe" << "Game.exe" << false;
    QTest::newRow("full path in quotes") << "\"%1/Game.exe\"" << "Game.exe" << false;
    QTest::newRow("unknown name") << "Nope.exe" << "bin/Old.exe" << true;
    QTest::newRow("unknown full path") << "%1/Nope.exe" << "bin/Old.exe" << true;
    QTest::newRow("folder") << "bin" << "bin/Old.exe" << true;
    QTest::newRow("cleared") << "" << "" << false;
}

static void createFiles(const QDir& root, const QStringList& paths)
{
    for (const QString& path : paths) {
        QVERIFY(root.mkpath(QFileInfo(path).path()));
        QFile file(root.filePath(path));
        QVERIFY(file.open(QIODevice::WriteOnly));
    }
}

void CoreFlowTests::managedLaunchModeSelection()
{
    QTemporaryDir install;
    QVERIFY(install.isValid());
    LibraryGame game;
    game.id = "steam-123";
    game.steamAppId = "123";
    game.title = "Hybrid VR game";
    game.installPath = install.path();
    const auto exe = install.filePath("Game.exe");
    const auto other = install.filePath("Other.exe");
    QByteArray pe(0x46, '\0');
    pe.replace(0, 2, "MZ");
    pe[0x3c] = 0x40;
    pe.replace(0x40, 6, QByteArray("PE\0\0\x64\x86", 6));
    for (const auto& path : {exe, other, install.filePath("steam_api64.dll")}) {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(pe), pe.size());
    }
    GameLaunchOption vr;
    vr.id = "vr";
    vr.executable = exe;
    vr.type = "vr";
    GameLaunchOption desktop = vr;
    desktop.id = "desktop";
    desktop.type.clear();
    desktop.isDefault = true;
    desktop.arguments = {"-monitormode"};
    GameLaunchOption different = desktop;
    different.id = "other";
    different.executable = other;
    game.launchOptions = {vr, desktop, different};
    const auto bundled = bundledSteamApiDll(SteamApiMode::Offline, exe);
    QCOMPARE(changeSteamApiMode(install.path(), exe, "123", bundled, SteamApiMode::Offline), QString());
    CoreController core;
    core.m_libraryStore.upsertGame(game);
    core.m_library.setGames({game});
    auto* controller = core.m_launchController;
    const auto options = controller->availableLaunchOptions(game.id);
    QCOMPARE(options.size(), 2);
    QCOMPARE(options.at(0).id, vr.id);
    QCOMPARE(options.at(1).id, desktop.id);
    QSignalSpy selection(controller, &LaunchController::launchOptionSelectionRequested);
    controller->launchGame(game.id);
    QCOMPARE(selection.size(), 1);
    game.selectedLaunchOptionId = vr.id;
    const auto launch = controller->buildLaunchInfo(game);
    QVERIFY(launch);
    QCOMPARE(launch->executable, exe);
    QVERIFY(launch->arguments.isEmpty());
}

void CoreFlowTests::reFixExternalInstall()
{
    QTemporaryDir install;
    QVERIFY(install.isValid());
    LibraryGame game;
    game.id = "steam-123";
    game.steamAppId = "123";
    game.title = "Game";
    game.installPath = install.path();
    GameLaunchOption option;
    option.id = "game";
    option.executable = install.filePath("Game.exe");
    option.arguments = {"-windowed"};
    game.launchOptions = {option};
    game.selectedLaunchOptionId = option.id;

    QByteArray pe(0x46, '\0');
    pe.replace(0, 2, "MZ");
    pe[0x3c] = 0x40;
    pe.replace(0x40, 6, QByteArray("PE\0\0\x64\x86", 6));
    for (const auto name : {"Game.exe", "steam_api64.dll"}) {
        QFile file(install.filePath(name));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(pe), pe.size());
    }
    createFiles(QDir(install.path()), {"Game_Data/Managed/PhotonRealtime.dll",
                                       "Game_Data/Managed/PhotonVoice.PUN.dll"});
    CoreController core;
    core.m_libraryStore.upsertGame(game);
    core.m_library.setGames({game});
    const auto details = [&] { return core.catalogFacade()->entryDetails(game.id); };
    const auto mode = [&] { return details().value("compatibilityMode").toString(); };
    auto* library = core.libraryFacade();
    QCOMPARE(mode(), "original");
    QFile config(install.filePath("ReFix.ini"));
    const QByteArray settings = "[Online]\nMode=goldberg\n[Steam]\nRealAppId=123\n[SteamLink]\nEnabled=0\n";
    QVERIFY(config.open(QIODevice::WriteOnly));
    QCOMPARE(config.write(settings), settings.size());
    config.close();
    library->setGameCompatibilityMode(game.id, "uc-online2");
    core.catalogFacade()->entryDetails(game.id, true);
    QCOMPARE(mode(), "refix-lan");
    QVERIFY(!details().value("onlineFixCanToggle").toBool());
    QVERIFY(!details().value("steamOverlayCanToggle").toBool());
    const auto launch = core.m_launchController->buildLaunchInfo(game);
    QVERIFY(launch);
    QCOMPARE(launch->executable, option.executable);
    QCOMPARE(launch->arguments, option.arguments);
    game.steamAppId = "456";
    QVERIFY(!core.m_launchController->buildLaunchInfo(game));
    QVERIFY(config.open(QIODevice::ReadOnly));
    QCOMPARE(config.readAll(), settings);
    QVERIFY(config.remove());
    core.catalogFacade()->entryDetails(game.id, true);
    QCOMPARE(mode(), "original");
}

void CoreFlowTests::automaticCompatibility()
{
    QTemporaryDir install;
    QVERIFY(install.isValid());
    LibraryGame game;
    game.id = "steam-98765432";
    game.steamAppId = "98765432";
    game.title = "Game";
    game.installPath = install.path();
    GameLaunchOption option;
    option.id = "game";
    option.executable = install.filePath("Game.exe");
    option.arguments = {"-windowed"};
    game.launchOptions = {option};
    game.selectedLaunchOptionId = option.id;

    QByteArray pe(0x46, '\0');
    pe.replace(0, 2, "MZ");
    pe[0x3c] = 0x40;
    pe.replace(0x40, 6, QByteArray("PE\0\0\x64\x86", 6));
    for (const auto name : {"Game.exe", "steam_api64.dll"}) {
        QFile file(install.filePath(name));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(pe), pe.size());
    }
    QSettings settings;
    const auto pref = QStringLiteral("compatibility/automatic/steam-98765432");
    settings.remove(pref);
    CoreController core;
    core.m_libraryStore.upsertGame(game);
    core.m_library.setGames({game});
    CatalogEntry entry;
    entry.id = game.id;
    entry.playModeMask = kPlayModeSingle;
    core.m_catalogCache = {entry};
    core.m_catalogIdToCacheIndex.insert(game.id, 0);
    auto* library = core.libraryFacade();
    const auto details = [&] { return core.catalogFacade()->entryDetails(game.id); };
    QVERIFY(details().value("automaticMode").toBool());
    QCOMPARE(details().value("automaticTarget").toString(), "offline");
    QCOMPARE(details().value("compatibilityMode").toString(), "original");
    game.lastPlayedAt = "2026-10-10T11:14:18";
    core.m_library.setGames({game});
    QVERIFY(!details().value("automaticMode").toBool());
    QVERIFY(details().value("preservingPlayedMode").toBool());
    QCOMPARE(details().value("automaticTarget").toString(), "offline");
    game.lastPlayedAt.clear();
    core.m_library.setGames({game});
    QString summary;
    QVERIFY(library->prepareAutomaticCompatibility(game.id, summary));
    QVERIFY(summary.contains("offline"));
    QCOMPARE(details().value("compatibilityMode").toString(), "offline");
    QVERIFY(details().value("automaticMode").toBool());
    library->setGameCompatibilityMode(game.id, "original");
    QCOMPARE(details().value("compatibilityMode").toString(), "original");
    QVERIFY(!details().value("automaticMode").toBool());
    QVERIFY(library->prepareAutomaticCompatibility(game.id, summary));
    QCOMPARE(details().value("compatibilityMode").toString(), "original");
    core.m_catalogCache[0].playModeMask |= kPlayModeCoop;
    library->setGameCompatibilityMode(game.id, "automatic");
    QCOMPARE(details().value("compatibilityMode").toString(), "uc-online2");
    QVERIFY(details().value("automaticMode").toBool());
    const auto key = details().value("playtestKey").toString();
    settings.setValue("compatibility/playtests", QStringLiteral("{\"%1\":\"failed\"}").arg(key));
    QCOMPARE(details().value("automaticTarget").toString(), "original");
    settings.remove("compatibility/playtests");
    library->setGameCompatibilityMode(game.id, "uc-online2");
    QVERIFY(!details().value("automaticMode").toBool());
    library->setGameCompatibilityMode(game.id, "original");
    settings.remove(pref);
}

#ifdef Q_OS_WIN
void CoreFlowTests::eosOnlineLogDiagnostics()
{
    QTemporaryDir install;
    const QDir local(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation));
    QVERIFY(local.mkpath("."));
    QTemporaryDir project(local.filePath("SproutEosXXXXXX"));
    QVERIFY(install.isValid() && project.isValid());
    const auto name = QDir(project.path()).dirName();
    const auto exe = install.filePath(name + "-Win64-Shipping.exe");
    QByteArray pe(0x46, '\0');
    pe.replace(0, 2, "MZ");
    pe[0x3c] = 0x40;
    pe.replace(0x40, 6, QByteArray("PE\0\0\x64\x86", 6));
    for (const auto& path : {exe, install.filePath("steam_api64.dll")}) {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(pe), pe.size());
    }
    LibraryGame game;
    game.id = "steam-123";
    game.steamAppId = "123";
    game.installPath = install.path();
    game.executableOverride = exe;
    CoreController core;
    core.m_libraryStore.upsertGame(game);
    core.m_library.setGames({game});
    core.libraryFacade()->setGameCompatibilityMode(game.id, "uc-online2");
    auto* session = core.m_launchController;
    session->m_gameId = game.id;
    session->m_launchStartedAt = QDateTime::currentDateTime().addSecs(-2);
    QVERIFY(QDir(project.path()).mkpath("Saved"));
    QFile log(project.filePath("Saved/OnlineDebug.log"));
    QVERIFY(log.open(QIODevice::WriteOnly));
    const QByteArray failure = " EOS sign-in failed (EOS_Connect_ExternalTokenValidationFailed) private-test-data\n";
    log.write("[2020.01.01-00.00.01]" + failure);
    log.write("new unrelated line\n");
    log.flush();
    QVERIFY(!session->launchLogText(game.id).contains("ExternalTokenValidationFailed"));
    log.write(QDateTime::currentDateTime().toString("[yyyy.MM.dd-HH.mm.ss]").toUtf8() + failure);
    log.close();
    const auto report = session->launchLogText(game.id);
    QVERIFY(report.contains("OnlineDebug.log"));
    QVERIFY(report.contains("EOS_Connect_ExternalTokenValidationFailed"));
    QVERIFY(!report.contains("private-test-data"));
    QVERIFY(log.remove());
    QVERIFY(QDir(project.path()).mkpath("Saved/Logs"));
    QFile unreal(project.filePath("Saved/Logs/" + name + ".log"));
    QVERIFY(unreal.open(QIODevice::WriteOnly));
    unreal.write("ErrorMessage=[Steam Session Ticket rejected. Expected Steam App ID(s) [3124540], got [480, 50].] private-test-data\n");
    unreal.write(failure);
    unreal.close();
    const auto mismatch = session->launchLogText(game.id);
    QVERIFY(mismatch.contains("EOS rejected the Steam ticket for a different App ID"));
    QVERIFY(!mismatch.contains("private-test-data"));
    QVERIFY(unreal.open(QIODevice::WriteOnly | QIODevice::Truncate));
    unreal.write("VerifyIdToken failed: No account info private-test-data\n");
    unreal.close();
    const auto accounts = session->launchLogText(game.id);
    QVERIFY(accounts.contains("EOS VerifyIdToken failed: No account info"));
    QVERIFY(!accounts.contains("private-test-data"));
    session->m_gameId.clear();
}
#endif

void CoreFlowTests::ucPluginLogDiagnostics()
{
    QTemporaryDir install;
    QTemporaryDir temp;
    QVERIFY(install.isValid() && temp.isValid());
    const auto dll = install.filePath("Game_Data/Plugins/x86_64/steam_api64.dll");
    const auto path = temp.filePath("uc_online2.log");
    const auto started = QDateTime::currentDateTime().addSecs(-10);
    const auto stamp = started.addSecs(1).toString("[yyyy-MM-dd HH:mm:ss.zzz]").toUtf8() + " ";
    const QByteArray old = "[2020-01-01 00:00:01.000] ";
    const QByteArray attached = "[UCOnline2] DllMain -> DLL_PROCESS_ATTACH\n";
    const auto identity = QByteArray("[UCOnline2] DLL Path: ") + QDir::toNativeSeparators(dll).toUtf8() + '\n';
    const auto writeLog = [&](const QByteArray& log) {
        QFile file(path);
        return file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(log) == log.size();
    };

    QVERIFY(writeLog(old + identity + old + "[PhotonLocal] could not bind 127.0.0.1:5058 (10048)\n"
                     + stamp + attached + stamp + "[UCOnline2] DLL Path: C:/unrelated/steam_api64.dll\n"
                     + stamp + "[Universal] LocalMode: host too old for the room directory\n"));
    const auto unrelated = readUcPluginDiagnostics(path, install.path(), started);
    QVERIFY(unrelated.messages.isEmpty());
    QVERIFY(!unrelated.hasFailure);

    QVERIFY(writeLog(stamp + attached + stamp + identity
                     + stamp + "[Universal] LocalMode: local Photon server started (no Photon app needed)\n"
                     + stamp + "[PhotonLocal] Steam transport ready (you are 123456-private)\n"
                     + stamp + "[PhotonLocal] room \"private-room\" created (max 4 players)\n"
                     + stamp + "[PhotonLocal] room \"private-room\" is hosted by 987654 -- relaying this player's game connection there\n"
                     + stamp + "[Universal] LocalMode: Steam asks the game to join lobby private-lobby (via 123456)\n"
                     + stamp + "[PhotonLocal] room \"private-room\" lost its host (left) -- this player hosts it now\n"
                     + stamp + "[Bolt] connect state -> DirectFailed (9)\n"
                     + stamp + "[Bolt]   error code 123\n"
                     + stamp + "[Bolt] connect state -> RelaySuccess (13)\n"
                     + stamp + "[UCOnline2] DllMain -> DLL_PROCESS_DETACH\n"
                     + stamp + "[PhotonLocal] Steam transport unavailable (messages=private-value)\n"));
    const auto healthy = readUcPluginDiagnostics(path, install.path(), started);
    const auto status = healthy.messages.join('\n');
    QVERIFY(!healthy.hasFailure);
    QVERIFY(status.contains("local server started"));
    QVERIFY(status.contains("Steam transport ready"));
    QVERIFY(status.contains("host room created"));
    QVERIFY(status.contains("joining a remote host"));
    QVERIFY(status.contains("lobby join request"));
    QVERIFY(status.contains("host migration"));
    QVERIFY(status.contains("connection established"));
    QVERIFY(!status.contains("private"));
    QVERIFY(!status.contains("987654"));

    QVERIFY(writeLog(stamp + attached + stamp + identity
                     + stamp + "[PhotonLocal] could not bind 127.0.0.1:5058 (10048)\n"
                     + stamp + "[Universal] LocalMode: local Photon server FAILED to start -- see the line above\n"
                     + stamp + "[Realtime/Mono] LocalMode: ConnectUsingSettings NOT found -- the game will still try Photon Cloud\n"
                     + stamp + "[Universal] LocalMode: host too old for the room directory -- room lists only show rooms of players in your Steam lobby\n"
                     + stamp + "[UCOnline2] Plugin init returned 2: photon_universal.dll\n"
                     + stamp + "[PhotonLocal] Steam send to 987654 failed (EResult 2)\n"
                     + stamp + "[Bolt] connect state -> JoinRoomFailed (6)\n"
                     + stamp + "[Bolt]   error code 123\n"
                     + stamp + "[EOSAuth] CreateDeviceId FAILED (ResultCode=7) -- the Device ID login will fail too.\n"
                     + stamp + "[UCOnline2] DLL Path: C:/another-game/steam_api64.dll\n"
                     + stamp + "[PhotonLocal] no room directory (no ISteamUtils / ogAppId)\n"));
    const auto failed = readUcPluginDiagnostics(path, install.path(), started);
    QVERIFY(failed.hasFailure);
    const auto report = failed.messages.join('\n');
    QVERIFY(report.contains("bind failed"));
    QVERIFY(report.contains("local server failed to start"));
    QVERIFY(report.contains("ConnectUsingSettings hook unavailable"));
    QVERIFY(report.contains("callback filter unavailable"));
    QVERIFY(report.contains("Photon plugin API version mismatch"));
    QVERIFY(report.contains("Steam relay send failed"));
    QVERIFY(report.contains("JoinRoomFailed"));
    QVERIFY(report.contains("connection error code 123"));
    QVERIFY(report.contains("EOS Device ID creation failed"));
    QVERIFY(!report.contains("room directory unavailable"));
    QVERIFY(!report.contains("987654"));
    QVERIFY(!report.contains(install.path()));

#if defined(Q_OS_LINUX)
    QTemporaryDir compat;
    QVERIFY(compat.isValid());
    const QDir prefix(compat.path());
    const auto tempPath = QStringLiteral("pfx/drive_c/users/steamuser/AppData/Local/Temp");
    QVERIFY(prefix.mkpath(tempPath));
    QVERIFY(ucPluginLogCandidates(compat.path()).contains(prefix.filePath(tempPath + "/uc_online2.log")));
    auto wineDll = QStringLiteral("Z:") + dll;
    wineDll.replace('/', '\\');
    QVERIFY(writeLog(stamp + attached + stamp + "[UCOnline2] DLL Path: " + wineDll.toUtf8() + '\n'
                     + stamp + "[Universal] LocalMode: local Photon server started (no Photon app needed)\n"));
    QVERIFY(readUcPluginDiagnostics(path, install.path(), started, compat.path()).messages.join('\n')
            .contains("local server started"));
#endif
}

void CoreFlowTests::switchCompatibilityModes()
{
    QTemporaryDir install;
    QVERIFY(install.isValid());
    LibraryGame game;
    game.id = "steam-123";
    game.steamAppId = "123";
    game.title = "Game";
    game.installPath = install.path();
    GameLaunchOption option;
    option.id = "game";
    option.executable = install.filePath("Game.exe");
    option.arguments = {"-windowed"};
    game.launchOptions = {option};
    game.selectedLaunchOptionId = option.id;

    QByteArray pe(0x46, '\0');
    pe.replace(0, 2, "MZ");
    pe[0x3c] = 0x40;
    pe.replace(0x40, 6, QByteArray("PE\0\0\x64\x86", 6));
    for (const auto name : {"Game.exe", "steam_api64.dll", "OnlineFix64.dll", "OnlineFix.ini"}) {
        QFile file(install.filePath(name));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(pe), pe.size());
    }
    createFiles(QDir(install.path()), {"Game_Data/Managed/PhotonRealtime.dll",
                                       "Game_Data/Managed/PhotonVoice.PUN.dll"});
    CoreController core;
    core.m_libraryStore.upsertGame(game);
    core.m_library.setGames({game});
    const auto details = [&] { return core.catalogFacade()->entryDetails(game.id); };
    const auto mode = [&] { return details().value("compatibilityMode").toString(); };
    auto* library = core.libraryFacade();
    QCOMPARE(mode(), "online-fix");
    QVERIFY(details().value("automaticMode").toBool());
    QCOMPARE(details().value("automaticTarget").toString(), "uc-online2");
    QVERIFY(details().value("windowsExecutable").toBool());
    QVERIFY(!details().value("separateMultiplayerSaves").toBool());
    createFiles(QDir(install.path()), {"uco_cloud/character0.ksd", "FreeTP/UserSaves/global.ksd"});
    QVERIFY(core.catalogFacade()->entryDetails(game.id, true).value("separateMultiplayerSaves").toBool());
    library->setGameCompatibilityMode(game.id, "uc-online2");
    QCOMPARE(mode(), "uc-online2");
    QVERIFY(QFileInfo::exists(install.filePath("uco_cloud/character0.ksd")));
    QVERIFY(QFileInfo::exists(install.filePath("FreeTP/UserSaves/global.ksd")));
    auto* session = core.m_launchController;
    session->m_gameId = game.id;
    session->m_launchStartedAt = QDateTime::currentDateTime().addSecs(-2);
    QFile nativeLog(install.filePath("Game.log"));
    QVERIFY(nativeLog.open(QIODevice::WriteOnly));
    nativeLog.write("Failed to initialize Steamworks system...Generic Error\nFATAL ERROR: Online_InitializationFailed");
    nativeLog.close();
    QVERIFY(session->launchLogText(game.id).contains("Online_InitializationFailed"));
    session->m_launchStartedAt = QDateTime::currentDateTime().addSecs(60);
    QVERIFY(!session->launchLogText(game.id).contains("Online_InitializationFailed"));
    session->m_launchStartedAt = QDateTime::currentDateTime().addSecs(-2);
    QVERIFY(nativeLog.open(QIODevice::WriteOnly));
    nativeLog.write("SteamAPI_InitEx() failed. k_ESteamAPIInitResult_FailedGeneric\n"
                    "FizzySteamworks: Steam is unavailable, so hosting code 'private' aborted");
    nativeLog.close();
    const auto report = session->launchLogText(game.id);
    QVERIFY(report.contains("Hosting aborted"));
    QVERIFY(report.contains("k_ESteamAPIInitResult_FailedGeneric"));
    QVERIFY(!report.contains("private"));
    for (const auto& line : {QByteArray("Invalid APPID"),
                            QByteArray("Game restarting within Steam client, exiting")}) {
        QVERIFY(nativeLog.open(QIODevice::WriteOnly));
        nativeLog.write(line);
        nativeLog.close();
        QVERIFY(session->launchLogText(game.id).contains(line.startsWith("Invalid")
                    ? "Invalid APPID" : "Game requested a Steam relaunch."));
    }
    session->m_gameId.clear();
    QVERIFY(!details().value("onlineFixEnabled").toBool());
    QVERIFY(details().value("steamOverlayCanToggle").toBool());
    QVERIFY(details().value("steamOverlayForced").toBool());
    QCOMPARE(details().value("photonComponents").toStringList(), QStringList({"Realtime", "Voice"}));
    library->setGameSteamOverlayForced(game.id, false);
    QVERIFY(!details().value("steamOverlayForced").toBool());
    QCOMPARE(mode(), "uc-online2");
    const auto launch = core.m_launchController->buildLaunchInfo(game);
    QVERIFY(launch);
    QCOMPARE(launch->executable, option.executable);
    QCOMPARE(launch->arguments, option.arguments);
    library->setGameOnlineFixEnabled(game.id, true);
    QCOMPARE(mode(), "uc-online2");
    QVERIFY(!QFileInfo::exists(install.filePath("OnlineFix64.dll")));
    library->setGameCompatibilityMode(game.id, "online-fix");
    QVERIFY(!details().value("steamOverlayCanToggle").toBool());
    QCOMPARE(details().value("gameEngine").toString(), "Unity");
    QCOMPARE(details().value("windowsBits").toInt(), 64);
    QCOMPARE(details().value("photonComponents").toStringList(), QStringList({"Realtime", "Voice"}));
    QCOMPARE(mode(), "online-fix");
    QVERIFY(!QFileInfo::exists(install.filePath("union-crax.ini")));
    library->setGameCompatibilityMode(game.id, "offline", QUrl::fromLocalFile(option.executable));
    QCOMPARE(mode(), "offline");
    library->setGameCompatibilityMode(game.id, "uc-online2");
    QCOMPARE(mode(), "uc-online2");
    library->setGameCompatibilityMode(game.id, "original");
    QCOMPARE(mode(), "original");
    QVERIFY(!QFileInfo::exists(install.filePath("union-crax.ini")));
    QFile original(install.filePath("steam_api64.dll"));
    QVERIFY(original.open(QIODevice::ReadOnly));
    QCOMPARE(original.readAll(), pe);
}

void CoreFlowTests::ucEosSettings()
{
    QTemporaryDir install;
    QVERIFY(install.isValid());
    LibraryGame game;
    game.id = "steam-321";
    game.steamAppId = "321";
    game.title = "EOS Game";
    game.components = {
        {"steam-654", "Installed", {}, true, true},
        {"steam-655", "Disabled", {}, true, false},
        {"steam-656", "Missing", {}, false, true},
    };
    game.installPath = install.path();
    GameLaunchOption option;
    option.id = "game";
    option.executable = install.filePath("Game.exe");
    game.launchOptions = {option};
    game.selectedLaunchOptionId = option.id;

    QByteArray pe(0x46, '\0');
    pe.replace(0, 2, "MZ");
    pe[0x3c] = 0x40;
    pe.replace(0x40, 6, QByteArray("PE\0\0\x64\x86", 6));
    for (const auto name : {"Game.exe", "steam_api64.dll", "OnlineFix64.dll", "OnlineFix.ini"}) {
        QFile file(install.filePath(name));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(pe), pe.size());
    }
    CoreController core;
    core.m_libraryStore.upsertGame(game);
    core.m_library.setGames({game});
    const auto details = [&] { return core.catalogFacade()->entryDetails(game.id); };
    auto* library = core.libraryFacade();
    library->setGameCompatibilityMode(game.id, "uc-online2");
    QCOMPARE(details().value("compatibilityMode").toString(), QStringLiteral("uc-online2"));
    const auto plugin = install.filePath(".sprout-uc-online2-plugins/EOS_custom.dll");
    const auto ini = install.filePath("union-crax.ini");
    QVERIFY(QFileInfo::exists(plugin));
    QVERIFY(QFileInfo::exists(ini));
    QVERIFY(details().value("ucEosConfigAvailable").toBool());
    QVERIFY(!details().value("ucEosConfigComplete").toBool());
    QCOMPARE(details().value("ucEosConfig").toMap().value("effectiveApp").toString(),
             QStringLiteral("built-in"));
    QVERIFY(details().value("ucEosConfig").toMap().contains("displayName"));
    const auto readIni = [&] {
        QFile file(ini);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    };

    library->setGameUcSettings(game.id, {
        {"productId", "prod"}, {"sandboxId", "sand"}, {"deploymentId", "dep"},
        {"clientId", "client"}, {"clientSecret", "secret"}, {"displayName", "Player"},
        {"keepGameApp", true}, {"noPresence", true}, {"verboseLog", false},
    });
    const auto configured = details();
    QVERIFY(configured.value("ucEosConfigComplete").toBool());
    const QVariantMap stored = configured.value("ucEosConfig").toMap();
    QVERIFY(!stored.contains("clientSecret"));
    QVERIFY(stored.value("hasClientSecret").toBool());
    QVERIFY(configured.value("ucEosPluginPresent").toBool());
    QVERIFY(!core.m_library.gameInfo(game.id).contains("ucEosConfig"));
    QCOMPARE(stored.value("productId").toString(), QStringLiteral("prod"));
    QCOMPARE(stored.value("displayName").toString(), QStringLiteral("Player"));
    QVERIFY(stored.value("keepGameApp").toBool());
    QVERIFY(stored.value("noPresence").toBool());
    QVERIFY(!stored.value("verboseLog").toBool());
    QCOMPARE(core.m_libraryStore.gameById(game.id)->ucEosConfig.productId, QStringLiteral("prod"));
    QVERIFY(readIni().contains(
        "[EOS]\nProductId=prod\nSandboxId=sand\nDeploymentId=dep\nClientId=client\n"
        "ClientSecret=secret\nDisplayName=Player\nKeepGameApp=1\nNoPresence=1\n"));
    QVERIFY(readIni().contains("ForceOwnership=false\nEmulateTicket=true\nPassthroughTicket=false\n"));
    QVERIFY(readIni().contains("LoadOverlay=yes\n[DLC]\nUnlockAll=1\n"));
    QVERIFY(!readIni().contains("VerboseLog=1"));
    QVERIFY(!details().value("ucListInstalledDlc").toBool());
    QVERIFY(library->setGameUcSettings(game.id, {{"listInstalledDlc", true}}));
    QVERIFY(details().value("ucListInstalledDlc").toBool());
    QVERIFY(readIni().contains("[DLC]\nUnlockAll=1\n654=Installed\n[EOS]\n"));
    QVERIFY(readIni().contains("LoadOverlay=yes\n; Sprout installed DLC "));
    QVERIFY(readIni().contains("ClientSecret=secret\n"));
    QVERIFY(library->setGameUcSettings(game.id, {{"listInstalledDlc", false}}));
    QVERIFY(readIni().contains("LoadOverlay=yes\n[DLC]\nUnlockAll=1\n[EOS]\n"));
    QVERIFY(!readIni().contains("654=Installed"));
    QVERIFY(!readIni().contains("Sprout installed DLC"));
    auto builtIn = stored;
    builtIn.insert("keepGameApp", false);
    builtIn.insert("useCustomApp", false);
    QVERIFY(library->setGameUcSettings(game.id, builtIn));
    QVERIFY(!readIni().contains("ClientSecret="));
    QCOMPARE(details().value("ucEosConfig").toMap().value("effectiveApp").toString(),
             QStringLiteral("built-in"));
    QVERIFY(details().value("ucEosConfig").toMap().value("hasClientSecret").toBool());
    builtIn.insert("useCustomApp", true);
    QVERIFY(library->setGameUcSettings(game.id, builtIn));
    QVERIFY(readIni().contains("ClientSecret=secret\n"));
    QCOMPARE(details().value("ucEosConfig").toMap().value("effectiveApp").toString(),
             QStringLiteral("custom"));
    // Restore the old keep-game-app configuration for the remaining regression cases.
    QVERIFY(library->setGameUcSettings(game.id, stored));
    const auto before = readIni();
    auto edited = stored;
    edited.insert("clientId", QString(128, QLatin1Char('x')));
    QVERIFY(!library->setGameUcSettings(game.id, edited));
    QCOMPARE(readIni(), before);
    edited = stored;
    edited.insert("displayName", "Edited");
    QVERIFY(library->setGameUcSettings(game.id, edited));
    QVERIFY(readIni().contains("ClientSecret=secret\nDisplayName=Edited"));
    edited.insert("clientSecret", "");
    QVERIFY(library->setGameUcSettings(game.id, edited));
    QVERIFY(!readIni().contains("ClientSecret="));

    library->setGameUcSettings(game.id, {
        {"productId", "prod"}, {"keepGameApp", true},
    });
    QVERIFY(!details().value("ucEosConfigComplete").toBool());
    QVERIFY(readIni().endsWith("LoadOverlay=yes\n[DLC]\nUnlockAll=1\n[EOS]\nKeepGameApp=1\n"));
    QCOMPARE(core.m_libraryStore.gameById(game.id)->ucEosConfig.productId, QStringLiteral("prod"));
    QVERIFY(prepareUcMultiplayer(install.path(), "321"));
    QVERIFY(readIni().endsWith("LoadOverlay=yes\n[DLC]\nUnlockAll=1\n[EOS]\nKeepGameApp=1\n"));
    QVERIFY(QFileInfo::exists(plugin));

    library->setGameCompatibilityMode(game.id, "original");
    QVERIFY(!QFileInfo::exists(plugin));
    QVERIFY(!QFileInfo::exists(install.filePath(".sprout-uc-online2-plugins")));
    QVERIFY(!QFileInfo::exists(ini));
    QVERIFY(!details().value("ucEosConfigAvailable").toBool());

    const QString libraryPath = install.filePath("library.json");
    {
        LibraryStore store(libraryPath);
        LibraryGame persisted;
        persisted.id = "persist";
        persisted.title = "Persist";
        persisted.installPath = install.path();
        persisted.ucEosConfig.productId = " prod ";
        persisted.ucEosConfig.keepGameApp = true;
        store.upsertGame(persisted);
        store.flush();
    }
    LibraryStore loaded(libraryPath);
    loaded.load();
    const auto* persisted = loaded.gameById("persist");
    QVERIFY(persisted);
    QCOMPARE(persisted->ucEosConfig.productId, QStringLiteral("prod"));
    QVERIFY(persisted->ucEosConfig.keepGameApp);
    QVERIFY(!persisted->ucEosConfig.noPresence);
}

void CoreFlowTests::ucPhotonSettings()
{
    QTemporaryDir install;
    QVERIFY(install.isValid());
    LibraryGame game;
    game.id = "steam-654";
    game.steamAppId = "654";
    game.title = "Photon Game";
    game.installPath = install.path();
    GameLaunchOption option;
    option.id = "game";
    option.executable = install.filePath("Game.exe");
    game.launchOptions = {option};
    game.selectedLaunchOptionId = option.id;

    QByteArray pe(0x46, '\0');
    pe.replace(0, 2, "MZ");
    pe[0x3c] = 0x40;
    pe.replace(0x40, 6, QByteArray("PE\0\0\x64\x86", 6));
    QDir dir(install.path());
    QVERIFY(dir.mkpath("Game_Data/Managed"));
    for (const auto name : {"Game.exe", "steam_api64.dll"}) {
        QFile file(install.filePath(name));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(pe), pe.size());
    }
    for (const auto name : {"Assembly-CSharp.dll", "PhotonUnityNetworking.dll", "PhotonRealtime.dll",
                            "PhotonVoice.PUN.dll"}) {
        QFile file(dir.filePath(QStringLiteral("Game_Data/Managed/") + name));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("managed");
    }
    CoreController core;
    core.m_libraryStore.upsertGame(game);
    core.m_library.setGames({game});
    const auto details = [&] { return core.catalogFacade()->entryDetails(game.id); };
    auto* library = core.libraryFacade();
    library->setGameCompatibilityMode(game.id, "uc-online2");
    QCOMPARE(details().value("compatibilityMode").toString(), QStringLiteral("uc-online2"));
    const auto plugin = install.filePath(".sprout-uc-online2-plugins/photon_universal.dll");
    const auto ini = install.filePath("union-crax.ini");
    const auto readIni = [&] {
        QFile file(ini);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    };
    QVERIFY(details().value("ucPhotonConfigAvailable").toBool());
    QVERIFY(details().value("ucPhotonConfigComplete").toBool());
    QVERIFY(details().value("ucPhotonPluginPresent").toBool());
    QVERIFY(QFileInfo::exists(plugin));
    QVERIFY(details().value("ucPhotonConfig").toMap().contains("realtimeAppId"));
    QCOMPARE(details().value("ucPhotonAuthUrl").toString(),
             QStringLiteral("https://photon.lukewarmsodas.workers.dev"));
    QVERIFY(readIni().endsWith("[Realtime]\nLocalMode=1\n"));
    QCOMPARE(details().value("ucPhotonConfig").toMap().value("mode").toString(), QStringLiteral("automatic"));

    QVERIFY(library->setGameUcSettings(game.id, {
        {"photon", true}, {"realtimeAppId", "11111111-1111-4111-8111-111111111111"}, {"voiceAppId", "22222222-1111-4111-8111-222222222222"},
        {"fusionAppId", ""}, {"nickname", "Nick"}, {"keepGameApp", false}, {"verboseLog", true},
    }));
    const auto configured = details();
    QVERIFY(configured.value("ucPhotonConfigComplete").toBool());
    QVERIFY(configured.value("ucPhotonPluginPresent").toBool());
    QVERIFY(QFileInfo::exists(plugin));
    const QVariantMap stored = configured.value("ucPhotonConfig").toMap();
    QCOMPARE(stored.value("realtimeAppId").toString(), QStringLiteral("11111111-1111-4111-8111-111111111111"));
    QCOMPARE(stored.value("voiceAppId").toString(), QStringLiteral("22222222-1111-4111-8111-222222222222"));
    QCOMPARE(stored.value("nickname").toString(), QStringLiteral("Nick"));
    QVERIFY(stored.value("verboseLog").toBool());
    QVERIFY(!core.m_library.gameInfo(game.id).contains("ucPhotonConfig"));
    QCOMPARE(core.m_libraryStore.gameById(game.id)->ucPhotonConfig.realtimeAppId,
             QStringLiteral("11111111-1111-4111-8111-111111111111"));
    QVERIFY(readIni().endsWith("[Realtime]\nPhotonAppIdRealtime=11111111-1111-4111-8111-111111111111\n"
                               "PhotonAppIdVoice=22222222-1111-4111-8111-222222222222\nNickname=Nick\n"
                               "ForcedAuthType=0\nVerboseLog=1\n"));
    QVERIFY(!readIni().contains("[EOS]"));
    const auto cloudIni = readIni();
    QVariantMap local = stored;
    local.insert("photon", true);
    local.insert("mode", "local");
    QVERIFY(library->setGameUcSettings(game.id, local));
    QVERIFY(readIni().contains("LocalMode=1\n"));
    QVERIFY(!readIni().contains("PhotonAppIdRealtime="));
    QCOMPARE(details().value("ucPhotonConfig").toMap().value("realtimeAppId").toString(),
             QStringLiteral("11111111-1111-4111-8111-111111111111"));
    local.insert("mode", "cloud");
    QVERIFY(library->setGameUcSettings(game.id, local));
    QCOMPARE(readIni(), cloudIni);

    const auto before = readIni();
    QVERIFY(!library->setGameUcSettings(game.id, {
        {"photon", true}, {"voiceAppId", "bad-guid"},
    }));
    QCOMPARE(readIni(), before);

    // A directory in place of the plugin blocks repair. Neither the generated
    // INI nor the library should accept new settings on failure.
    QVERIFY(QFile::remove(plugin));
    QVERIFY(QDir().mkdir(plugin));
    QVERIFY(!library->setGameUcSettings(game.id, {
        {"photon", true}, {"nickname", "Unapplied"},
    }));
    QCOMPARE(readIni(), before);
    QCOMPARE(core.m_libraryStore.gameById(game.id)->ucPhotonConfig.nickname, QStringLiteral("Nick"));
    QVERIFY(QDir().rmdir(plugin));

    QVERIFY(!library->setGameUcSettings(game.id, {
        {"photon", true}, {"realtimeAppId", QString(64, QLatin1Char('x'))},
    }));
    QCOMPARE(readIni(), before);

    QVERIFY(library->setGameUcSettings(game.id, {
        {"photon", true}, {"keepGameApp", true}, {"verboseLog", false},
    }));
    QVERIFY(readIni().endsWith("[Realtime]\nKeepGameApp=1\n"));
    QVERIFY(details().value("ucPhotonConfigComplete").toBool());
    QVERIFY(QFileInfo::exists(plugin));

    library->setGameCompatibilityMode(game.id, "original");
    QVERIFY(!QFileInfo::exists(plugin));
    QVERIFY(!QFileInfo::exists(install.filePath(".sprout-uc-online2-plugins")));
    QVERIFY(!QFileInfo::exists(ini));
    QVERIFY(!details().value("ucPhotonConfigAvailable").toBool());

    const QString libraryPath = install.filePath("library.json");
    {
        LibraryStore store(libraryPath);
        LibraryGame persisted;
        persisted.id = "persist";
        persisted.title = "Persist";
        persisted.installPath = install.path();
        persisted.ucPhotonConfig.realtimeAppId = " 11111111-1111-4111-8111-111111111111 ";
        persisted.ucPhotonConfig.fusionAppId = "33333333-1111-4111-8111-333333333333";
        persisted.ucPhotonConfig.keepGameApp = true;
        store.upsertGame(persisted);
        store.flush();
    }
    LibraryStore loaded(libraryPath);
    loaded.load();
    const auto* persisted = loaded.gameById("persist");
    QVERIFY(persisted);
    QCOMPARE(persisted->ucPhotonConfig.realtimeAppId, QStringLiteral("11111111-1111-4111-8111-111111111111"));
    QCOMPARE(persisted->ucPhotonConfig.fusionAppId, QStringLiteral("33333333-1111-4111-8111-333333333333"));
    QVERIFY(persisted->ucPhotonConfig.keepGameApp);
    QCOMPARE(persisted->ucPhotonConfig.mode.value(), UcPhotonMode::KeepGameApp);
}

void CoreFlowTests::setExecutableByName()
{
    QFETCH(QString, typed);
    QFETCH(QString, expected);
    QFETCH(bool, notice);
    QTemporaryDir install;
    QVERIFY(install.isValid());
    createFiles(QDir(install.path()), {"Game.exe", "bin/Old.exe", "bin/Win64/Shipping.exe",
                                       "bin/Twice.exe", "a/b/Twice.exe"});
    CoreController controller;
    LibraryGame game;
    game.id = "executable-name";
    game.title = "Fixture";
    game.installPath = install.path();
    game.executableOverride = install.filePath("bin/Old.exe");
    controller.m_libraryStore.upsertGame(game);
    const int notices = controller.userNoticeSerial();

    controller.libraryFacade()->setGameExecutableOverride(
        game.id, typed.contains("%1") ? typed.arg(install.path()) : typed);

    QCOMPARE(controller.m_libraryStore.gameById(game.id)->executableOverride,
             expected.isEmpty() ? QString() : install.filePath(expected));
    QCOMPARE(controller.userNoticeSerial() > notices, notice);
    // Not playable is what brings the Install button back.
    QVERIFY(controller.libraryFacade()->isEntryPlayable(game.id));
}

void CoreFlowTests::savedExecutableNameIsRepaired()
{
    QTemporaryDir install;
    QVERIFY(install.isValid());
    createFiles(QDir(install.path()), {"bin/Game.exe"});
    CoreController controller;
    LibraryGame game;
    game.title = "Fixture";
    game.installPath = install.path();
    game.id = "saved-name";
    game.executableOverride = "Game.exe";
    controller.m_libraryStore.upsertGame(game);
    game.id = "saved-unknown-name";
    game.executableOverride = "Nope.exe";
    controller.m_libraryStore.upsertGame(game);
    game.id = "saved-name-drive-missing";
    game.installPath = install.filePath("not-mounted");
    controller.m_libraryStore.upsertGame(game);

    controller.libraryFacade()->syncLibraryFromStore();

    const auto saved = [&](const char* id) {
        return controller.m_libraryStore.gameById(id)->executableOverride;
    };
    QCOMPARE(saved("saved-name"), install.filePath("bin/Game.exe"));
    QCOMPARE(saved("saved-unknown-name"), QString());
    QCOMPARE(saved("saved-name-drive-missing"), QStringLiteral("Nope.exe"));
    QVERIFY(controller.libraryFacade()->isEntryPlayable("saved-name"));
    QVERIFY(controller.libraryFacade()->isEntryPlayable("saved-unknown-name"));
}

void CoreFlowTests::detailsUseStoredLaunchOption_data()
{
    QTest::addColumn<QString>("selectedName");
    QTest::addColumn<bool>("selectedExists");
    QTest::addColumn<bool>("expectSelected");
    QTest::newRow("selected executable exists") << "Alternative.bin" << true << true;
    QTest::newRow("selected executable missing") << "Alternative.bin" << false << false;
    // Play never runs excluded helpers such as dowser.exe, so details must not name one.
    QTest::newRow("selected executable excluded") << "dowser.exe" << true << false;
}

void CoreFlowTests::detailsUseStoredLaunchOption()
{
    QFETCH(QString, selectedName);
    QFETCH(bool, selectedExists);
    QFETCH(bool, expectSelected);
    QTemporaryDir install;
    QVERIFY(install.isValid());
    QFile scanned(install.filePath("Game.exe"));
    QVERIFY(scanned.open(QIODevice::WriteOnly));
    scanned.close();
    QFile selected(install.filePath(selectedName));
    if (selectedExists) {
        QVERIFY(selected.open(QIODevice::WriteOnly));
        selected.close();
    }
    LibraryGame game;
    game.id = "stored-launch-option-game";
    game.title = "Game";
    game.installPath = install.path();
    GameLaunchOption option;
    option.id = "alternate";
    option.executable = selected.fileName();
    game.launchOptions = {option};
    game.selectedLaunchOptionId = option.id;

    CoreController core;
    core.m_libraryStore.upsertGame(game);
    core.m_library.setGames({game});
    const QString expected = expectSelected ? selected.fileName() : scanned.fileName();
    if (selectedExists == expectSelected) {
        const auto launch = core.m_launchController->buildLaunchInfo(game);
        QVERIFY(launch);
        QCOMPARE(launch->executable, expected);
    }
    const QVariantMap details = core.catalogFacade()->entryDetails(game.id);
    QCOMPARE(details.value("defaultExecutable").toString(), expected);
    QCOMPARE(details.value("defaultExecutableName").toString(), QFileInfo(expected).fileName());
}

void CoreFlowTests::detailsUsePluginLaunchOption_data()
{
    QTest::addColumn<QString>("fixture");
    QTest::addColumn<QString>("selectedId");
    QTest::addColumn<QStringList>("files");
    QTest::addColumn<QString>("expectedName");
    QTest::newRow("selected beats default even for an excluded name")
        << "options" << "selected" << QStringList{"dowser.exe", "PluginDefault.bin", "PluginInfo.bin"}
        << "dowser.exe";
    QTest::newRow("default beats first")
        << "options" << "selected" << QStringList{"PluginFirst.bin", "PluginDefault.bin", "PluginInfo.bin"}
        << "PluginDefault.bin";
    QTest::newRow("selected first beats default")
        << "options" << "first" << QStringList{"PluginFirst.bin", "PluginDefault.bin"} << "PluginFirst.bin";
    QTest::newRow("first when default is missing")
        << "options" << "" << QStringList{"PluginFirst.bin", "PluginInfo.bin"} << "PluginFirst.bin";
    QTest::newRow("launch info when neither default nor first exists")
        << "options" << "" << QStringList{"dowser.exe", "PluginInfo.bin"} << "PluginInfo.bin";
    QTest::newRow("launch info beats persisted even with no plugin options")
        << "empty" << "stored" << QStringList{"PluginInfo.bin"} << "PluginInfo.bin";
    QTest::newRow("no options permits persisted selection")
        << "empty" << "stored" << QStringList{} << "Stored.bin";
    QTest::newRow("unusable options suppress persisted selection but allow marker")
        << "options" << "stored" << QStringList{} << "Marker.bin";
    QTest::newRow("excluded launch info falls through")
        << "excluded" << "stored" << QStringList{"dowser.exe"} << "Marker.bin";
}

void CoreFlowTests::detailsUsePluginLaunchOption()
{
    QFETCH(QString, fixture);
    QFETCH(QString, selectedId);
    QFETCH(QStringList, files);
    QFETCH(QString, expectedName);
    QTemporaryDir install;
    QVERIFY(install.isValid());
    for (const QString& name : files + QStringList{"Stored.bin", "Marker.bin"}) {
        QFile file(install.filePath(name));
        QVERIFY(file.open(QIODevice::WriteOnly));
    }
    QFile marker(install.filePath(".arachnel-steamidra"));
    QVERIFY(marker.open(QIODevice::WriteOnly));
    const QJsonArray options{QJsonObject{{"id", "marker"}, {"path", install.filePath("Marker.bin")}}};
    QVERIFY(marker.write(QJsonDocument(QJsonObject{{"launchOptions", options}}).toJson()) > 0);
    marker.close();

    const QString pluginsRoot = PluginHost::writablePluginsDir();
    QVERIFY(QDir().mkpath(pluginsRoot));
    QTemporaryDir pluginDir(QDir(pluginsRoot).filePath("launch-options-test-XXXXXX"));
    QVERIFY(pluginDir.isValid());
    CoreController core;
    const QString pluginPath = QStringLiteral(CORE_FLOW_TEST_PLUGIN);
    QVERIFY(QFile::copy(pluginPath, pluginDir.filePath(QFileInfo(pluginPath).fileName())));
    QFile manifest(pluginDir.filePath("plugin.json"));
    QVERIFY(manifest.open(QIODevice::WriteOnly));
    const QByteArray manifestJson =
        R"({"id":"boundary-test","name":"Boundary Test","library":"core_flow_test_plugin","apiVersion":4})";
    QCOMPARE(manifest.write(manifestJson), manifestJson.size());
    manifest.close();
    core.m_pluginHost->scan();
    QVERIFY2(core.m_pluginHost->hasPlugin("boundary-test"),
             qPrintable(core.m_pluginHost->lastLoadRejectReason()));

    LibraryGame game;
    game.id = "plugin-launch-option-" + fixture;
    game.title = "Plugin launch fixture";
    game.sourceId = "boundary-test";
    game.installPath = install.path();
    game.selectedLaunchOptionId = selectedId;
    GameLaunchOption stored;
    stored.id = "stored";
    stored.executable = install.filePath("Stored.bin");
    game.launchOptions = {stored};
    core.m_libraryStore.upsertGame(game);
    core.m_library.setGames({game});

    const QVariantMap details = core.catalogFacade()->entryDetails(game.id);
    QCOMPARE(details.value("defaultExecutable").toString(), install.filePath(expectedName));
    QCOMPARE(details.value("defaultExecutableName").toString(), expectedName);
}

void CoreFlowTests::detailsUseMarkerLaunchOption_data()
{
    QTest::addColumn<QString>("markerKind");
    QTest::addColumn<QString>("selectedId");
    QTest::addColumn<QString>("expectedName");
    QTest::newRow("persisted beats marker") << "defaults" << "stored" << "Stored.bin";
    QTest::newRow("selected wins before later defaults") << "defaults" << "first" << "First.bin";
    QTest::newRow("selected wins after defaults") << "defaults" << "legacy" << "Legacy.bin";
    QTest::newRow("last valid default wins") << "defaults" << "" << "LastDefault.bin";
    QTest::newRow("first valid option without a default") << "options" << "missing" << "First.bin";
    QTest::newRow("invalid or excluded options fall back to tree") << "invalid-options" << "excluded" << "Game.exe";
    QTest::newRow("malformed marker falls back to tree") << "malformed" << "" << "Game.exe";
    QTest::newRow("marker path is a directory") << "directory" << "" << "Game.exe";
    QTest::newRow("no marker falls back to tree") << "absent" << "" << "Game.exe";
}

void CoreFlowTests::detailsUseMarkerLaunchOption()
{
    QFETCH(QString, markerKind);
    QFETCH(QString, selectedId);
    QFETCH(QString, expectedName);
    QTemporaryDir install;
    QVERIFY(install.isValid());
    for (const QString& name : {"Game.exe", "Stored.bin", "First.bin", "Default.bin",
                                "LastDefault.bin", "Legacy.bin", "dowser.exe"}) {
        QFile file(install.filePath(name));
        QVERIFY(file.open(QIODevice::WriteOnly));
    }
    const QString markerPath = install.filePath(".arachnel-steamidra");
    if (markerKind == "directory") {
        QVERIFY(QDir().mkdir(markerPath));
    } else if (markerKind != "absent") {
        QFile marker(markerPath);
        QVERIFY(marker.open(QIODevice::WriteOnly));
        if (markerKind == "malformed") {
            QVERIFY(marker.write("{") > 0);
        } else {
            QJsonArray options{
                42,
                QJsonObject{{"id", "empty"}},
                QJsonObject{{"id", "missing"}, {"path", install.filePath("Missing.bin")}, {"isDefault", true}},
                QJsonObject{{"id", "excluded"}, {"path", install.filePath("dowser.exe")}, {"isDefault", true}},
            };
            if (markerKind != "invalid-options") {
                const bool defaults = markerKind == "defaults";
                options.append(QJsonObject{{"id", "first"}, {"path", install.filePath("First.bin")},
                                           {"executable", install.filePath("Legacy.bin")}});
                options.append(QJsonObject{{"id", "default"}, {"path", install.filePath("Default.bin")},
                                           {"isDefault", defaults}});
                options.append(QJsonObject{{"id", "last"}, {"path", install.filePath("LastDefault.bin")},
                                           {"isDefault", defaults}});
                options.append(QJsonObject{{"id", "legacy"}, {"executable", install.filePath("Legacy.bin")}});
            }
            QVERIFY(marker.write(QJsonDocument(QJsonObject{{"launchOptions", options}}).toJson()) > 0);
        }
    }

    LibraryGame game;
    game.id = "marker-launch-option-game";
    game.title = "Game";
    game.installPath = install.path();
    game.selectedLaunchOptionId = selectedId;
    GameLaunchOption stored;
    stored.id = "stored";
    stored.executable = install.filePath("Stored.bin");
    game.launchOptions = {stored};
    CoreController core;
    core.m_libraryStore.upsertGame(game);
    core.m_library.setGames({game});

    const QVariantMap details = core.catalogFacade()->entryDetails(game.id);
    QCOMPARE(details.value("defaultExecutable").toString(), install.filePath(expectedName));
    QCOMPARE(details.value("defaultExecutableName").toString(), expectedName);
}

void CoreFlowTests::detailsEnrichMedia()
{
    const QDir appData(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation));
    QVERIFY(QDir().mkpath(appData.absolutePath()));
    QFile cache(appData.filePath("metadata-cache.json"));
    QVERIFY(cache.open(QIODevice::WriteOnly | QIODevice::NewOnly));
    const QByteArray metadataJson = R"({
        "_version": 2,
        "Details fixture": {
            "description": "Cached description",
            "steamAppId": "12345",
            "genres": "Adventure, Single-player, Steam Cloud",
            "screenshotUrls": ["https://cache.example/shot.jpg"],
            "trailerUrl": "https://cache.example/trailer.mp4",
            "trailerThumbnailUrl": "https://cache.example/trailer.jpg"
        }
    })";
    QCOMPARE(cache.write(metadataJson), metadataJson.size());
    cache.close();
    CoreController core;
    QVERIFY(cache.remove());

    CatalogEntry entry;
    entry.id = "details-media-game";
    entry.title = "Catalog title";
    entry.sourceId = "freetp";
    entry.description = "Catalog description";
    entry.coverUrl = "https://catalog.example/cover.jpg";
    entry.sizeLabel = "5 GB";
    entry.sourcePageUrl = "https://catalog.example/game";
    entry.steamAppId = "12345";
    entry.version = "Catalog version";
    entry.uploadDate = "2026-01-02";
    entry.installKind = InstallKind::BundledFix;
    entry.genreBits = genreBitsFromTokens({"Action"});
    entry.screenshotUrls = {"https://catalog.example/shot.jpg"};
    entry.trailerUrl = "https://catalog.example/trailer.mp4";
    entry.trailerThumbnailUrl = "https://catalog.example/trailer.jpg";
    core.m_catalogCache = {entry};
    core.m_catalogIdToCacheIndex.insert(entry.id, 0);

    const QVariantMap catalog = core.catalogFacade()->entryDetails(entry.id);
    QCOMPARE(catalog.value("title").toString(), entry.title);
    QCOMPARE(catalog.value("sourceWebsiteUrl").toString(), QString("https://freetp.org/"));
    QCOMPARE(catalog.value("steamStoreUrl").toString(), QString("https://store.steampowered.com/app/12345/"));

    LibraryGame game;
    game.id = entry.id;
    game.title = "Details fixture";
    game.sourceId = "freetp";
    game.version = "Installed version";
    game.installKind = InstallKind::PortableArchive;
    game.description = "Library description";
    game.genres = "Library genres";
    core.m_library.setGames({game});
    const QVariantMap merged = core.catalogFacade()->entryDetails(game.id);
    QCOMPARE(merged.value("playModeMask").toInt(), int(kPlayModeSingle));
    core.m_catalogCache[0].playModeMask = kPlayModeCoop;
    QCOMPARE(core.catalogFacade()->entryDetails(game.id).value("playModeMask").toInt(),
             int(kPlayModeSingle | kPlayModeCoop));
    QCOMPARE(merged.value("title").toString(), game.title);
    QCOMPARE(merged.value("version").toString(), game.version);
    QCOMPARE(merged.value("description").toString(), game.description);
    QCOMPARE(merged.value("genres").toString(), game.genres);
    QCOMPARE(merged.value("installKind").toInt(), static_cast<int>(game.installKind));
    QCOMPARE(merged.value("installKindLabel").toString(), installKindLabel(game.installKind));
    for (const QString& key : {"coverUrl", "sizeLabel", "uploadDate", "sourcePageUrl", "steamAppId",
                               "screenshotUrls", "trailerUrl", "trailerThumbnailUrl"}) {
        QVERIFY2(catalog.contains(key), qPrintable(key));
        QCOMPARE(merged.value(key), catalog.value(key));
    }

    game.description.clear();
    game.genres.clear();
    core.m_library.setGames({game});
    const QVariantMap catalogFallback = core.catalogFacade()->entryDetails(game.id);
    QCOMPARE(catalogFallback.value("description").toString(), entry.description);
    QCOMPARE(catalogFallback.value("genres").toString(), QString("Action"));

    game.id = "details-metadata-only-game";
    core.m_library.setGames({game});
    const QVariantMap metadata = core.catalogFacade()->entryDetails(game.id);
    QCOMPARE(metadata.value("description").toString(), QString("Cached description"));
    QCOMPARE(metadata.value("screenshotUrls").toStringList(), QStringList{"https://cache.example/shot.jpg"});
    QCOMPARE(metadata.value("trailerUrl").toString(), QString("https://cache.example/trailer.mp4"));
    QCOMPARE(metadata.value("trailerThumbnailUrl").toString(), QString("https://cache.example/trailer.jpg"));
    QVERIFY(!metadata.contains("steamStoreUrl"));
    QVERIFY(!metadata.contains("addonCount"));

    game.id = "steam-12345";
    game.title = "Renamed game";
    core.m_libraryStore.upsertGame(game);
    core.m_library.setGames({game});
    QCOMPARE(core.catalogFacade()->entryDetails(game.id).value("playModeMask").toInt(), int(kPlayModeSingle));
    game.genres = "Adventure, Online Co-op";
    core.m_library.setGames({game});
    QVERIFY(core.catalogFacade()->entryDetails(game.id).value("playModeMask").toInt() & kPlayModeCoop);
    game.id = "steam-99999";
    game.title = "Details fixture";
    game.genres.clear();
    core.m_libraryStore.upsertGame(game);
    core.m_library.setGames({game});
    QCOMPARE(core.catalogFacade()->entryDetails(game.id).value("playModeMask").toInt(), 0);

    const QVariantMap unknown = core.catalogFacade()->entryDetails("details-unknown-game");
    QVERIFY(!unknown.contains("title"));
    QVERIFY(!unknown.contains("description"));
    QVERIFY(!unknown.contains("screenshotUrls"));
    QVERIFY(!unknown.contains("downloadPath"));
    QVERIFY(unknown.contains("sourceWebsiteUrl"));
    QCOMPARE(unknown.value("installed"), QVariant(false));
}

void CoreFlowTests::detailsCountCatalogAddons_data()
{
    QTest::addColumn<QString>("sourceId");
    QTest::addColumn<bool>("hasValidSteamAddons");
    QTest::addColumn<int>("relayCount");
    QTest::addColumn<int>("expectedCount");
    QTest::newRow("other sources count all addons") << "freetp" << true << 9 << 4;
    QTest::newRow("steamidra counts only store DLC and addons") << "steamidra" << true << 9 << 2;
    QTest::newRow("steamidra falls back to relay count") << "steamidra" << false << 9 << 9;
    QTest::newRow("steamidra with no selectable addons") << "steamidra" << false << 0 << 0;
}

void CoreFlowTests::detailsCountCatalogAddons()
{
    QFETCH(QString, sourceId);
    QFETCH(bool, hasValidSteamAddons);
    QFETCH(int, relayCount);
    QFETCH(int, expectedCount);
    CatalogEntry entry;
    entry.id = "details-addons-game";
    entry.sourceId = sourceId;
    entry.dlcCount = relayCount;
    entry.hasWorkshop = true;
    entry.hasDrm = true;
    entry.genreBits = genreBitsFromTokens({"Action"});
    CatalogComponent nonStore;
    nonStore.id = "steam-123-fix.zip";
    CatalogComponent wrongKind;
    wrongKind.id = "steam-124";
    wrongKind.kind = CatalogItemKind::Game;
    entry.addons = {nonStore, wrongKind};
    if (hasValidSteamAddons) {
        CatalogComponent dlc;
        dlc.id = "steam-125";
        CatalogComponent addon;
        addon.id = "steam-126";
        addon.kind = CatalogItemKind::Addon;
        entry.addons.append(dlc);
        entry.addons.append(addon);
    }

    CoreController core;
    core.m_catalogCache = {entry};
    core.m_catalogIdToCacheIndex.insert(entry.id, 0);
    // Exercise the catalog hook independently of the catalog model's map.
    core.m_catalog.bindSource(nullptr);
    core.m_catalog.setExtraEntryLookup({});
    LibraryGame game;
    game.id = entry.id;
    game.title = "Add-on fixture";
    core.m_library.setGames({game});
    const QVariantMap details = core.catalogFacade()->entryDetails(game.id);
    QCOMPARE(details.value("addonCount").toInt(), expectedCount);
    QCOMPARE(details.value("hasAddons"), QVariant(expectedCount > 0));
    QCOMPARE(details.value("hasWorkshop"), QVariant(true));
    QCOMPARE(details.value("hasDrm"), QVariant(true));
    QCOMPARE(details.value("genres").toString(), QString("Action"));
}

void CoreFlowTests::detailsReportInstallState_data()
{
    QTest::addColumn<QString>("state");
    QTest::addColumn<int>("installKind");
    QTest::addColumn<bool>("hasFix");
    QTest::addColumn<bool>("fixRelevant");
    QTest::newRow("playable and plain") << "playable" << int(InstallKind::PortableArchive) << false << false;
    QTest::newRow("playable with on-disk fix") << "playable" << int(InstallKind::PortableArchive) << true << true;
    QTest::newRow("missing install with bundled fix") << "missing" << int(InstallKind::BundledFix) << false << true;
    QTest::newRow("empty install path with downloadable fix") << "unset" << int(InstallKind::FixDownload) << false << true;
}

void CoreFlowTests::detailsReportInstallState()
{
    QFETCH(QString, state);
    QFETCH(int, installKind);
    QFETCH(bool, hasFix);
    QFETCH(bool, fixRelevant);
    QTemporaryDir files;
    QVERIFY(files.isValid());
    LibraryGame game;
    game.id = "details-install-state-game";
    game.title = "Game";
    game.installKind = static_cast<InstallKind>(installKind);
    if (state != "unset")
        game.installPath = files.filePath("game");
    const bool playable = state == "playable";
    const QString executableName = "Game.exe";
    const QString executablePath = QDir(game.installPath).filePath(executableName);
    if (playable) {
        QVERIFY(QDir().mkpath(game.installPath));
        for (const QString& name : {"Game.exe", "Game.exe.steamstub-bak"}) {
            QFile file(QDir(game.installPath).filePath(name));
            QVERIFY(file.open(QIODevice::WriteOnly));
        }
        game.downloadPath = files.filePath("library-download");
    }
    if (hasFix) {
        QFile fix(QDir(game.installPath).filePath("OnlineFix.ini"));
        QVERIFY(fix.open(QIODevice::WriteOnly));
    }
    CoreController core;
    core.m_libraryStore.upsertGame(game);
    core.m_library.setGames({game});
    JobEntry job;
    job.id = "details-install-state-job";
    job.entryId = game.id;
    job.status = "completed";
    job.savePath = files.filePath("job-download");
    core.m_jobStore.upsertJob(job);

    const QVariantMap details = core.catalogFacade()->entryDetails(game.id);
    QCOMPARE(details.value("downloadPath").toString(), playable ? game.downloadPath : job.savePath);
    QCOMPARE(details.value("installed"), QVariant(playable));
    QCOMPARE(details.value("installUnavailable"), QVariant(state == "missing"));
    QCOMPARE(details.value("onlineFixPresent"), QVariant(hasFix));
    QCOMPARE(details.value("onlineFixRelevant"), QVariant(fixRelevant));
    QCOMPARE(details.value("onlineFixPackageBackup"), QVariant(false));
    QCOMPARE(details.value("unsteamPresent"), QVariant(false));
    QCOMPARE(details.value("steamlessApplied"), QVariant(playable));
    if (playable) {
        QCOMPARE(details.value("defaultExecutable").toString(), executablePath);
        QCOMPARE(details.value("defaultExecutableName").toString(), executableName);
    } else {
        QVERIFY(!details.contains("defaultExecutable"));
        QVERIFY(!details.contains("defaultExecutableName"));
    }
}

void CoreFlowTests::detailsWithOptionalServicesAbsent()
{
    QTemporaryDir install;
    QVERIFY(install.isValid());
    LibraryGame game;
    game.id = "details-no-services-game";
    game.title = "Bare install";
    game.installPath = install.path();
    LibraryModel library;
    library.setGames({game});
    CatalogModel catalog;
    LibraryStore store;
    store.upsertGame(game);
    JobStore jobs;
    LibraryController controller(&library, &catalog, &store, &jobs, nullptr, nullptr, nullptr, {});

    const QVariantMap details = controller.entryDetails(game.id);
    QCOMPARE(details.value("title").toString(), game.title);
    QCOMPARE(details.value("installed"), QVariant(false));
    QCOMPARE(details.value("installUnavailable"), QVariant(false));
    QVERIFY(details.value("downloadPath").toString().isEmpty());
    QVERIFY(!details.contains("sourceWebsiteUrl"));
    QVERIFY(!details.contains("screenshotUrls"));
    QVERIFY(!details.contains("defaultExecutable"));
    QVERIFY(!details.contains("defaultExecutableName"));
}

void CoreFlowTests::clearRunning_data()
{
    QTest::addColumn<int>("exitCode");
    QTest::addColumn<bool>("sawGame");
    QTest::addColumn<bool>("userStopped");
    QTest::addColumn<bool>("suppress");
    QTest::addColumn<bool>("captureCrash");
    QTest::addColumn<bool>("fallback");
    QTest::addColumn<bool>("cleanQuit");
    QTest::newRow("clean exit") << 0 << true << false << false << false << false << true;
    QTest::newRow("exit before game seen") << 0 << false << false << false << false << false << false;
    QTest::newRow("user stop") << -1 << true << true << true << false << false << true;
    QTest::newRow("crash in capture") << 0 << true << true << false << true << false << false;
    QTest::newRow("early Online Fix exit") << 1 << true << false << false << false << true << false;
    // A Windows crash status arrives negative and is logged in hex. During a user stop it
    // still counts as a clean quit: stopping a game can end it with any code.
    QTest::newRow("signed Windows crash code") << static_cast<int>(0xC0000005u)
        << true << true << false << false << false << true;
    // Suppression hides the session-end prompt only; the launch log keeps the quick-exit line.
    QTest::newRow("suppressed prompt") << 1 << true << false << true << false << false << false;
}

void CoreFlowTests::clearRunning()
{
    QFETCH(int, exitCode);
    QFETCH(bool, sawGame);
    QFETCH(bool, userStopped);
    QFETCH(bool, suppress);
    QFETCH(bool, captureCrash);
    QFETCH(bool, fallback);
    QFETCH(bool, cleanQuit);
    QStringList events;
    LibraryGame game;
    game.id = QStringLiteral("clear-running-%1").arg(QString::fromLatin1(QTest::currentDataTag()));
    qint64 credited = -1;
    LaunchController::Hooks hooks;
    hooks.playtimeProgress = [&](const QString& id, qint64 delta, qint64 total, bool ended) {
        QCOMPARE(id, game.id);
        QVERIFY(ended);
        QCOMPARE(delta, total);
        credited = total;
        events.append("playtime");
    };
    hooks.setOnlineFixEnabled = [&](const QString& id, bool enabled) {
        QCOMPARE(id, game.id);
        QVERIFY(!enabled);
        events.append("fallback");
    };
    LaunchController controller(nullptr, nullptr, nullptr, nullptr, nullptr, std::move(hooks));
    QSignalSpy ended(&controller, &LaunchController::launchSessionEnded);
    controller.markRunning(game, 0, fallback, {});
    controller.m_sawGameExecutable = sawGame;
    controller.m_userStopped = userStopped;
    if (captureCrash) {
        QFile capture(controller.launchLogFilePath());
        QVERIFY(QDir().mkpath(QFileInfo(capture).absolutePath()));
        QVERIFY(capture.open(QIODevice::WriteOnly));
        QCOMPARE(capture.write("Fatal error"), 11);
    }
    connect(&controller, &LaunchController::runningGameChanged, this, [&] {
        QVERIFY(!controller.gameRunning());
        QVERIFY(!controller.m_timer->isActive());
        events.append("changed");
    });
    connect(&controller, &LaunchController::launchSessionEnded, this, [&] { events.append("ended"); });

    QTest::qSleep(10); // Make credited playtime distinguishable from discarded playtime.
    controller.clearRunning(true, suppress, exitCode);
    controller.clearRunning(true, suppress, exitCode);
    QCOMPARE(events, (QStringList{"playtime", "changed", "ended"}));
    QCOMPARE(ended.size(), 1);
    const auto result = ended.first();
    QCOMPARE(result.at(0).toString(), game.id);
    QVERIFY(result.at(1).toLongLong() > 0);
    QCOMPARE(credited, cleanQuit ? result.at(1).toLongLong() : 0);
    QCOMPARE(result.at(2).toBool(), suppress || fallback || cleanQuit);
    QCOMPARE(controller.m_launchLogLines.contains("Stopped by the user"), cleanQuit);
    QCOMPARE(controller.m_launchLogLines.join('\n').contains("Exited quickly."), !cleanQuit);
    if (exitCode == -1)
        QVERIFY(controller.m_launchLogLines.contains("Game process exited (code n/a)"));
    else if (exitCode < 0)
        QVERIFY(controller.m_launchLogLines.contains("Game process exited (code 0xC0000005)"));
    if (fallback)
        QTRY_COMPARE(events.last(), QStringLiteral("fallback"));
}

void CoreFlowTests::pollRunningGame()
{
    LibraryGame game;
    game.id = "poll-running-test";
    LaunchController controller(nullptr, nullptr, nullptr, nullptr, nullptr, {});
    QSignalSpy ended(&controller, &LaunchController::launchSessionEnded);
    controller.pollRunningGame();
    QCOMPARE(ended.size(), 0);

    WineErrorWatchHints hints;
    const QFileInfo image(QCoreApplication::applicationFilePath());
    hints.installPath = image.absolutePath();
    hints.executableName = image.fileName();
    controller.markRunning(game, QCoreApplication::applicationPid(), true, hints);
    controller.m_timer->stop();
    const int fastInterval = controller.m_timer->interval();
    QFile capture(controller.launchLogFilePath());
    QVERIFY(QDir().mkpath(QFileInfo(capture).absolutePath()));
    QVERIFY(capture.open(QIODevice::WriteOnly));
    QCOMPARE(capture.write("prefix Self-protection "), 23);
    capture.close();
    controller.pollRunningGame();
    QVERIFY(controller.m_sawGameExecutable);
    QVERIFY(!controller.m_selfProtectionHandled);
    QCOMPARE(controller.m_selfProtectionScanOffset, 23);
    QVERIFY(capture.open(QIODevice::Append));
    QCOMPARE(capture.write("failed"), 6);
    capture.close();
    controller.pollRunningGame();
    QVERIFY(controller.m_selfProtectionHandled);
    QCOMPARE(controller.m_selfProtectionScanOffset, 29);
    QVERIFY(controller.gameRunning());
    QCOMPARE(ended.size(), 0);

    controller.m_onlineFixWatchUntil = QDateTime::currentDateTime().addSecs(-1);
    controller.pollRunningGame();
    QVERIFY(!controller.m_watchingOnlineFix);
    QVERIFY(controller.m_timer->interval() > fastInterval);
    QVERIFY(controller.gameRunning());

    constexpr int missingPid = std::numeric_limits<int>::max();
    controller.markRunning(game, missingPid, false, hints);
    controller.m_timer->stop();
    controller.pollRunningGame();
    QCoreApplication::processEvents();
    QCOMPARE(ended.size(), 0); // The matching game image outlives its wrapper.

    controller.markRunning(game, missingPid, false, {});
    controller.m_timer->stop();
    controller.pollRunningGame();
    QVERIFY(controller.gameRunning()); // Exit cleanup is queued, never inline.
    QTRY_COMPARE(ended.size(), 1);
    QVERIFY(!controller.gameRunning());
}
