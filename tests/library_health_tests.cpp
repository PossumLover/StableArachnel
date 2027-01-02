#include "library_health.h"
#include "refix_install.h"
#include "library_model.h"
#include "steam_api_mode.h"
#include "game_detection.h"
#include "online_fix_overlay.h"

#include <QCryptographicHash>
#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QFile>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QVariantMap>
#include <QtTest>

#if defined(Q_OS_WIN)
#include "steam_shortcut_service.h"
#include <windows.h>

// The overlay's Windows Steam discovery is unrelated to the on-disk health probe.
QString arachnel::core::findSteamInstallPath()
{
    return {};
}
#endif

using namespace arachnel::core;

namespace {

bool writeFile(const QString& path, const QByteArray& data)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
}

QByteArray peHeader()
{
    QByteArray header(0x46, '\0');
    header.replace(0, 2, "MZ");
    header[0x3c] = 0x40;
    header.replace(0x40, 6, QByteArray("PE\0\0\x64\x86", 6));
    return header;
}

QByteArray elfHeader()
{
    QByteArray header(18, '\0');
    header.replace(0, 4, "\x7f" "ELF");
    header[4] = 2;
    header[5] = 1;
    header[16] = 3;
    return header;
}

QVariantMap findIssue(const LibraryHealthResult& result, const QString& code)
{
    for (const auto& issue : result.issues) {
        const QVariantMap fields = issue.toMap();
        if (fields.value(QStringLiteral("code")).toString() == code)
            return fields;
    }
    return {};
}

bool hasIssue(const LibraryHealthResult& result, const QString& code, bool verify = true)
{
    const auto issue = findIssue(result, code);
    return !issue.isEmpty() && issue.value(QStringLiteral("verify")).toBool() == verify
        && !issue.contains(QStringLiteral("message"));
}

} // namespace

class LibraryHealthTests : public QObject {
    Q_OBJECT

private slots:
    void reFixDetection()
    {
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        LibraryGame game;
        game.id = "steam-123";
        game.installPath = folder.path();
        game.executableOverride = "Game.exe";
        const auto status = [&] { return inspectReFix(game).status; };
        using Status = ReFixInstall::Status;
        const QString config = folder.filePath("ReFix.ini");
        const QByteArray base = "[Steam]\nRealAppId=123\n[Online]\nMode=goldberg\n";
        QVERIFY(writeFile(folder.filePath("Game.exe"), peHeader()));
        QCOMPARE(status(), Status::Absent);
        QVERIFY(writeFile(config, base));
        QCOMPARE(status(), Status::Incomplete);
        QVERIFY(writeFile(folder.filePath("steam_api64.dll"), peHeader()));
        QVERIFY(writeFile(folder.filePath("winmm.dll"), {}));
        QCOMPARE(status(), Status::Unclear);
        QVERIFY(writeFile(folder.filePath("refix_steamhost64.exe"), {}));
        QCOMPARE(status(), Status::Unclear);
        QVERIFY(writeFile(folder.filePath("refix_steamlink64.dll"), {}));
        QCOMPARE(status(), Status::Mixed);
        QVERIFY(writeFile(config, base + "[SteamLink]\nEnabled=0\n"));
        QCOMPARE(status(), Status::Lan);
        game.steamAppId = "124";
        QCOMPARE(status(), Status::Conflict);
        game.steamAppId.clear();
        QVERIFY(writeFile(folder.filePath("OnlineFix64.dll"), {}));
        QCOMPARE(status(), Status::Conflict);
        QVERIFY(QFile::remove(folder.filePath("OnlineFix64.dll")));
        QVERIFY(writeFile(config, "[Online]\nMode=valve\n"));
        QCOMPARE(status(), Status::Unsupported);
        QVERIFY(QFile::remove(config));
        QCOMPARE(status(), Status::Absent);
    }

    void reFixNested()
    {
        QTemporaryDir folder;
        QDir root(folder.path());
        QVERIFY(root.mkpath("Engine/Binaries"));
        QVERIFY(root.mkpath("Game/Binaries/Win64"));
        QDir bin(root.filePath("Game/Binaries/Win64"));
        LibraryGame game;
        game.id = "steam-123";
        game.title = "Game";
        game.installPath = folder.path();
        QVERIFY(writeFile(bin.filePath("Game.exe"), peHeader()));
        QVERIFY(writeFile(bin.filePath("steam_api64.dll"), peHeader()));
        QVERIFY(writeFile(bin.filePath("ReFix.ini"), "[Steam]\nRealAppId=123\n[Online]\nMode=goldberg\n"));
        QVERIFY(inspectReFix(game).playable());
        QVERIFY(writeFile(bin.filePath("refixmod.exe"), peHeader()));
        QVERIFY(inspectReFix(game).playable());
        QVERIFY(writeFile(bin.filePath("Other.exe"), peHeader()));
        QVERIFY(!inspectReFix(game).playable());
        game.executableOverride = "Game/Binaries/Win64/Game.exe";
        QVERIFY(inspectReFix(game).playable());
        game.executableOverride = "Other.exe";
        QVERIFY(!inspectReFix(game).playable());
    }

    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
    }

    void missingInstallDiscardsCachedIssues()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        LibraryHealthResult cached;
        cached.input.installPath = root.filePath(QStringLiteral("missing"));
        cached.installMtime = QDateTime::currentDateTime();
        cached.issues.append(QVariantMap{{QStringLiteral("code"), QStringLiteral("wrong-size")}});
        const auto result = checkLibraryHealth(cached.input, cached);
        QCOMPARE(result.input, cached.input);
        QVERIFY(result.issues.isEmpty());
        QVERIFY(!result.installMtime.isValid());
    }

    void inventoryIssuesFollowLayoutIssuesAndCapStaleCount()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QDir dir(root.path());
        QVERIFY(writeFile(root.filePath(QStringLiteral("Game.x86_64")), elfHeader()));
        QVERIFY(dir.mkpath(QStringLiteral("Game/Binaries/Win64")));
        QVERIFY(dir.mkpath(QStringLiteral("Game/Content/Paks")));
        QVERIFY(writeFile(root.filePath(QStringLiteral("Game.exe")), peHeader()));
        QVERIFY(writeFile(root.filePath(QStringLiteral("Game/Binaries/Win64/OnlineFix64.dll")), {}));
        QVERIFY(writeFile(root.filePath(QStringLiteral("game.dat")), "x"));
        for (int i = 0; i < 4; ++i)
            QVERIFY(writeFile(root.filePath(QStringLiteral("Game/Content/Paks/extra%1.pak").arg(i)), {}));

        const QString inventory = root.filePath(QStringLiteral(".arachnel-steamidra-files"));
        const LibraryHealthInput input{root.path(), {}, QStringLiteral("Game.exe"), {}, {}};
        QVERIFY(writeFile(inventory, R"({"version":2,"depots":[{"files":[{"path":"game.dat","size":3}]}]})"));
        const auto withoutInventory = checkLibraryHealth(input);
        QCOMPARE(withoutInventory.issues.size(), 2);
        QVERIFY(hasIssue(withoutInventory, QStringLiteral("mixed-os")));
        QVERIFY(hasIssue(withoutInventory, QStringLiteral("online-fix-no-loader"), false));

        QVERIFY(writeFile(inventory, R"({"version":1,"depots":[{"files":[{"path":"game.dat","size":3}]}]})"));
        const auto result = checkLibraryHealth(input);
        QStringList codes;
        for (const auto& issue : result.issues)
            codes.append(issue.toMap().value(QStringLiteral("code")).toString());
        QCOMPARE(codes, (QStringList{QStringLiteral("mixed-os"), QStringLiteral("online-fix-no-loader"),
                                     QStringLiteral("wrong-size"), QStringLiteral("stale-paks")}));
        const auto stale = result.issues.last().toMap();
        QCOMPARE(stale.value(QStringLiteral("count")).toInt(), 3);
        QVERIFY(stale.value(QStringLiteral("minimum")).toBool());
    }

    // Missing files are not issues: the inventory also lists deselected DLC depots
    // and overlay DLLs Online Fix deletes.
    void inventoryIgnoresTopLevelPaksAndMissingFiles()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QVERIFY(QDir(root.path()).mkpath(QStringLiteral("Content/Paks")));
        QVERIFY(writeFile(root.filePath(QStringLiteral("Content/Paks/extra.pak")), {}));
        QVERIFY(writeFile(root.filePath(QStringLiteral(".arachnel-steamidra-files")),
                          R"({"version":1,"depots":[{"files":[{"path":"missing.dat","size":3},{"path":"Content/Paks/extra.pak","size":3,"dir":true}]}]})"));
        const auto result = checkLibraryHealth({root.path(), {}, {}, {}, {}});
        QVERIFY(result.inventoryMtime.isValid());
        QVERIFY(result.issues.isEmpty());
    }

    void offlineIdWithTerminator()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto exe = root.filePath("Game.exe");
        const auto dll = root.filePath("steam_api64.dll");
        const auto replacement = root.filePath("replacement.dll");
        const auto id = root.filePath("steam_appid.txt");
        QVERIFY(writeFile(exe, peHeader()));
        QVERIFY(writeFile(dll, peHeader()));
        QVERIFY(writeFile(replacement, peHeader() + "replacement"));
        QCOMPARE(changeSteamApiMode(root.path(), exe, "123", replacement, SteamApiMode::Offline), QString());
        QVERIFY(writeFile(id, QByteArray("123\n\0", 5)));
        QCOMPARE(activeSteamApiDll(root.path(), exe), dll);
        QVERIFY(writeFile(id, QByteArray("123\0x", 5)));
        QVERIFY(activeSteamApiDll(root.path(), exe).isEmpty());
    }

    void mixedOs()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString exe = root.filePath(QStringLiteral("Game.exe"));
        const QString code = QStringLiteral("mixed-os");
        const LibraryHealthInput input{root.path(), QStringLiteral("Game"), exe, {}, {}};
        QVERIFY(writeFile(exe, "not a PE image"));
        QVERIFY(QDir(root.path()).mkpath(QStringLiteral("Other/Game.app")));
        QVERIFY(!hasIssue(checkLibraryHealth(input), code));
        QVERIFY(writeFile(exe, peHeader()));
        QVERIFY(!hasIssue(checkLibraryHealth(input), code));
        QVERIFY(QDir(root.path()).mkpath(QStringLiteral("Game.app/Contents/MacOS")));
        QVERIFY(writeFile(root.filePath(QStringLiteral("UnityPlayer.so")), elfHeader()));
        QVERIFY(writeFile(root.filePath(QStringLiteral("UnityPlayer.dll")), {}));
        QVERIFY(writeFile(root.filePath(QStringLiteral("Game.so.1")), elfHeader()));
        QVERIFY(!hasIssue(checkLibraryHealth(input), code));

        QVERIFY(writeFile(root.filePath(QStringLiteral("Other/Launcher.exe")), peHeader()));
        QVERIFY(writeFile(root.filePath(QStringLiteral("Other/launcher")), elfHeader()));
        QVERIFY(hasIssue(checkLibraryHealth(input), code));

        QVERIFY(writeFile(root.filePath(QStringLiteral(".arachnel-steamidra")),
                          R"({"launch":{"type":"exe","path":"Game.exe"}})"));
        QVERIFY(hasIssue(checkLibraryHealth({root.path(), {}, {}, {}, {}}), code));
        QVERIFY(writeFile(root.filePath(QStringLiteral("Game.x86_64")), elfHeader()));
        QVERIFY(writeFile(root.filePath(QStringLiteral(".arachnel-steamidra")),
                          R"({"launch":{"type":"native","path":"Game.x86_64"}})"));
        QVERIFY(!hasIssue(checkLibraryHealth({root.path(), {}, {}, {}, {}}), code));
    }

    void storedLaunchOptions()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QVERIFY(writeFile(root.filePath(QStringLiteral("Game.exe")), peHeader()));
        QVERIFY(writeFile(root.filePath(QStringLiteral("Game.x86_64")), elfHeader()));
        const QString code = QStringLiteral("mixed-os");
        LibraryHealthInput input{root.path(), QStringLiteral("Game"), {}, {}, {}};
        const auto heuristic = checkLibraryHealth(input);
        QVERIFY(hasIssue(heuristic, code));

        input.launchOptions = {
            {QStringLiteral("windows"), root.filePath(QStringLiteral("Game.exe")), false},
            {QStringLiteral("native"), QStringLiteral("Game.x86_64"), true},
        };
        const auto nativeDefault = checkLibraryHealth(input, heuristic);
        QVERIFY(!hasIssue(nativeDefault, code));
        input.launchOptions[1].isDefault = false;
        const auto firstOption = checkLibraryHealth(input, nativeDefault);
        QVERIFY(hasIssue(firstOption, code));
        input.launchOptionId = QStringLiteral("native");
        QVERIFY(!hasIssue(checkLibraryHealth(input, firstOption), code));
    }

    void onlineFixWithoutLoader()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const LibraryHealthInput input{root.path(), {}, {}, {}, {}};
        const QString code = QStringLiteral("online-fix-no-loader");
        QVERIFY(QDir(root.path()).mkpath(QStringLiteral("Game/Binaries/Win64")));
        QVERIFY(writeFile(root.filePath(QStringLiteral("Game/Binaries/Win64/OnlineFix64.dll")), {}));
        QVERIFY(hasIssue(checkLibraryHealth(input), code, false));
        QVERIFY(writeFile(root.filePath(QStringLiteral("Game/Binaries/Win64/winmm.dll")), {}));
        QVERIFY(!hasIssue(checkLibraryHealth(input), code, false));
    }

    void onlineFixLoaderWarningHiddenWhenSteamFixKitAvailable()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const LibraryHealthInput input{root.path(), {}, {}, {}, {}};
        const QString code = QStringLiteral("online-fix-no-loader");
        QVERIFY(QDir(root.path()).mkpath(QStringLiteral("Game/Binaries/Win64")));
        QVERIFY(writeFile(root.filePath(QStringLiteral("Game/Binaries/Win64/OnlineFix64.dll")), {}));
        QVERIFY(hasIssue(checkLibraryHealth(input), code, false));

        const QDir appData(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation));
        const QDir kit(appData.filePath(QStringLiteral("plugins/steamidra/online_fix_kit/windows")));
        QVERIFY(kit.mkpath(QStringLiteral(".")));
        QVERIFY(writeFile(kit.filePath(QStringLiteral("SteamFix64.dll")), "kit"));
        QVERIFY(writeFile(kit.filePath(QStringLiteral("winmm.dll")), "loader"));
        QVERIFY(steamFixKitAvailable());
        QVERIFY(!hasIssue(checkLibraryHealth(input), code, false));
        QVERIFY(QDir(appData.path()).removeRecursively());
    }

    void wrongSizeAfterLibrarySync()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const LibraryHealthInput input{root.path(), {}, {}, {}, {}};
        const QString code = QStringLiteral("wrong-size");
        QVERIFY(writeFile(root.filePath(QStringLiteral(".arachnel-steamidra-files")),
                          R"({"version":1,"depots":[{"files":[{"path":"game.dat","size":3,"dir":false}]}]})"));
        QVERIFY(!hasIssue(checkLibraryHealth(input), code));
        const QString data = root.filePath(QStringLiteral("game.dat"));
        QVERIFY(writeFile(data, "abc"));
        const LibraryHealthResult healthy = checkLibraryHealth(input);
        QVERIFY(!hasIssue(healthy, code));
        QVERIFY(writeFile(data, "a"));
        // A same-path write leaves the install directory's mtime alone.
        QVERIFY(!hasIssue(checkLibraryHealth(input, healthy), code));
        LibraryGame game;
        game.id = QStringLiteral("game");
        game.installPath = root.path();
        QHash<QString, LibraryHealthCheckMode> pending;
        queueLibraryHealthSync({game}, pending);
        QVERIFY(pending.contains(game.id));
        const auto afterSync = checkLibraryHealth(input, healthy, pending.value(game.id));
        QVERIFY(hasIssue(afterSync, code));
    }

    void steamStubBackupIsNotWrongSize()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const LibraryHealthInput input{root.path(), {}, {}, {}, {}};
        const QString code = QStringLiteral("wrong-size");
        QVERIFY(writeFile(root.filePath(QStringLiteral(".arachnel-steamidra-files")),
                          R"({"version":1,"depots":[{"files":[{"path":"Game.exe","size":5,"dir":false}]}]})"));
        const QString exe = root.filePath(QStringLiteral("Game.exe"));
        QVERIFY(writeFile(exe, "abc"));
        QVERIFY(hasIssue(checkLibraryHealth(input), code));
        // A backup with another size doesn't explain the change.
        QVERIFY(writeFile(exe + QStringLiteral(".steamstub-bak"), "abcd"));
        QVERIFY(hasIssue(checkLibraryHealth(input), code));
        QVERIFY(writeFile(exe + QStringLiteral(".steamstub-bak"), "abcde"));
        QVERIFY(!hasIssue(checkLibraryHealth(input), code));
        QVERIFY(QFile::remove(exe + QStringLiteral(".steamstub-bak")));
        QVERIFY(writeFile(exe + QStringLiteral(".steamstub.bak"), "abcde"));
        QVERIFY(!hasIssue(checkLibraryHealth(input), code));
    }

    void offlineDllIsNotWrongSizeUntilItChanges()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString exe = root.filePath("Game.exe");
        const QString dll = root.filePath("steam_api64.dll");
        const QString replacement = root.filePath("replacement.dll");
        const QString inventory = root.filePath(".arachnel-steamidra-files");
        const auto pe = peHeader();
        QVERIFY(writeFile(exe, pe));
        QVERIFY(writeFile(dll, pe));
        QVERIFY(writeFile(dll + ".sprout-offline-original", pe));
        QVERIFY(writeFile(replacement, pe + "replacement"));
        QVERIFY(writeFile(inventory,
            R"({"version":1,"depots":[{"files":[{"path":"steam_api64.dll","size":70}]}]})"));

        const LibraryHealthInput input{root.path(), {}, exe, {}, {}};
        const QString code = QStringLiteral("wrong-size");
        QVERIFY(!hasIssue(checkLibraryHealth(input), code));
        QCOMPARE(changeSteamApiMode(root.path(), exe, "123", replacement, SteamApiMode::Offline), QString());
        QVERIFY(!hasIssue(checkLibraryHealth(input), code));

        QVERIFY(writeFile(dll, pe + "changed DLL"));
        QVERIFY(hasIssue(checkLibraryHealth(input), code));
        QCOMPARE(changeSteamApiMode(root.path(), {}, {}, {}, SteamApiMode::Original), QString());
        QFile updated(dll);
        QVERIFY(updated.open(QIODevice::ReadOnly));
        QCOMPARE(updated.readAll(), pe + "changed DLL");
        QCOMPARE(installedSteamApiMode(root.path()), SteamApiMode::Original);
    }

    void ucOnline2RestoresThePreviousConfig()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString exe = root.filePath("Game.exe");
        const QString dll = root.filePath("steam_api64.dll");
        const QString replacement = root.filePath("replacement.dll");
        const QString config = root.filePath("union-crax.ini");
        const auto original = peHeader();
        const QByteArray originalConfig = "[Settings]\nAppId=42\n";
        QVERIFY(writeFile(exe, original));
        QVERIFY(writeFile(dll, original));
        QVERIFY(writeFile(replacement, original + "replacement"));
        QVERIFY(writeFile(config, originalConfig));

        QCOMPARE(changeSteamApiMode(root.path(), exe, "123", replacement, SteamApiMode::Offline), QString());
        QVERIFY(!changeSteamApiMode(root.path(), exe, "123", config, SteamApiMode::UcOnline2).isEmpty());
        QCOMPARE(installedSteamApiMode(root.path()), SteamApiMode::Offline);
        QCOMPARE(changeSteamApiMode(root.path(), exe, "123", replacement, SteamApiMode::UcOnline2), QString());
        QCOMPARE(installedSteamApiMode(root.path()), SteamApiMode::UcOnline2);
        QVERIFY(!activeSteamApiDll(root.path(), exe).isEmpty());

        QFile file(config);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray configured = file.readAll();
        file.close();
        QVERIFY(configured.contains("\nAppId=480\nogAppId=123\n"));
        QVERIFY(configured.contains("PassthroughTicket=false\n"));
        QVERIFY(configured.contains("ForceOwnership=false\n"));
        QVERIFY(configured.contains("EmulateTicket=true\n"));
        QVERIFY(configured.contains("LoadOverlay=yes\n[DLC]\nUnlockAll=1\n"));

        QCOMPARE(changeSteamApiMode(root.path(), {}, {}, {}, SteamApiMode::Original), QString());
        QCOMPARE(installedSteamApiMode(root.path()), SteamApiMode::Original);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), originalConfig);
        QFile originalDll(dll);
        QVERIFY(originalDll.open(QIODevice::ReadOnly));
        QCOMPARE(originalDll.readAll(), original);
    }

    void ucSpacewarUpgrade()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto exe = root.filePath("Game.exe");
        const auto ini = root.filePath("union-crax.ini");
        const auto app = root.filePath("steam_appid.txt");
        const auto read = [](const QString& path) {
            QFile file(path);
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        QVERIFY(writeFile(exe, peHeader()));
        QVERIFY(writeFile(root.filePath("steam_api64.dll"), peHeader()));
        QVERIFY(writeFile(app, "original"));
        const auto kit = bundledSteamApiDll(SteamApiMode::UcOnline2, exe);
        QCOMPARE(changeSteamApiMode(root.path(), exe, "123", kit, SteamApiMode::UcOnline2), QString());
        QCOMPARE(read(app), "480");
        QVERIFY(setUcSteamOverlay(root.path(), false));
        const auto current = read(ini);
        QVERIFY(current.contains("\nAppId=480\nogAppId=123\n"));
        const auto previous = QByteArray(current).replace("\nAppId=480\n", "\nAppId=123\n");
        QVERIFY(writeFile(ini, previous));
        QVERIFY(writeFile(app, "123\r\n"));
        QVERIFY(!activeSteamApiDll(root.path(), exe).isEmpty());
        QVERIFY(!prepareUcMultiplayer(root.path(), "456"));
        QCOMPARE(read(ini), previous);
        QVERIFY(prepareUcMultiplayer(root.path(), "123"));
        QCOMPARE(read(app), "480");
        QCOMPARE(read(ini), current);
        QVERIFY(!ucSteamOverlay(root.path()).value_or(true));
        QVERIFY(writeFile(app, "123"));
        QVERIFY(prepareUcMultiplayer(root.path(), "123"));
        QCOMPARE(read(app), "480");
        QVERIFY(writeFile(ini, "custom"));
        QVERIFY(!prepareUcMultiplayer(root.path(), "123"));
        QCOMPARE(read(ini), "custom");
        QVERIFY(writeFile(ini, current));
        QVERIFY(writeFile(app, "999"));
        QVERIFY(!prepareUcMultiplayer(root.path(), "123"));
        QCOMPARE(read(app), "999");
        QVERIFY(writeFile(app, "480\n"));
        QCOMPARE(changeSteamApiMode(root.path(), {}, {}, {}, SteamApiMode::Original), QString());
        QCOMPARE(read(app), "original");
        QVERIFY(!QFileInfo::exists(ini));
        QVERIFY(QDir(root.path()).entryList({"*.sprout-edited-*"}).isEmpty());
    }

    void ucListsOnlyInstalledEnabledDlc()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        LibraryGame game;
        game.installPath = root.path();
        game.steamAppId = "123";
        game.components = {
            {"steam-204", "Music\nPack", {}, true, true},
            {"steam-202", "Maps", {}, true, true},
            {"steam-202", "Duplicate", {}, true, true},
            {"steam-203", "Disabled", {}, true, false},
            {"steam-205", "Missing", {}, false, true},
            {"steam-123", "Base", {}, true, true},
            {"steam-0", "Invalid", {}, true, true},
            {"steam-42-fix", "Fix", {}, true, true},
            {"steam-+55", "Invalid", {}, true, true},
            {"other-301", "Other store", {}, true, true},
        };
        const auto exe = root.filePath("Game.exe");
        const auto ini = root.filePath("union-crax.ini");
        QVERIFY(writeFile(exe, peHeader()));
        QVERIFY(writeFile(root.filePath("steam_api64.dll"), peHeader()));
        const auto kit = bundledSteamApiDll(SteamApiMode::UcOnline2, exe);
        QCOMPARE(changeSteamApiMode(root.path(), exe, "123", kit, SteamApiMode::UcOnline2), QString());
        const auto read = [&] {
            QFile file(ini);
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        const auto prepare = [&] { return prepareUcMultiplayer(root.path(), "123", nullptr, &game); };
        QVERIFY(prepare());
        QVERIFY(read().contains("LoadOverlay=yes\n[DLC]\nUnlockAll=1\n"));
        QVERIFY(setUcInstalledDlc(game, true));
        QVERIFY(read().endsWith("[DLC]\nUnlockAll=1\n202=Maps\n204=Music Pack\n"));
        QVERIFY(setUcSteamOverlay(root.path(), false));
        UcEosConfig eos;
        eos.noPresence = true;
        QVERIFY(setUcEosConfig(root.path(), eos));
        game.components[0].enabled = false;
        QVERIFY(prepare());
        QVERIFY(read().endsWith("[DLC]\nUnlockAll=1\n202=Maps\n[EOS]\nNoPresence=1\n"));
        QVERIFY(read().contains("LoadOverlay=no\n"));
        QVERIFY(read().contains("EmulateTicket=true\nPassthroughTicket=false\n"));
        game.components.clear();
        QVERIFY(prepare());
        QVERIFY(read().endsWith("[DLC]\nUnlockAll=1\n[EOS]\nNoPresence=1\n"));
        const auto edited = read().replace("[DLC]\n", "[DLC]\n999=Manual\n");
        QVERIFY(writeFile(ini, edited));
        QVERIFY(!prepare());
        QCOMPARE(read(), edited);
    }

    void ucSettingsRequireReview()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto exe = root.filePath("Game.exe");
        const auto ini = root.filePath("union-crax.ini");
        QVERIFY(writeFile(exe, peHeader()));
        QVERIFY(writeFile(root.filePath("steam_api64.dll"), peHeader()));
        const auto kit = bundledSteamApiDll(SteamApiMode::UcOnline2, exe);
        QCOMPARE(changeSteamApiMode(root.path(), exe, "123", kit, SteamApiMode::UcOnline2), QString());
        const auto read = [&] {
            QFile file(ini);
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        const auto original = read();
        QVERIFY(original.contains("ForceOwnership=false\nEmulateTicket=true\nPassthroughTicket=false\n"));
        QVERIFY(original.contains("LoadOverlay=yes\n[DLC]\nUnlockAll=1\n"));
        QVERIFY(prepareUcMultiplayer(root.path(), "123"));
        QCOMPARE(read(), original);

        // Neither launch nor an unrelated settings edit may adopt a custom policy.
        // (The earlier ForceOwnership=true build is a recognized template and upgrades.)
        for (const auto& edited : {QByteArray(original).replace("EmulateTicket=true", "EmulateTicket=false"),
                                   QByteArray(original).replace("PassthroughTicket=false", "PassthroughTicket=true"),
                                   QByteArray(original).replace("EmulateTicket=true\nPassthroughTicket=false",
                                                                "EmulateTicket=false\nPassthroughTicket=false"),
                                   QByteArray(original).replace("[DLC]\nUnlockAll=1\n", "[DLC]\nCustom=1\n"),
                                   QByteArray(original).replace("[DLC]\nUnlockAll=1\n",
                                                                "[DLC]\nUnlockAll=1\n999=Manual\n"),
                                   QByteArray(original).replace("LoadOverlay=yes\n[DLC]\nUnlockAll=1\n",
                                                                "LoadOverlay=yes\n")}) {
            QVERIFY(writeFile(ini, edited));
            QVERIFY(!prepareUcMultiplayer(root.path(), "123"));
            QVERIFY(!setUcSteamOverlay(root.path(), false));
            QVERIFY(!setUcEosConfig(root.path(), {}));
            QCOMPARE(read(), edited);
        }
        const auto edited = read();
        QCOMPARE(changeSteamApiMode(root.path(), {}, {}, {}, SteamApiMode::Original), QString());
        const auto copies = QDir(root.path()).entryList({"union-crax.ini.sprout-edited-*"}, QDir::Files);
        QCOMPARE(copies.size(), 1);
        QFile backup(root.filePath(copies.first()));
        QVERIFY(backup.open(QIODevice::ReadOnly));
        QCOMPARE(backup.readAll(), edited);
    }

    void ucWorkshopInstallationLifecycle()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto exe = root.filePath("Game.exe");
        const auto ini = root.filePath("union-crax.ini");
        QVERIFY(writeFile(exe, peHeader()));
        QVERIFY(writeFile(root.filePath("steam_api64.dll"), peHeader()));
        const auto kit = bundledSteamApiDll(SteamApiMode::UcOnline2, exe);
        QCOMPARE(changeSteamApiMode(root.path(), exe, "123", kit, SteamApiMode::UcOnline2), QString());
        const auto folder = root.filePath("uc-workshop-cache/42");
        QVERIFY(QDir().mkpath(folder + "/data"));
        const auto item = UcWorkshopItem{"42", "Test cursor", "1700000000", folder, {}};
        QVERIFY(writeFile(folder + "/data/cursor.dat", "cursor"));
        QVERIFY(QFileInfo::exists(ini));
        QVERIFY(synchronizeUcWorkshop(root.path(), {item}));
        const auto read = [&] {
            QFile file(ini);
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        QVERIFY(read().contains("[Workshop]\nFolder=mods/workshop\n42=Test cursor\n"));
        QFile payload(root.filePath("mods/workshop/42/data/cursor.dat"));
        QVERIFY(payload.open(QIODevice::ReadOnly));
        QCOMPARE(payload.readAll(), QByteArray("cursor"));
        payload.close();
        QVERIFY(prepareUcMultiplayer(root.path(), "123"));
        QVERIFY(read().contains("Folder=mods/workshop\n42=Test cursor\n"));
        QVERIFY(!QDir(root.filePath("mods/workshop/42")).isEmpty());
        QVERIFY(setUcSteamOverlay(root.path(), false));
        QVERIFY(read().contains("42=Test cursor\n"));
        QVERIFY(synchronizeUcWorkshop(root.path(), {}));
        QVERIFY(!read().contains("42=Test cursor\n"));
        QCOMPARE(changeSteamApiMode(root.path(), {}, {}, {}, SteamApiMode::Original), QString());
    }

    void ucWorkshopPreservesExistingNestedConfiguration()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto dir = QDir(root.filePath("Game/Binaries/Win64"));
        QVERIFY(QDir().mkpath(dir.path()));
        const auto exe = dir.filePath("Game-Win64-Shipping.exe");
        const auto ini = dir.filePath("union-crax.ini");
        const auto read = [&] {
            QFile file(ini);
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        const QByteArray original = "[Settings]\nAppId=123\n\n[Workshop]\nFolder=mods/local\n"
                                    "999=Manual item\nItemIds=1000\n";
        QVERIFY(writeFile(ini, original));
        QVERIFY(writeFile(exe, peHeader()));
        QVERIFY(writeFile(root.filePath("steam_api64.dll"), peHeader()));
        const auto kit = bundledSteamApiDll(SteamApiMode::UcOnline2, exe);
        QCOMPARE(changeSteamApiMode(root.path(), exe, "123", kit, SteamApiMode::UcOnline2), QString());
        const auto payload = root.filePath("uc-workshop-cache/42");
        QVERIFY(QDir().mkpath(payload + "/data"));
        QVERIFY(writeFile(payload + "/data/cursor.dat", "cursor"));
        // Placement has already copied the payload; regeneration cannot depend on steam_appid.txt.
        QVERIFY(QFile::remove(dir.filePath("steam_appid.txt")));
        QVERIFY(synchronizeUcWorkshop(root.path(), {{"42", "Cursor", "1700000000", payload, {}}}));
        const auto generated = read();
        QVERIFY(generated.contains("999=Manual item\nItemIds=1000\n"));
        QVERIFY(generated.contains("Folder=../../../mods/workshop\n42=Cursor\n"));
        QVERIFY(generated.contains("; Sprout Workshop="));
        QVERIFY(!generated.contains("Folder=mods/local\n"));
        QVERIFY(!synchronizeUcWorkshop(root.path(), {{"42", "Cursor", "1700000000", payload + "/data/42", {}}}));
        QCOMPARE(read(), generated); // A bad source must not remove the user's original entries.

        const auto tampered = QByteArray(generated).replace("42=Cursor", "42=Edited");
        QVERIFY(writeFile(ini, tampered));
        QVERIFY(!synchronizeUcWorkshop(root.path(), {}));
        QVERIFY(!prepareUcMultiplayer(root.path(), "123"));
        QVERIFY(!setUcSteamOverlay(root.path(), false));
        QCOMPARE(read(), tampered);
        QCOMPARE(changeSteamApiMode(root.path(), {}, {}, {}, SteamApiMode::Original), QString());
        QCOMPARE(read(), original);
        const auto copies = dir.entryList({"union-crax.ini.sprout-edited-*"}, QDir::Files);
        QCOMPARE(copies.size(), 1);
    }

    void ucLegacyOwnershipConfigUpgrades()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto exe = root.filePath("Game.exe");
        const auto dll = root.filePath("steam_api64.dll");
        const auto ini = root.filePath("union-crax.ini");
        const auto read = [](const QString& path) {
            QFile file(path);
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        QVERIFY(writeFile(exe, peHeader()));
        QVERIFY(writeFile(dll, peHeader()));
        const auto kit = bundledSteamApiDll(SteamApiMode::UcOnline2, exe);
        QCOMPARE(changeSteamApiMode(root.path(), exe, "123", kit, SteamApiMode::UcOnline2), QString());
        const QByteArray previousSettings =
            "ForceOwnership=false\nEmulateTicket=false\nPassthroughTicket=true\n"
            "GetStubbedLol=false\nLocalSaves=true\nPluginsFolder=.sprout-uc-online2-plugins\n";
        QVERIFY(writeFile(ini, "[Settings]\nAppId=480\nogAppId=123\n" + previousSettings
                                  + "LoadOverlay=no\n[EOS]\nKeepGameApp=1\n"));
        QCOMPARE(activeSteamApiDll(root.path(), exe), dll);
        QCOMPARE(ucSteamOverlay(root.path()).value_or(true), false);
        QVERIFY(prepareUcMultiplayer(root.path(), "123"));
        QVERIFY(read(ini).contains(
            "ForceOwnership=false\nEmulateTicket=true\nPassthroughTicket=false\n"));
        QVERIFY(read(ini).endsWith(
            "LoadOverlay=no\n[DLC]\nUnlockAll=1\n[EOS]\nKeepGameApp=1\n"));

        QVERIFY(writeFile(ini, "[Settings]\nAppId=480\nogAppId=123\n" + previousSettings
                                  + "[EOS]\nKeepGameApp=1\n"));
        QCOMPARE(activeSteamApiDll(root.path(), exe), dll);
        QCOMPARE(ucSteamOverlay(root.path()).value_or(false), true);
        QVERIFY(setUcEosConfig(root.path(), UcEosConfig{}));
        const auto upgraded = read(ini);
        QVERIFY(upgraded.contains(
            "ForceOwnership=false\nEmulateTicket=true\nPassthroughTicket=false\n"));
        QVERIFY(upgraded.endsWith("LoadOverlay=yes\n[DLC]\nUnlockAll=1\n"));
        QVERIFY(!upgraded.contains("[EOS]"));

        // Configs written while ForceOwnership was enabled stay accepted and are
        // rewritten with ownership forcing off.
        const QByteArray forcedSettings =
            "ForceOwnership=true\nEmulateTicket=true\nPassthroughTicket=false\n"
            "GetStubbedLol=false\nLocalSaves=true\nPluginsFolder=.sprout-uc-online2-plugins\n";
        QVERIFY(writeFile(ini, "[Settings]\nAppId=480\nogAppId=123\n" + forcedSettings
                                  + "LoadOverlay=no\n[DLC]\nUnlockAll=1\n[EOS]\nKeepGameApp=1\n"));
        QCOMPARE(ucSteamOverlay(root.path()).value_or(true), false);
        QVERIFY(prepareUcMultiplayer(root.path(), "123"));
        const auto healed = read(ini);
        QVERIFY(healed.contains(
            "ForceOwnership=false\nEmulateTicket=true\nPassthroughTicket=false\n"));
        QVERIFY(!healed.contains("ForceOwnership=true"));
        QVERIFY(healed.endsWith(
            "LoadOverlay=no\n[DLC]\nUnlockAll=1\n[EOS]\nKeepGameApp=1\n"));
        QCOMPARE(changeSteamApiMode(root.path(), {}, {}, {}, SteamApiMode::Original), QString());
    }

    void ucOverlayRoundTrip()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto exe = root.filePath("Game.exe");
        const auto dll = root.filePath("steam_api64.dll");
        const auto ini = root.filePath("union-crax.ini");
        QVERIFY(writeFile(exe, peHeader()));
        QVERIFY(writeFile(dll, peHeader()));
        QVERIFY(writeFile(ini, "user config"));
        QVERIFY(!setUcSteamOverlay(root.path(), true));
        const auto kit = bundledSteamApiDll(SteamApiMode::UcOnline2, exe);
        QCOMPARE(changeSteamApiMode(root.path(), exe, "123", kit, SteamApiMode::UcOnline2), QString());
        const auto contents = [&] {
            QFile file(ini);
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        const auto initial = contents();
        QVERIFY(initial.endsWith("LoadOverlay=yes\n[DLC]\nUnlockAll=1\n"));
        // A config that pre-dates the LoadOverlay setting defaults to overlay on.
        const QByteArray legacy =
            "[Settings]\nAppId=480\nogAppId=123\n"
            "ForceOwnership=false\nEmulateTicket=false\nPassthroughTicket=true\n"
            "GetStubbedLol=false\nLocalSaves=true\nPluginsFolder=.sprout-uc-online2-plugins\n";
        QVERIFY(writeFile(ini, legacy));
        QVERIFY(ucSteamOverlay(root.path()).value_or(false));
        QCOMPARE(activeSteamApiDll(root.path(), exe), dll);
        QVERIFY(setUcSteamOverlay(root.path(), false));
        QVERIFY(contents().endsWith("LoadOverlay=no\n[DLC]\nUnlockAll=1\n"));
        QVERIFY(contents().contains("EmulateTicket=true\nPassthroughTicket=false\n"));
        QVERIFY(!ucSteamOverlay(root.path()).value_or(true));
        QCOMPARE(activeSteamApiDll(root.path(), exe), dll);
        QVERIFY(setUcSteamOverlay(root.path(), true));
        QCOMPARE(contents(), initial);
        QVERIFY(writeFile(ini, "my edits"));
        QVERIFY(!setUcSteamOverlay(root.path(), false));
        QCOMPARE(contents(), "my edits");
        QVERIFY(writeFile(ini, legacy + "LoadOverlay=no\n"));
        QCOMPARE(changeSteamApiMode(root.path(), {}, {}, {}, SteamApiMode::Original), QString());
        QCOMPARE(contents(), "user config");
        QVERIFY(QDir(root.path()).entryList({"*.sprout-edited-*"}).isEmpty());
    }

    void ucEosPluginFailureAndRetry()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto exe = root.filePath("Game.exe");
        const auto dll = root.filePath("steam_api64.dll");
        const auto folder = root.filePath(".sprout-uc-online2-plugins");
        const auto plugin = folder + "/EOS_custom.dll";
        const auto state = root.filePath(kSteamApiModeState);
        QVERIFY(writeFile(exe, peHeader()));
        QVERIFY(writeFile(dll, peHeader()));
        const auto kit = bundledSteamApiDll(SteamApiMode::UcOnline2, exe);
        const auto enable = [&] {
            return changeSteamApiMode(root.path(), exe, "123", kit, SteamApiMode::UcOnline2);
        };
        const auto restore = [&] {
            return changeSteamApiMode(root.path(), {}, {}, {}, SteamApiMode::Original);
        };

        QVERIFY(writeFile(folder, "blocked"));
        QVERIFY(enable().contains("EOS_custom.dll"));
        QVERIFY(!QFileInfo::exists(state));
        QVERIFY(!QFileInfo::exists(dll + ".sprout-offline-original"));
        QVERIFY(QFile::remove(folder));
        QCOMPARE(enable(), QString());
        QVERIFY(QFile::remove(plugin));
        QVERIFY(QDir().mkdir(plugin));
        QString error;
        QVERIFY(!prepareUcMultiplayer(root.path(), "123", &error));
        QVERIFY(error.contains("EOS_custom.dll"));
        QVERIFY(QFileInfo::exists(state));
        QVERIFY(QDir().rmdir(plugin));
        QVERIFY(prepareUcMultiplayer(root.path(), "123"));
#ifdef Q_OS_WIN
        QFile held(plugin);
        QVERIFY(held.open(QIODevice::ReadOnly));
        QVERIFY(restore().contains("EOS_custom.dll"));
        QVERIFY(QFileInfo::exists(state));
        QVERIFY(QFileInfo::exists(dll + ".sprout-offline-original"));
        held.close();
#endif
        QCOMPARE(restore(), QString());
        QVERIFY(!QFileInfo::exists(state));
        QVERIFY(!QFileInfo::exists(plugin));
    }

    void ucUnitySteamLibraryAndOverlayProxy()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QDir dir(root.path());
        const auto exe = dir.filePath("Game.exe");
        const auto rootDll = dir.filePath("steam_api64.dll");
        const auto dataDll = dir.filePath("Game_Data/Plugins/x86_64/steam_api64.dll");
        const auto proxy = dir.filePath("version.dll");
        const QByteArray original = peHeader();
        QVERIFY(dir.mkpath("Game_Data/Plugins/x86_64"));
        QVERIFY(writeFile(exe, original));
        QVERIFY(writeFile(rootDll, original));
        QVERIFY(writeFile(dataDll, original));
        const auto kit = bundledSteamApiDll(SteamApiMode::UcOnline2, exe);
        QCOMPARE(changeSteamApiMode(root.path(), exe, "892970", kit, SteamApiMode::UcOnline2), QString());
        QCOMPARE(activeSteamApiDll(root.path(), exe), dataDll);
        QFile untouchedRoot(rootDll);
        QVERIFY(untouchedRoot.open(QIODevice::ReadOnly));
        QCOMPARE(untouchedRoot.readAll(), original);
        untouchedRoot.close();
        QFile kitFile(kit);
        QVERIFY(kitFile.open(QIODevice::ReadOnly));
        const QByteArray kitBytes = kitFile.readAll();
        QFile replacedData(dataDll);
        QVERIFY(replacedData.open(QIODevice::ReadOnly));
        QCOMPARE(replacedData.readAll(), kitBytes);
        replacedData.close();
        QFile resource(QStringLiteral(":/uc-online2/plugins/overlay_proxy.dll"));
        QVERIFY(resource.open(QIODevice::ReadOnly));
        QFile installedProxy(proxy);
        QVERIFY(installedProxy.open(QIODevice::ReadOnly));
        QCOMPARE(installedProxy.readAll(), resource.readAll());
        installedProxy.close();
        QCOMPARE(changeSteamApiMode(root.path(), {}, {}, {}, SteamApiMode::Original), QString());
        QVERIFY(!QFileInfo::exists(proxy));
        QFile restoredData(dataDll);
        QVERIFY(restoredData.open(QIODevice::ReadOnly));
        QCOMPARE(restoredData.readAll(), original);
        QVERIFY(!QFileInfo::exists(dataDll + ".sprout-offline-original"));
    }

    void ucUnityAuthPluginDeployment()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QDir dir(root.path());
        const auto exe = dir.filePath("Game.exe");
        const auto dll = dir.filePath("steam_api64.dll");
        const auto unityPlugin = dir.filePath(".sprout-uc-online2-plugins/unity_auth_bypass.dll");
        const auto eosPlugin = dir.filePath(".sprout-uc-online2-plugins/EOS_custom.dll");
        QVERIFY(dir.mkpath("Game_Data"));
        QVERIFY(writeFile(exe, peHeader()));
        QVERIFY(writeFile(dll, peHeader()));
        QVERIFY(writeFile(dir.filePath("GameAssembly.dll"), "il2cpp"));
        QVERIFY(writeFile(dir.filePath("Game_Data/ScriptingAssemblies.json"),
                          R"({"names":["Unity.Services.Authentication.dll"]})"));
        const auto kit = bundledSteamApiDll(SteamApiMode::UcOnline2, exe);
        QCOMPARE(changeSteamApiMode(root.path(), exe, "123", kit, SteamApiMode::UcOnline2), QString());
        QFile resource(QStringLiteral(":/uc-online2/plugins/unity_auth_bypass.dll"));
        QVERIFY(resource.open(QIODevice::ReadOnly));
        const QByteArray expected = resource.readAll();
        QVERIFY(!expected.isEmpty());
        QFile installed(unityPlugin);
        QVERIFY(installed.open(QIODevice::ReadOnly));
        QCOMPARE(installed.readAll(), expected);
        installed.close();
        QVERIFY(QFileInfo::exists(eosPlugin));

        // A game without the UGS marker keeps the EOS plugin only.
        QVERIFY(writeFile(dir.filePath("Game_Data/ScriptingAssemblies.json"), R"({"names":[]})"));
        QVERIFY(prepareUcMultiplayer(root.path(), "123"));
        QVERIFY(!QFileInfo::exists(unityPlugin));
        QVERIFY(QFileInfo::exists(eosPlugin));

        // A user-supplied unity_auth_bypass.dll is preserved by restore.
        QVERIFY(writeFile(unityPlugin, "my unity plugin"));
        QCOMPARE(changeSteamApiMode(root.path(), {}, {}, {}, SteamApiMode::Original), QString());
        QFile preserved(unityPlugin);
        QVERIFY(preserved.open(QIODevice::ReadOnly));
        QCOMPARE(preserved.readAll(), QByteArray("my unity plugin"));
        preserved.close();
        QVERIFY(!QFileInfo::exists(eosPlugin));
    }

    void ucEosNoPresenceDefaults()
    {
        for (const auto& [appId, expected] : {std::pair{"3124540", true}, std::pair{"2870790", false},
                                              std::pair{"1631270", true}}) {
            QTemporaryDir root;
            QVERIFY(root.isValid());
            const auto exe = root.filePath("Game.exe");
            const auto ini = root.filePath("union-crax.ini");
            QVERIFY(writeFile(exe, peHeader()));
            QVERIFY(writeFile(root.filePath("steam_api64.dll"), peHeader()));
            const auto kit = bundledSteamApiDll(SteamApiMode::UcOnline2, exe);
            QCOMPARE(changeSteamApiMode(root.path(), exe, appId, kit, SteamApiMode::UcOnline2), QString());
            QFile file(ini);
            QVERIFY(file.open(QIODevice::ReadOnly));
            const QByteArray configured = file.readAll();
            file.close();
            QCOMPARE(configured.endsWith("[EOS]\nNoPresence=1\n"), expected);
            if (expected) {
                QVERIFY(setUcEosConfig(root.path(), {}));
                QVERIFY(prepareUcMultiplayer(root.path(), appId));
                QVERIFY(file.open(QIODevice::ReadOnly));
                QVERIFY(!file.readAll().contains("NoPresence=1"));
                file.close();
            }
            QCOMPARE(changeSteamApiMode(root.path(), {}, {}, {}, SteamApiMode::Original), QString());
        }
    }

    void ucEosAppOverrideAndSteamAccountDefaults()
    {
        UcEosConfig custom;
        custom.productId = "prod";
        custom.sandboxId = "sand";
        custom.deploymentId = "dep";
        custom.clientId = "client";
        custom.clientSecret = "custom-secret";
        custom.displayName = "Player";
        custom.useCustomApp = true;
        QVERIFY(ucEosUsesCustomApp(custom));
        QVERIFY(ucEosSection(custom).contains("ClientSecret=custom-secret\n"));
        QVERIFY(!ucEosConfigMap(custom).contains("clientSecret"));
        QCOMPARE(ucEosConfigFromMap(ucEosConfigMap(custom)).useCustomApp.value(), true);
        custom.useCustomApp = false;
        QVERIFY(ucEosConfigComplete(custom));
        QVERIFY(!ucEosUsesCustomApp(custom));
        QCOMPARE(ucEosSection(custom), QByteArray("[EOS]\nDisplayName=Player\n"));
        QCOMPARE(ucEosConfigFromMap(ucEosConfigMap(custom)).useCustomApp.value(), false);
        custom.useCustomApp = true;
        custom.keepGameApp = true;
        QVERIFY(!ucEosUsesCustomApp(custom));
        QVERIFY(!ucEosSection(custom).contains("ClientSecret="));
        QVERIFY(ucEosSection(custom).contains("KeepGameApp=1\n"));

        for (const auto& [appId, expected] : {std::pair{"251570", true}, std::pair{"1904480", true},
                                              std::pair{"123", false}, std::pair{"632360", false}}) {
            QTemporaryDir root;
            QVERIFY(root.isValid());
            const auto exe = root.filePath("Game.exe");
            const auto ini = root.filePath("union-crax.ini");
            QVERIFY(writeFile(exe, peHeader()));
            QVERIFY(writeFile(root.filePath("steam_api64.dll"), peHeader()));
            QCOMPARE(changeSteamApiMode(root.path(), exe, appId, bundledSteamApiDll(SteamApiMode::UcOnline2, exe),
                                        SteamApiMode::UcOnline2), QString());
            const auto read = [&] {
                QFile file(ini);
                return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
            };
            QCOMPARE(read().contains("SteamAccounts=1\n"), expected);
            QVERIFY(!read().contains("AnonAuth=1\n"));
            QVERIFY(setUcEosConfig(root.path(), {})); // Simulate a pre-default install.
            LibraryGame game;
            game.installPath = root.path();
            game.steamAppId = appId;
            QVERIFY(prepareUcMultiplayer(root.path(), appId, nullptr, &game));
            QCOMPARE(read().contains("SteamAccounts=1\n"), expected);
            UcEosConfig disabled;
            disabled.disableSteamAccounts = true;
            disabled.anonAuth = true;
            QVERIFY(setUcEosConfig(root.path(), disabled));
            // An explicit INI opt-out is valid even before a library preference has been saved.
            QVERIFY(prepareUcMultiplayer(root.path(), appId, nullptr, &game));
            QVERIFY(read().contains("SteamAccounts=0\n"));
            QVERIFY(!read().contains("SteamAccounts=1\n"));
            QVERIFY(read().contains("AnonAuth=1\n"));
            game.ucEosConfig = disabled;
            QVERIFY(ucOptions(root.path())->eos.disableSteamAccounts);
            QCOMPARE(changeSteamApiMode(root.path(), {}, {}, {}, SteamApiMode::Original), QString());
            QCOMPARE(changeSteamApiMode(root.path(), exe, appId, bundledSteamApiDll(SteamApiMode::UcOnline2, exe),
                                        SteamApiMode::UcOnline2, disabled), QString());
            QVERIFY(!read().contains("SteamAccounts=1\n"));
        }
    }

    void ucEosPluginRoundTrip()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto exe = root.filePath("Game.exe");
        const auto dll = root.filePath("steam_api64.dll");
        const auto ini = root.filePath("union-crax.ini");
        const auto pluginDir = root.filePath(".sprout-uc-online2-plugins");
        const auto plugin = root.filePath(".sprout-uc-online2-plugins/EOS_custom.dll");
        const auto read = [](const QString& path) {
            QFile file(path);
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        QFile resource(QStringLiteral(":/uc-online2/plugins/EOS_custom.dll"));
        QVERIFY(resource.open(QIODevice::ReadOnly));
        const QByteArray expectedPlugin = resource.readAll();
        QVERIFY(!expectedPlugin.isEmpty());
        QVERIFY(writeFile(exe, peHeader()));
        QVERIFY(writeFile(dll, peHeader()));
        QVERIFY(writeFile(ini, "user config"));

        UcEosConfig eos;
        eos.productId = " prod\n";
        eos.sandboxId = "sand";
        eos.deploymentId = "dep";
        eos.clientId = "client";
        eos.clientSecret = "secret";
        eos.displayName = " Player One\r";
        eos.keepGameApp = true;
        eos.noPresence = true;
        eos.verboseLog = true;
        QVERIFY(!setUcEosConfig(root.path(), eos));
        QVERIFY(!QFileInfo::exists(plugin));

        const auto kit = bundledSteamApiDll(SteamApiMode::UcOnline2, exe);
        QCOMPARE(changeSteamApiMode(root.path(), exe, "123", kit, SteamApiMode::UcOnline2, eos), QString());
        QCOMPARE(read(plugin), expectedPlugin);
        const QByteArray configured = read(ini);
        QVERIFY(configured.endsWith(
            "LoadOverlay=yes\n[DLC]\nUnlockAll=1\n[EOS]\nProductId=prod\nSandboxId=sand\nDeploymentId=dep\n"
            "ClientId=client\nClientSecret=secret\nDisplayName=Player One\nKeepGameApp=1\n"
            "NoPresence=1\nVerboseLog=1\n"));
        QVERIFY(setUcSteamOverlay(root.path(), false));
        QVERIFY(read(ini).contains("LoadOverlay=no\n[DLC]\nUnlockAll=1\n[EOS]\nProductId=prod\n"));
        QCOMPARE(activeSteamApiDll(root.path(), exe), dll);

        UcEosConfig partial;
        partial.productId = "only";
        partial.keepGameApp = true;
        QVERIFY(setUcEosConfig(root.path(), partial));
        const QByteArray partialIni = read(ini);
        QVERIFY(partialIni.endsWith("LoadOverlay=no\n[DLC]\nUnlockAll=1\n[EOS]\nKeepGameApp=1\n"));
        QVERIFY(!partialIni.contains("ProductId="));
        QCOMPARE(ucSteamOverlay(root.path()).value_or(true), false);
        QCOMPARE(activeSteamApiDll(root.path(), exe), dll);

        QVERIFY(setUcEosConfig(root.path(), UcEosConfig{}));
        QVERIFY(!read(ini).contains("[EOS]"));
        QCOMPARE(activeSteamApiDll(root.path(), exe), dll);

        QVERIFY(setUcEosConfig(root.path(), eos));
        QVERIFY(writeFile(ini, "custom"));
        QVERIFY(!setUcEosConfig(root.path(), eos));
        QCOMPARE(read(ini), "custom");
        QVERIFY(!ucSteamOverlay(root.path()).has_value());
        QVERIFY(activeSteamApiDll(root.path(), exe).isEmpty());

        QCOMPARE(changeSteamApiMode(root.path(), {}, {}, {}, SteamApiMode::Original), QString());
        QCOMPARE(read(ini), "user config");
        QVERIFY(!QFileInfo::exists(plugin));
        QVERIFY(!QFileInfo::exists(pluginDir));
        QVERIFY(!QFileInfo::exists(root.filePath(".sprout-offline.json")));
        const auto edits = QDir(root.path()).entryList({"union-crax.ini.sprout-edited-*"}, QDir::Files);
        QCOMPARE(edits.size(), 1);
        QCOMPARE(read(root.filePath(edits.first())), "custom");
    }

    void ucEosPluginReconcileAndPreserveReplacement()
    {
        const auto read = [](const QString& path) {
            QFile file(path);
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        QFile resource(QStringLiteral(":/uc-online2/plugins/EOS_custom.dll"));
        QVERIFY(resource.open(QIODevice::ReadOnly));
        const QByteArray expectedPlugin = resource.readAll();
        QVERIFY(!expectedPlugin.isEmpty());
        UcEosConfig eos;
        eos.keepGameApp = true;
        eos.noPresence = true;

        {
            QTemporaryDir root;
            QVERIFY(root.isValid());
            const auto exe = root.filePath("Game.exe");
            const auto ini = root.filePath("union-crax.ini");
            const auto plugin = root.filePath(".sprout-uc-online2-plugins/EOS_custom.dll");
            QVERIFY(writeFile(exe, peHeader()));
            QVERIFY(writeFile(root.filePath("steam_api64.dll"), peHeader()));
            const auto kit = bundledSteamApiDll(SteamApiMode::UcOnline2, exe);
            QCOMPARE(changeSteamApiMode(root.path(), exe, "123", kit, SteamApiMode::UcOnline2, eos), QString());
            QCOMPARE(read(plugin), expectedPlugin);
            QVERIFY(read(ini).endsWith(
                "LoadOverlay=yes\n[DLC]\nUnlockAll=1\n[EOS]\nKeepGameApp=1\nNoPresence=1\n"));
            const QByteArray configured = read(ini);
            QVERIFY(QFile::remove(plugin));
            QVERIFY(prepareUcMultiplayer(root.path(), "123"));
            QCOMPARE(read(plugin), expectedPlugin);
            QCOMPARE(read(ini), configured);

            QVERIFY(writeFile(plugin, "my plugin"));
            QCOMPARE(changeSteamApiMode(root.path(), {}, {}, {}, SteamApiMode::Original), QString());
            QCOMPARE(read(plugin), "my plugin");
            QVERIFY(QFileInfo::exists(root.filePath(".sprout-uc-online2-plugins")));
            QVERIFY(!QFileInfo::exists(ini));
        }

        {
            QTemporaryDir root;
            QVERIFY(root.isValid());
            const auto exe = root.filePath("Game.exe");
            const auto plugin = root.filePath(".sprout-uc-online2-plugins/EOS_custom.dll");
            QVERIFY(QDir(root.path()).mkpath(".sprout-uc-online2-plugins"));
            QVERIFY(writeFile(exe, peHeader()));
            QVERIFY(writeFile(root.filePath("steam_api64.dll"), peHeader()));
            QVERIFY(writeFile(plugin, "mine"));
            const auto kit = bundledSteamApiDll(SteamApiMode::UcOnline2, exe);
            QCOMPARE(changeSteamApiMode(root.path(), exe, "123", kit, SteamApiMode::UcOnline2, eos), QString());
            QCOMPARE(read(plugin), "mine");
            QCOMPARE(changeSteamApiMode(root.path(), {}, {}, {}, SteamApiMode::Original), QString());
            QCOMPARE(read(plugin), "mine");
        }

        {
            QTemporaryDir root;
            QVERIFY(root.isValid());
            auto pe = peHeader();
            pe.replace(0x44, 2, QByteArray("\x4c\x01", 2));
            const auto exe = root.filePath("Game.exe");
            QVERIFY(writeFile(exe, pe));
            QVERIFY(writeFile(root.filePath("steam_api.dll"), pe));
            const auto kit = bundledSteamApiDll(SteamApiMode::UcOnline2, exe);
            QCOMPARE(changeSteamApiMode(root.path(), exe, "123", kit, SteamApiMode::UcOnline2, eos), QString());
            QVERIFY(!QFileInfo::exists(root.filePath(".sprout-uc-online2-plugins")));
            QCOMPARE(changeSteamApiMode(root.path(), {}, {}, {}, SteamApiMode::Original), QString());
            QVERIFY(!QFileInfo::exists(root.filePath(".sprout-uc-online2-plugins")));
        }
    }

    void ucEosRejectsNoncanonicalEdits()
    {
        for (const auto& section : {QByteArray("[EOS]\nProductId=partial\n"),
                                    QByteArray("[EOS]\nDisplayName=a\nDisplayName=b\n"),
                                    QByteArray("[EOS]\nNoPresence=0\n"),
                                    QByteArray("[EOS]\nKeepGameApp=1\nUnknown=1\n"),
                                    QByteArray("[EOS]\nVerboseLog=1")})
            QVERIFY(!parseUcEosSection(section).has_value());
    }

    void ucEosConfigNormalization()
    {
        UcEosConfig raw;
        raw.productId = QString(80, QLatin1Char('p'));
        raw.sandboxId = " a\tb\n";
        raw.deploymentId = " d ";
        raw.clientId = QString(200, QLatin1Char('c'));
        raw.clientSecret = QString(300, QLatin1Char('s'));
        raw.displayName = "  name\r\n ";
        raw.keepGameApp = true;
        const auto normalized = normalizeUcEosConfig(raw);
        QCOMPARE(normalized.productId, QString(63, QLatin1Char('p')));
        QCOMPARE(normalized.sandboxId, QStringLiteral("ab"));
        QCOMPARE(normalized.deploymentId, QStringLiteral("d"));
        QCOMPARE(normalized.clientId, QString(127, QLatin1Char('c')));
        QCOMPARE(normalized.clientSecret, QString(255, QLatin1Char('s')));
        QCOMPARE(normalized.displayName, QStringLiteral("name"));
        QVERIFY(ucEosConfigComplete(normalized));
        raw.clientSecret = "  \n";
        QVERIFY(!ucEosConfigComplete(raw));
        QVERIFY(ucEosConfigEmpty(UcEosConfig{}));
        QVERIFY(!ucEosConfigEmpty(normalized));

        UcEosConfig utf8;
        utf8.productId = QString(40, QChar(0x00e9));
        QVERIFY(ucEosLengthError(utf8).contains("63"));
        QVERIFY(ucEosLengthError(normalized).isEmpty());
        QVERIFY(!ucEosConfigMap(normalized).contains("clientSecret"));
        QCOMPARE(normalizeUcEosConfig(utf8).productId, QString(31, QChar(0x00e9)));
    }

    void photonLabelsStayLocalToGame()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto exe = root.filePath("Game.exe");
        QVERIFY(writeFile(exe, peHeader()));
        QVERIFY(QDir(root.path()).mkpath("Other_Data/Managed"));
        QVERIFY(writeFile(root.filePath("Other_Data/Managed/PhotonVoice.dll"), "other"));
        QVERIFY(detectGameComponents(root.path(), exe).photon.isEmpty());
        QVERIFY(QDir(root.path()).mkpath("Game_Data/Managed"));
        for (const auto name : {"PhotonUnityNetworking.dll", "PhotonRealtime.dll", "Fusion.Runtime.dll"}) {
            QVERIFY(writeFile(root.filePath(QStringLiteral("Game_Data/Managed/") + name), "test"));
        }
        QCOMPARE(detectGameComponents(root.path(), exe).photon, QStringList({"PUN", "Fusion"}));
    }

    void photonMetadataDetection()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QDir dir(root.path());
        const auto exe = dir.filePath("Game.exe");
        QVERIFY(writeFile(exe, peHeader()));
        QVERIFY(dir.mkpath("Game_Data/il2cpp_data/Metadata"));
        QVERIFY(writeFile(dir.filePath("GameAssembly.dll"), "il2cpp"));
        const auto metadata = dir.filePath("Game_Data/il2cpp_data/Metadata/global-metadata.dat");
        QVERIFY(writeFile(metadata, "UnrelatedNetworkRunner NetworkRunner"));
        QVERIFY(detectGameComponents(root.path(), exe).photon.isEmpty());

        // Force a match across the scanner's 1 MiB chunk boundary.
        QVERIFY(writeFile(metadata, QByteArray(1024 * 1024 - 3, 'x')
            + "Fusion.Runtime LoadBalancingClient PhotonVoice NetworkRunner Unity.Services.Authentication"));
        const auto detected = detectGameComponents(root.path(), "Game.exe");
        QCOMPARE(detected.engine, QStringLiteral("Unity"));
        QCOMPARE(detected.runtime, QStringLiteral("IL2CPP"));
        QVERIFY(detected.unityGamingServices);
        QCOMPARE(detected.photon, QStringList({"Realtime", "Fusion", "Voice"}));
    }

    void ucPhotonConfigNormalization()
    {
        UcPhotonConfig raw;
        raw.realtimeAppId = " rt ";
        raw.voiceAppId = "vo\tice\n";
        raw.fusionAppId = " fusion ";
        raw.nickname = " Nick\r\n ";
        raw.keepGameApp = true;
        raw.verboseLog = true;
        const auto normalized = normalizeUcPhotonConfig(raw);
        QCOMPARE(normalized.realtimeAppId, QStringLiteral("rt"));
        QCOMPARE(normalized.voiceAppId, QStringLiteral("voice"));
        QCOMPARE(normalized.fusionAppId, QStringLiteral("fusion"));
        QCOMPARE(normalized.nickname, QStringLiteral("Nick"));
        QVERIFY(!ucPhotonConfigEmpty(normalized));
        QVERIFY(ucPhotonConfigEmpty(UcPhotonConfig{}));

        UcPhotonConfig longId;
        longId.realtimeAppId = QString(80, QLatin1Char('a'));
        QVERIFY(ucPhotonValidationError(longId).contains("63"));
        QVERIFY(!ucPhotonValidationError(normalized).isEmpty());
        QCOMPARE(normalizeUcPhotonConfig(longId).realtimeAppId, QString(63, QLatin1Char('a')));

        const auto map = ucPhotonConfigMap(normalized);
        QCOMPARE(map.value("realtimeAppId").toString(), QStringLiteral("rt"));
        QVERIFY(map.value("keepGameApp").toBool());
        QCOMPARE(ucPhotonConfigFromMap(map), normalized);

        const auto resolved = resolveUcPhotonConfig({}, {"PUN", "Voice", "Fusion"});
        QVERIFY(resolved.ready);
        const auto& defaults = resolved.config;
        QCOMPARE(defaults.realtimeAppId, QStringLiteral("03ae6fff-fa46-48b6-a556-c09b6c77b740"));
        QCOMPARE(defaults.voiceAppId, QStringLiteral("25fb1a8d-52ba-4fc8-997f-db6efdebff14"));
        QCOMPARE(defaults.fusionAppId, QStringLiteral("fbca4ad1-a117-4aad-ad61-b6a31969f9c4"));
        QVERIFY(ucPhotonValidationError(defaults).isEmpty());
        QVERIFY(!resolveUcPhotonConfig({}, {"Voice"}).ready);
        QVERIFY(!resolveUcPhotonConfig(defaults, {}).ready);
        UcPhotonConfig partial;
        partial.realtimeAppId = "11111111-1111-4111-8111-111111111111";
        const auto mixed = resolveUcPhotonConfig(partial, {"PUN", "Voice"});
        QVERIFY(mixed.ready);
        QCOMPARE(mixed.config.realtimeAppId, partial.realtimeAppId);
        QCOMPARE(mixed.config.voiceAppId, defaults.voiceAppId);
        partial.keepGameApp = true;
        QVERIFY(resolveUcPhotonConfig(partial, {"Realtime", "Fusion", "Voice"}).ready);
    }

    void ucPhotonModeSelectionAndLegacyMigration()
    {
        for (const QStringList& backends : {QStringList{"PUN", "Voice"}, QStringList{"Realtime"},
                                            QStringList{"Bolt"}, QStringList{"Bolt", "Realtime"}}) {
            const auto result = resolveUcPhotonConfig({}, backends);
            QVERIFY(result.ready);
            QCOMPARE(result.mode, UcPhotonMode::Local);
            QCOMPARE(ucPhotonSections(result.config), QByteArray("[Realtime]\nLocalMode=1\n"));
        }
        const auto fusion = resolveUcPhotonConfig({}, {"Fusion", "Realtime", "Bolt"});
        QVERIFY(fusion.ready);
        QCOMPARE(fusion.mode, UcPhotonMode::Cloud);
        QVERIFY(!fusion.config.localMode);
        QVERIFY(!fusion.config.fusionAppId.isEmpty());
        QVERIFY(!ucPhotonSupportsLocal({"Fusion", "Bolt"}));
        QVERIFY(!ucPhotonSupportsCloud({"Bolt", "Realtime"}));

        UcPhotonConfig chosen;
        chosen.mode = UcPhotonMode::Cloud;
        const auto cloud = resolveUcPhotonConfig(chosen, {"PUN", "Voice"});
        QVERIFY(cloud.ready);
        QVERIFY(!cloud.config.realtimeAppId.isEmpty());
        QVERIFY(!cloud.config.voiceAppId.isEmpty());
        QVERIFY(!ucPhotonConfigEmpty(chosen));
        QCOMPARE(ucPhotonConfigFromMap(ucPhotonConfigMap(chosen)), chosen);
        QCOMPARE(ucPhotonPreferenceForInstall({}, cloud.config).mode.value(), UcPhotonMode::Automatic);
        QCOMPARE(ucPhotonPreferenceForInstall(chosen, cloud.config), chosen);

        chosen.realtimeAppId = "11111111-1111-4111-8111-111111111111";
        const auto custom = resolveUcPhotonConfig(chosen, {"Realtime"});
        const auto imported = ucPhotonPreferenceForInstall({}, custom.config);
        QCOMPARE(imported.mode.value(), UcPhotonMode::Cloud);
        QCOMPARE(imported.realtimeAppId, chosen.realtimeAppId);
        chosen.mode = UcPhotonMode::Local;
        QVERIFY(resolveUcPhotonConfig(chosen, {"Realtime"}).config.realtimeAppId.isEmpty());
        QCOMPARE(ucPhotonConfigFromMap(ucPhotonConfigMap(chosen)).realtimeAppId, chosen.realtimeAppId);
        chosen.mode = UcPhotonMode::Automatic;
        QVERIFY(resolveUcPhotonConfig(chosen, {"Realtime"}).config.localMode);
        chosen.mode = UcPhotonMode::KeepGameApp;
        const auto bolt = resolveUcPhotonConfig(chosen, {"Bolt", "Realtime"});
        QCOMPARE(ucPhotonSections(bolt.config), QByteArray("[Bolt]\nKeepGameApp=1\n"));
        QCOMPARE(ucPhotonPreferenceForInstall({}, bolt.config).mode.value(), UcPhotonMode::KeepGameApp);
    }

    void ucPhotonDefaultMigrationNotice()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QDir dir(root.path());
        const auto exe = dir.filePath("Game.exe");
        QVERIFY(dir.mkpath("Game_Data/Managed"));
        QVERIFY(writeFile(exe, peHeader()));
        QVERIFY(writeFile(dir.filePath("steam_api64.dll"), peHeader()));
        QVERIFY(writeFile(dir.filePath("Game_Data/Managed/PhotonRealtime.dll"), "rt"));
        UcPhotonConfig cloud;
        cloud.mode = UcPhotonMode::Cloud;
        QCOMPARE(changeSteamApiMode(root.path(), exe, "123", bundledSteamApiDll(SteamApiMode::UcOnline2, exe),
                                    SteamApiMode::UcOnline2, {}, cloud), QString());
        LibraryGame game;
        game.steamAppId = "123";
        game.installPath = root.path();
        bool migrated = false;
        std::optional<UcPhotonConfig> migratedPreference;
        QVERIFY(prepareUcMultiplayer(root.path(), "123", nullptr, &game, nullptr, false,
                                     &migrated, &migratedPreference));
        QVERIFY(migrated);
        QVERIFY(migratedPreference && migratedPreference->mode == UcPhotonMode::Automatic);
        game.ucPhotonConfig = *migratedPreference;
        QVERIFY(ucOptions(root.path())->photon.localMode);
        QVERIFY(prepareUcMultiplayer(root.path(), "123", nullptr, &game, nullptr, false, &migrated));
        QVERIFY(!migrated);

        game.ucPhotonConfig = cloud;
        QVERIFY(prepareUcMultiplayer(root.path(), "123", nullptr, &game, nullptr, true, &migrated));
        QVERIFY(!ucOptions(root.path())->photon.localMode);
        QVERIFY(prepareUcMultiplayer(root.path(), "123", nullptr, &game, nullptr, false, &migrated));
        QVERIFY(!migrated);
        QVERIFY(!ucOptions(root.path())->photon.localMode);
        QVERIFY(!ucOptions(root.path())->photon.realtimeAppId.isEmpty());

        QFile file(dir.filePath("union-crax.ini"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        auto bytes = file.readAll();
        file.close();
        bytes.truncate(bytes.indexOf("[Realtime]"));
        bytes += "[Realtime]\nLocalMode=1\nPhotonAppIdRealtime=11111111-1111-4111-8111-111111111111\n";
        QVERIFY(writeFile(file.fileName(), bytes));
        game.ucPhotonConfig = {};
        QVERIFY(prepareUcMultiplayer(root.path(), "123", nullptr, &game, nullptr, false,
                                     &migrated, &migratedPreference));
        QVERIFY(!migrated);
        QVERIFY(migratedPreference && migratedPreference->mode == UcPhotonMode::Automatic);
        QCOMPARE(migratedPreference->realtimeAppId, QStringLiteral("11111111-1111-4111-8111-111111111111"));
        QVERIFY(ucOptions(root.path())->photon.localMode);
        QVERIFY(ucOptions(root.path())->photon.realtimeAppId.isEmpty());
    }

    void boltDetection()
    {
        for (const auto* name : {"bolt.dll", "Photon.Bolt.dll", "PhotonBolt.dll"}) {
            QTemporaryDir root;
            QVERIFY(root.isValid());
            const QDir dir(root.path());
            QVERIFY(dir.mkpath("Game_Data/Managed"));
            const auto exe = dir.filePath("Game.exe");
            QVERIFY(writeFile(exe, peHeader()));
            QVERIFY(writeFile(dir.filePath(QStringLiteral("Game_Data/Managed/") + name), "bolt"));
            QVERIFY(detectGameComponents(root.path(), exe).photon.contains("Bolt"));
        }
        for (const auto* marker : {"BoltRuntimeSettings", "Photon.Bolt"}) {
            QTemporaryDir root;
            QVERIFY(root.isValid());
            const QDir dir(root.path());
            QVERIFY(dir.mkpath("Game_Data/il2cpp_data/Metadata"));
            const auto exe = dir.filePath("Game.exe");
            QVERIFY(writeFile(exe, peHeader()));
            QVERIFY(writeFile(dir.filePath("GameAssembly.dll"), "il2cpp"));
            QVERIFY(writeFile(dir.filePath("Game_Data/il2cpp_data/Metadata/global-metadata.dat"), marker));
            QVERIFY(detectGameComponents(root.path(), exe).photon.contains("Bolt"));
        }
    }

    void ucPhotonGuidValidation()
    {
        UcPhotonConfig config;
        config.nickname = "Nick";
        QVERIFY(ucPhotonValidationError(config).isEmpty());
        for (auto field : {&UcPhotonConfig::realtimeAppId, &UcPhotonConfig::voiceAppId,
                           &UcPhotonConfig::fusionAppId}) {
            for (const auto invalid : {"hello", "00000000-0000-0000-0000-000000000000",
                                       "12345678-1234-1234-1234-123456789abz"}) {
                config.*field = invalid;
                QVERIFY(!ucPhotonValidationError(config).isEmpty());
                QVERIFY(!resolveUcPhotonConfig(config, {"PUN", "Voice", "Fusion"}).ready);
            }
            config.*field = "  ABCDEF12-1234-4234-8234-123456789abc  ";
            QVERIFY(ucPhotonValidationError(config).isEmpty());
        }
    }

    void ucPhotonDefaultsAndDlc()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QDir dir(root.path());
        QVERIFY(dir.mkpath("Game_Data/Managed"));
        const auto exe = dir.filePath("Game.exe");
        QVERIFY(writeFile(exe, peHeader()));
        QVERIFY(writeFile(dir.filePath("steam_api64.dll"), peHeader()));
        const auto assembly = dir.filePath("Game_Data/Managed/PhotonRealtime.dll");
        QVERIFY(writeFile(assembly, "rt"));
        UcPhotonConfig previous;
        previous.realtimeAppId = "11111111-1111-4111-8111-111111111111";
        const auto kit = bundledSteamApiDll(SteamApiMode::UcOnline2, exe);
        QCOMPARE(changeSteamApiMode(root.path(), exe, "123", kit, SteamApiMode::UcOnline2, {}, previous),
                 QString());
        LibraryGame game;
        game.installPath = root.path();
        game.steamAppId = "123";
        game.components = {{"steam-202", "Maps", {}, true, true}};
        QVERIFY(setUcInstalledDlc(game, true));
        const auto ini = [&] {
            QFile file(dir.filePath("union-crax.ini"));
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        QVERIFY(ini().contains("202=Maps\n[Realtime]"));
        GameDetection detected;
        QVERIFY(prepareUcMultiplayer(root.path(), "123", nullptr, &game, &detected));
        QCOMPARE(detected.photon, QStringList({"Realtime"}));
        // Preserve the legacy custom INI until a preference explicitly replaces it.
        QVERIFY(ini().contains(previous.realtimeAppId.toUtf8()));
        game.ucPhotonConfig.mode = UcPhotonMode::Automatic;
        QVERIFY(prepareUcMultiplayer(root.path(), "123", nullptr, &game, nullptr, true));
        QVERIFY(ini().endsWith("[Realtime]\nLocalMode=1\n"));
        QVERIFY(!ini().contains(previous.realtimeAppId.toUtf8()));
        UcEosConfig eos;
        eos.noPresence = true;
        QVERIFY(setUcEosConfig(root.path(), eos));
        game.ucPhotonConfig = previous;
        QVERIFY(prepareUcMultiplayer(root.path(), "123", nullptr, &game));
        QVERIFY(ini().contains("202=Maps\n[EOS]\nNoPresence=1\n[Realtime]"));
        QVERIFY(ini().endsWith(ucPhotonSections(previous)));
        QVERIFY(QFile::remove(assembly));
        QVERIFY(prepareUcMultiplayer(root.path(), "123", nullptr, &game));
        QVERIFY(!ini().contains("[Realtime]"));
        QVERIFY(!QFileInfo::exists(dir.filePath(".sprout-uc-online2-plugins/photon_universal.dll")));
    }

    void ucPhotonSectionRoundTrip()
    {
        UcPhotonConfig config;
        config.realtimeAppId = "11111111-1111-4111-8111-111111111111";
        config.voiceAppId = "22222222-1111-4111-8111-222222222222";
        config.fusionAppId = "33333333-1111-4111-8111-333333333333";
        config.nickname = "Nick";
        config.verboseLog = true;
        const auto sections = ucPhotonSections(config);
        QCOMPARE(sections, QByteArray("[Realtime]\nPhotonAppIdRealtime=11111111-1111-4111-8111-111111111111\n"
                                      "PhotonAppIdVoice=22222222-1111-4111-8111-222222222222\nNickname=Nick\n"
                                      "ForcedAuthType=0\nVerboseLog=1\n[Fusion]\n"
                                      "PhotonAppIdFusion=33333333-1111-4111-8111-333333333333\nForcedAuthType=0\n"
                                      "VerboseLog=1\n"));
        QCOMPARE(parseUcPhotonSections(sections).value_or(UcPhotonConfig{}), config);

        UcPhotonConfig keep;
        keep.keepGameApp = true;
        keep.verboseLog = true;
        QCOMPARE(ucPhotonSections(keep),
                 QByteArray("[Realtime]\nKeepGameApp=1\nVerboseLog=1\n"));
        QCOMPARE(parseUcPhotonSections(ucPhotonSections(keep)).value_or(UcPhotonConfig{}), keep);

        UcPhotonConfig fusionOnly;
        fusionOnly.fusionAppId = "33333333-1111-4111-8111-333333333333";
        QCOMPARE(ucPhotonSections(fusionOnly),
                 QByteArray("[Fusion]\nPhotonAppIdFusion=33333333-1111-4111-8111-333333333333\nForcedAuthType=0\n"));
        QCOMPARE(parseUcPhotonSections(ucPhotonSections(fusionOnly)).value_or(UcPhotonConfig{}),
                 fusionOnly);

        QVERIFY(parseUcPhotonSections("").has_value());
        for (const auto& section : {QByteArray("[Realtime]\nForcedAuthType=1\n"),
                                    QByteArray("[Fusion]\nKeepGameApp=1\n"),
                                    QByteArray("[Realtime]\nUnknown=1\n"),
                                    QByteArray("[Fusion]\nPhotonAppIdRealtime=rt\nForcedAuthType=0\n"),
                                    QByteArray("[Realtime]\nNickname=A\nNickname=A\nForcedAuthType=0\n"),
                                    QByteArray("[Realtime]\n\nKeepGameApp=1\n"),
                                    QByteArray("[Realtime]\nPhotonAppIdRealtime=rt\n"),
                                    QByteArray("[Realtime]\nPhotonAppIdRealtime=rt\nForcedAuthType=0")})
            QVERIFY(!parseUcPhotonSections(section).has_value());
    }

    void ucNewPluginSettingsRoundTrip()
    {
        UcEosConfig eos;
        eos.anonAuth = true;
        eos.steamAccounts = true;
        eos.noPresence = true;
        QCOMPARE(ucEosConfigFromMap(ucEosConfigMap(eos)), eos);
        QCOMPARE(parseUcEosSection(ucEosSection(eos)).value(), eos);
        QCOMPARE(parseUcEosSection("[EOS]\nSteamAccounts=1\nNoPresence=1\nAnonAuth=1\n").value(), eos);
        QVERIFY(!parseUcEosSection("[EOS]\nAnonAuth=2\n"));
        QVERIFY(!parseUcEosSection("[EOS]\nSteamAccounts=1\nSteamAccounts=1\n"));
        QVERIFY(!parseUcEosSection("[EOS]\nSteamAccounts=0\nSteamAccounts=1\n"));
        QVERIFY(!parseUcEosSection("[EOS]\nSteamAccounts=2\n"));
        const auto disabled = parseUcEosSection("[EOS]\nSteamAccounts=0\n");
        QVERIFY(disabled && disabled->disableSteamAccounts && !disabled->steamAccounts);
        QCOMPARE(ucEosSection(*disabled), QByteArray("[EOS]\nSteamAccounts=0\n"));

        UcPhotonConfig local;
        local.localMode = true;
        QCOMPARE(ucPhotonSections(local), QByteArray("[Realtime]\nLocalMode=1\n"));
        QCOMPARE(parseUcPhotonSections(ucPhotonSections(local)).value(), local);
        QCOMPARE(ucPhotonConfigFromMap(ucPhotonConfigMap(local)), local);
        QVERIFY(resolveUcPhotonConfig(local, {"PUN", "Voice"}).ready);
        QVERIFY(resolveUcPhotonConfig(local, {"PUN", "Voice"}).config.realtimeAppId.isEmpty());
        QVERIFY(resolveUcPhotonConfig({}, {"Bolt"}).config.localMode);
        local.verboseLog = true;
        QCOMPARE(parseUcPhotonSections("[Realtime]\nVerboseLog=1\nLocalMode=1\n").value(), local);
        local.nickname = "Player";
        QCOMPARE(parseUcPhotonSections("[Realtime]\nLocalMode=1\nNickname=Player\nVerboseLog=1\n").value(), local);
        local.realtimeAppId = "11111111-1111-4111-8111-111111111111";
        QCOMPARE(parseUcPhotonSections(ucPhotonSections(local)).value(), local);

        UcPhotonConfig bolt;
        bolt.boltKeepGameApp = true;
        QCOMPARE(ucPhotonSections(bolt), QByteArray("[Bolt]\nKeepGameApp=1\n"));
        QCOMPARE(parseUcPhotonSections(ucPhotonSections(bolt)).value(), bolt);
        QCOMPARE(ucPhotonConfigFromMap(ucPhotonConfigMap(bolt)), bolt);
        QVERIFY(resolveUcPhotonConfig(bolt, {"Bolt"}).ready);
        QVERIFY(!resolveUcPhotonConfig(bolt, {"Bolt"}).config.localMode);
        auto invalidBolt = bolt;
        invalidBolt.voiceAppId = "invalid";
        QVERIFY(!resolveUcPhotonConfig(invalidBolt, {"Bolt"}).ready);
        bolt.verboseLog = true;
        QCOMPARE(parseUcPhotonSections("[Bolt]\nKeepGameApp=1\nVerboseLog=1\n").value(), bolt);
        QCOMPARE(parseUcPhotonSections(ucPhotonSections(bolt)).value(), bolt);
        QVERIFY(!parseUcPhotonSections("[Bolt]\nLocalMode=1\n"));
        QVERIFY(!parseUcPhotonSections("[Realtime]\nLocalMode=1\nLocalMode=1\n"));
        QVERIFY(!parseUcPhotonSections("[Realtime]\nLocalMode=2\n"));
    }

    void ucNewIniSettingsSurviveLaunchAndEdits()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QDir dir(root.path());
        const auto exe = dir.filePath("Game.exe");
        const auto ini = dir.filePath("union-crax.ini");
        const auto read = [&] {
            QFile file(ini);
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        QVERIFY(dir.mkpath("Game_Data/Managed"));
        QVERIFY(writeFile(exe, peHeader()));
        QVERIFY(writeFile(dir.filePath("steam_api64.dll"), peHeader()));
        QVERIFY(writeFile(dir.filePath("Game_Data/Managed/PhotonRealtime.dll"), "rt"));
        const auto kit = bundledSteamApiDll(SteamApiMode::UcOnline2, exe);
        QCOMPARE(changeSteamApiMode(root.path(), exe, "123", kit, SteamApiMode::UcOnline2), QString());
        auto base = read();
        base.truncate(base.indexOf("[Realtime]"));
        base.replace("LocalSaves=true\n", "LocalSaves=true\nRealFriendGame=true\n");
        const QByteArray workshop("[Workshop]\n3861680154=Cartoon cursor\n"
                                  "18446744073709551615=\nFolder=mods/local\n");
        const QByteArray additions("[EOS]\nSteamAccounts=1\nAnonAuth=1\n"
                                   "[Realtime]\nLocalMode=1\n");
        base.insert(base.indexOf("[DLC]"), "\n" + workshop + "\n");
        QVERIFY(writeFile(ini, (base + "\n" + additions).replace("\n", "\r\n")));
        QVERIFY(!activeSteamApiDll(root.path(), exe).isEmpty());
        auto options = ucOptions(root.path());
        QVERIFY(options && options->realFriendGame && options->eos.anonAuth
                && options->eos.steamAccounts && options->photon.localMode);
        LibraryGame game;
        game.installPath = root.path();
        game.steamAppId = "123";
        game.components = {{"steam-202", "Maps", {}, true, true}};
        QVERIFY(setUcSteamOverlay(root.path(), false));
        QVERIFY(setUcInstalledDlc(game, true));
        auto reordered = read();
        reordered.remove(reordered.indexOf(workshop), workshop.size());
        reordered.insert(reordered.indexOf("; Sprout installed DLC "), workshop);
        QVERIFY(writeFile(ini, reordered));
        QVERIFY2(ucOptions(root.path()).has_value(), read().constData());
        QString error;
        QVERIFY2(prepareUcMultiplayer(root.path(), "123", &error, &game), qPrintable(error));
        QVERIFY(read().contains(workshop));
        QVERIFY(read().contains("RealFriendGame=true\n"));
        QVERIFY(read().contains("AnonAuth=1\nSteamAccounts=1\n"));
        QVERIFY(read().contains("[Realtime]\nLocalMode=1\n"));
        QVERIFY(read().contains("202=Maps\n"));
        UcEosConfig eos;
        eos.anonAuth = true;
        eos.noPresence = true;
        QVERIFY(setUcEosConfig(root.path(), eos));
        QVERIFY(read().contains("NoPresence=1\nAnonAuth=1\n"));
        QVERIFY(!read().contains("SteamAccounts=1\n"));
        QVERIFY(read().contains(workshop));
        QVERIFY(setUcRealFriendGame(root.path(), false));
        QVERIFY(read().contains("RealFriendGame=false\n"));
        const auto valid = read();
        for (const auto& bad : {QByteArray("Folder=second\n"), QByteArray("3861680154=Duplicate\n"),
                                QByteArray("18446744073709551616=Overflow\n"), QByteArray("Unknown=value\n")}) {
            QVERIFY(writeFile(ini, valid + bad));
            QVERIFY(!ucOptions(root.path()));
            QVERIFY(!prepareUcMultiplayer(root.path(), "123", nullptr, &game));
            QCOMPARE(read(), valid + bad);
        }
        QVERIFY(writeFile(ini, valid));
        QVERIFY(setUcSteamOverlay(root.path(), true));
        QVERIFY(read().contains(workshop));
        game.ucPhotonConfig.mode = UcPhotonMode::Cloud;
        QVERIFY(prepareUcMultiplayer(root.path(), "123", nullptr, &game, nullptr, true));
        QVERIFY(!read().contains("LocalMode=1\n"));
        QVERIFY(read().contains(workshop));
        const auto payload = root.filePath("uc-payload");
        QVERIFY(QDir().mkpath(payload));
        QVERIFY(writeFile(QDir(payload).filePath("cursor.dat"), QByteArray("cursor data")));
        QVERIFY(synchronizeUcWorkshop(root.path(), {{"3861680154", "Cartoon cursor", "1700000000", payload, {}}}));
        QVERIFY(read().contains("Folder=mods/workshop\n"));
        QVERIFY(read().contains("3861680154=Cartoon cursor\n"));
        QFile exported(root.filePath("mods/workshop/3861680154/cursor.dat"));
        QVERIFY(exported.open(QIODevice::ReadOnly));
        QCOMPARE(exported.readAll(), QByteArray("cursor data"));
        exported.close();
        QVERIFY(synchronizeUcWorkshop(root.path(), {}));
        QVERIFY(!read().contains("3861680154=Cartoon cursor\n"));
        QVERIFY(read().contains("18446744073709551615=\n"));
        const auto beforeRestore = read();
        QCOMPARE(changeSteamApiMode(root.path(), {}, {}, {}, SteamApiMode::Original), QString());
        const auto copies = dir.entryList({"union-crax.ini.sprout-edited-*"}, QDir::Files);
        QCOMPARE(copies.size(), 1);
        QFile copy(dir.filePath(copies.first()));
        QVERIFY(copy.open(QIODevice::ReadOnly));
        QCOMPARE(copy.readAll(), beforeRestore);
    }

    void ucPhotonPluginDeployment()
    {
        const auto read = [](const QString& path) {
            QFile file(path);
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        QFile resource(QStringLiteral(":/uc-online2/plugins/photon_universal.dll"));
        QVERIFY(resource.open(QIODevice::ReadOnly));
        const QByteArray expectedPlugin = resource.readAll();
        QVERIFY(!expectedPlugin.isEmpty());

        {
            QTemporaryDir root;
            QVERIFY(root.isValid());
            const QDir dir(root.path());
            const auto exe = dir.filePath("Game.exe");
            const auto ini = dir.filePath("union-crax.ini");
            const auto plugin = dir.filePath(".sprout-uc-online2-plugins/photon_universal.dll");
            QVERIFY(dir.mkpath("Game_Data/Managed"));
            QVERIFY(writeFile(exe, peHeader()));
            QVERIFY(writeFile(dir.filePath("steam_api64.dll"), peHeader()));
            QVERIFY(writeFile(dir.filePath("Game_Data/Managed/Assembly-CSharp.dll"), "mono"));
            QVERIFY(writeFile(dir.filePath("Game_Data/Managed/PhotonUnityNetworking.dll"), "pun"));
            QVERIFY(writeFile(dir.filePath("Game_Data/Managed/PhotonRealtime.dll"), "realtime"));
            QVERIFY(writeFile(dir.filePath("Game_Data/Managed/PhotonVoice.PUN.dll"), "voice"));
            UcPhotonConfig photon;
            photon.realtimeAppId = "11111111-1111-4111-8111-111111111111";
            photon.voiceAppId = "22222222-1111-4111-8111-222222222222";
            photon.nickname = "Nick";
            photon.verboseLog = true;
            const auto kit = bundledSteamApiDll(SteamApiMode::UcOnline2, exe);
            QCOMPARE(changeSteamApiMode(root.path(), exe, "123", kit, SteamApiMode::UcOnline2, {},
                                        photon),
                     QString());
            QCOMPARE(read(plugin), expectedPlugin);
            QVERIFY(read(ini).endsWith("[Realtime]\nPhotonAppIdRealtime=11111111-1111-4111-8111-111111111111\n"
                                       "PhotonAppIdVoice=22222222-1111-4111-8111-222222222222\nNickname=Nick\n"
                                       "ForcedAuthType=0\nVerboseLog=1\n"));
            const QByteArray configured = read(ini);
            LibraryGame game;
            game.installPath = root.path();
            game.steamAppId = "123";
            game.ucPhotonConfig = photon;
            QVERIFY(setUcInstalledDlc(game, true));
            const auto options = ucOptions(root.path());
            QVERIFY(options && options->listInstalledDlc);
            QVERIFY(prepareUcMultiplayer(root.path(), "123", nullptr, &game));
            QVERIFY(setUcInstalledDlc(game, false));
            QCOMPARE(read(ini), configured);
            QVERIFY(QFile::remove(plugin));
            QVERIFY(prepareUcMultiplayer(root.path(), "123"));
            QCOMPARE(read(plugin), expectedPlugin);
            QCOMPARE(read(ini), configured);

            // A user-supplied plugin is preserved by restore.
            QVERIFY(writeFile(plugin, "my photon plugin"));
            QCOMPARE(changeSteamApiMode(root.path(), {}, {}, {}, SteamApiMode::Original), QString());
            QCOMPARE(read(plugin), "my photon plugin");
            QVERIFY(!QFileInfo::exists(ini));
        }

        {
            QTemporaryDir root;
            QVERIFY(root.isValid());
            const QDir dir(root.path());
            const auto exe = dir.filePath("Game.exe");
            const auto ini = dir.filePath("union-crax.ini");
            const auto plugin = dir.filePath(".sprout-uc-online2-plugins/photon_universal.dll");
            QVERIFY(dir.mkpath("Game_Data/Managed"));
            QVERIFY(writeFile(exe, peHeader()));
            QVERIFY(writeFile(dir.filePath("steam_api64.dll"), peHeader()));
            QVERIFY(writeFile(dir.filePath("Game_Data/Managed/Assembly-CSharp.dll"), "mono"));
            QVERIFY(writeFile(dir.filePath("Game_Data/Managed/Fusion.Realtime.dll"), "fusion"));
            UcPhotonConfig photon;
            photon.fusionAppId = "33333333-1111-4111-8111-333333333333";
            const auto kit = bundledSteamApiDll(SteamApiMode::UcOnline2, exe);
            QCOMPARE(changeSteamApiMode(root.path(), exe, "123", kit, SteamApiMode::UcOnline2, {},
                                        photon),
                     QString());
            QVERIFY(read(ini).endsWith("[Fusion]\nPhotonAppIdFusion=33333333-1111-4111-8111-333333333333\n"
                                       "ForcedAuthType=0\n"));
            QCOMPARE(read(plugin), expectedPlugin);
            QCOMPARE(changeSteamApiMode(root.path(), {}, {}, {}, SteamApiMode::Original), QString());
            QVERIFY(!QFileInfo::exists(plugin));
        }

        {
            QTemporaryDir root;
            QVERIFY(root.isValid());
            const QDir dir(root.path());
            const auto exe = dir.filePath("Game.exe");
            const auto ini = dir.filePath("union-crax.ini");
            const auto plugin = dir.filePath(".sprout-uc-online2-plugins/photon_universal.dll");
            QVERIFY(dir.mkpath("Game_Data/Managed"));
            QVERIFY(writeFile(exe, peHeader()));
            QVERIFY(writeFile(dir.filePath("steam_api64.dll"), peHeader()));
            QVERIFY(writeFile(dir.filePath("Game_Data/Managed/Assembly-CSharp.dll"), "mono"));
            QVERIFY(writeFile(dir.filePath("Game_Data/Managed/PhotonRealtime.dll"), "realtime"));
            UcPhotonConfig keep;
            keep.keepGameApp = true;
            keep.verboseLog = true;
            const auto kit = bundledSteamApiDll(SteamApiMode::UcOnline2, exe);
            QCOMPARE(changeSteamApiMode(root.path(), exe, "123", kit, SteamApiMode::UcOnline2, {},
                                        keep),
                     QString());
            QVERIFY(read(ini).endsWith("[Realtime]\nKeepGameApp=1\nVerboseLog=1\n"));
            QCOMPARE(read(plugin), expectedPlugin);
            QCOMPARE(changeSteamApiMode(root.path(), {}, {}, {}, SteamApiMode::Original), QString());
            QVERIFY(!QFileInfo::exists(plugin));
        }

        {
            QTemporaryDir root;
            QVERIFY(root.isValid());
            const QDir dir(root.path());
            const auto exe = dir.filePath("Game.exe");
            const auto ini = dir.filePath("union-crax.ini");
            const auto plugin = dir.filePath(".sprout-uc-online2-plugins/photon_universal.dll");
            QVERIFY(dir.mkpath("Game_Data/Managed"));
            QVERIFY(writeFile(exe, peHeader()));
            QVERIFY(writeFile(dir.filePath("steam_api64.dll"), peHeader()));
            QVERIFY(writeFile(dir.filePath("Game_Data/Managed/Assembly-CSharp.dll"), "mono"));
            QVERIFY(writeFile(dir.filePath("Game_Data/Managed/PhotonUnityNetworking.dll"), "pun"));
            QVERIFY(writeFile(dir.filePath("Game_Data/Managed/PhotonVoice.PUN.dll"), "voice"));
            const auto kit = bundledSteamApiDll(SteamApiMode::UcOnline2, exe);
            QCOMPARE(changeSteamApiMode(root.path(), exe, "123", kit, SteamApiMode::UcOnline2),
                     QString());
            QVERIFY(read(ini).endsWith("[Realtime]\nLocalMode=1\n"));
            QCOMPARE(read(plugin), expectedPlugin);
            QCOMPARE(changeSteamApiMode(root.path(), {}, {}, {}, SteamApiMode::Original), QString());
            QVERIFY(!QFileInfo::exists(plugin));
        }
    }

    void unityDetection()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QDir dir(root.path());
        QVERIFY(dir.mkpath("Game_Data/Plugins/x86_64"));
        QVERIFY(dir.mkpath("Game_Data/Managed"));
        QVERIFY(writeFile(dir.filePath("Game.exe"), peHeader()));
        QVERIFY(writeFile(dir.filePath("Game_Data/Managed/Assembly-CSharp.dll"), "assembly"));
        const auto library = QStringLiteral("Game_Data/Plugins/x86_64/steam_api64.dll");
        QVERIFY(writeFile(dir.filePath(library), peHeader()));
        auto game = detectGameComponents(root.path(), "Game.exe");
        QCOMPARE(game.windowsBits, 64);
        QCOMPARE(game.engine, "Unity");
        QCOMPARE(game.runtime, "Mono");
        QCOMPARE(game.steamLibraries, QStringList{library});
        QCOMPARE(game.services, QStringList{"Steamworks"});

        QVERIFY(writeFile(dir.filePath("GameAssembly.dll"), "assembly"));
        QVERIFY(writeFile(dir.filePath("Game_Data/ScriptingAssemblies.json"),
            R"({"names":["PhotonRealtime.dll","PhotonVoice.PUN.dll","PlayFabSDK.dll","coherence.Toolkit.dll"]})"));
        game = detectGameComponents(root.path(), "Game.exe");
        QCOMPARE(game.runtime, "IL2CPP");
        QCOMPARE(game.services, QStringList({"Steamworks", "Photon (Realtime, Voice)", "PlayFab", "coherence"}));
        QVERIFY(writeFile(dir.filePath("Game_Data/ScriptingAssemblies.json"), "invalid"));
        QVERIFY(detectGameComponents(root.path(), "Game.exe").photon.isEmpty());
    }

    void unrealBootstrapSteamLibrary()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QDir root(temp.path());
        const auto exe = root.filePath("Game.exe");
        const auto adjacent = root.filePath("steam_api64.dll");
        const auto engine = root.filePath("Engine/Binaries/ThirdParty/Steamworks/Steamv157/Win64/steam_api64.dll");
        const auto shipping = root.filePath("Game/Binaries/Win64/Game-Win64-Shipping.exe");
        QVERIFY(root.mkpath(QFileInfo(engine).path()));
        QVERIFY(root.mkpath(QFileInfo(shipping).path()));
        QVERIFY(writeFile(exe, peHeader()));
        QVERIFY(writeFile(adjacent, peHeader()));
        QVERIFY(writeFile(engine, peHeader()));
        const auto kit = bundledSteamApiDll(SteamApiMode::UcOnline2, exe);
        const auto uc = SteamApiMode::UcOnline2;
        // Simulate an existing install that picked the bootstrapper's copy.
        QCOMPARE(changeSteamApiMode(temp.path(), exe, "123", kit, uc), QString());
        QCOMPARE(activeSteamApiDll(temp.path(), exe), adjacent);
        QVERIFY(setUcSteamOverlay(temp.path(), false));
        QVERIFY(writeFile(shipping, peHeader()));
        const auto shippingId = QFileInfo(shipping).dir().filePath("steam_appid.txt");
        const auto shippingIni = QFileInfo(shipping).dir().filePath("union-crax.ini");
        const auto statePath = root.filePath(kSteamApiModeState);
        const auto read = [](const QString& path) {
            QFile file(path);
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        const auto originalState = read(statePath);
        const auto bootstrapDll = read(adjacent);
        const auto originalIni = read(root.filePath("union-crax.ini"));
        const auto plugin = root.filePath(".sprout-uc-online2-plugins/EOS_custom.dll");
        const auto originalPlugin = read(plugin);
        QVERIFY(!originalPlugin.isEmpty());
        QVERIFY(writeFile(shippingId, "previous-id\r\n"));
        const auto verifyRollback = [&] {
            QCOMPARE(read(shippingId), QByteArray("previous-id\r\n"));
            QVERIFY(!QFileInfo::exists(shippingIni));
            QCOMPARE(read(root.filePath("steam_appid.txt")), QByteArray("480"));
            QCOMPARE(read(root.filePath("union-crax.ini")), originalIni);
            QCOMPARE(read(plugin), originalPlugin);
            QCOMPARE(read(statePath), originalState);
            QCOMPARE(read(adjacent), bootstrapDll);
            QCOMPARE(read(adjacent + ".sprout-offline-original"), peHeader());
            QVERIFY(!QFileInfo::exists(engine + ".sprout-offline-original"));
        };
        QVERIFY(writeFile(engine, peHeader() + "different"));
        QVERIFY(!prepareUcMultiplayer(temp.path(), "123"));
        verifyRollback();
        QVERIFY(writeFile(engine, peHeader()));
#ifdef Q_OS_WIN
        // Reject the final state commit after both directories have changed.
        const auto path = QDir::toNativeSeparators(statePath);
        HANDLE lock = CreateFileW(path.toStdWString().c_str(), GENERIC_READ, FILE_SHARE_READ,
                                  nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        QVERIFY(lock != INVALID_HANDLE_VALUE);
        const bool migrated = prepareUcMultiplayer(temp.path(), "123");
        CloseHandle(lock);
        QVERIFY(!migrated);
        verifyRollback();
        QCOMPARE(read(engine), peHeader());
#endif
        QVERIFY(prepareUcMultiplayer(temp.path(), "123"));
        QCOMPARE(activeSteamApiDll(temp.path(), exe), engine);
        QVERIFY(ucSteamOverlay(temp.path()) == false);
        QVERIFY(prepareUcMultiplayer(temp.path(), "123"));
        QCOMPARE(changeSteamApiMode(temp.path(), {}, {}, {}, SteamApiMode::Original), QString());
        QCOMPARE(read(shippingId), QByteArray("previous-id\r\n"));

        QCOMPARE(changeSteamApiMode(temp.path(), exe, "123", kit, uc), QString());
        QCOMPARE(activeSteamApiDll(temp.path(), exe), engine);
        QCOMPARE(changeSteamApiMode(temp.path(), {}, {}, {}, SteamApiMode::Original), QString());
        for (const auto& path : {adjacent, engine}) {
            QFile file(path);
            QVERIFY(file.open(QIODevice::ReadOnly));
            QCOMPARE(file.readAll(), peHeader());
            QVERIFY(!QFileInfo::exists(path + ".sprout-offline-original"));
        }
    }

    void eosDetection()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QDir dir(root.path());
        QVERIFY(dir.mkpath("Game_Data/Plugins/x86_64"));
        QVERIFY(writeFile(dir.filePath("Game.exe"), peHeader()));
        QVERIFY(writeFile(dir.filePath("EOS_custom.dll"), peHeader()));
        const auto detect = [&] { return detectGameComponents(root.path(), "Game.exe"); };
        QVERIFY(!detect().eosSdk);
        const auto sdk = dir.filePath("Game_Data/Plugins/x86_64/EOSSDK-Win64-Shipping.dll");
        QVERIFY(writeFile(sdk, "invalid"));
        QVERIFY(!detect().eosSdk);
        QVERIFY(writeFile(sdk, peHeader()));
        QVERIFY(detect().eosSdk);
        QVERIFY(QFile::remove(sdk));
        QVERIFY(writeFile(dir.filePath("Game_Data/ScriptingAssemblies.json"),
                          R"({"names":["Epic.OnlineServices.dll"]})"));
        QCOMPARE(detect().services, QStringList{"Epic Online Services"});
    }

    void unityGamingServicesDetection()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QDir dir(root.path());
        QVERIFY(dir.mkpath("Game_Data"));
        QVERIFY(writeFile(dir.filePath("Game.exe"), peHeader()));
        QVERIFY(writeFile(dir.filePath("GameAssembly.dll"), "il2cpp"));
        auto detected = detectGameComponents(root.path(), "Game.exe");
        QCOMPARE(detected.runtime, QStringLiteral("IL2CPP"));
        QVERIFY(!detected.unityGamingServices);
        QVERIFY(writeFile(dir.filePath("GameAssembly.dll"),
                          "prefix Unity.Services.Authentication suffix"));
        detected = detectGameComponents(root.path(), "Game.exe");
        QVERIFY(detected.unityGamingServices);
        QVERIFY(detected.services.contains(QStringLiteral("Unity Gaming Services")));
        QVERIFY(writeFile(dir.filePath("GameAssembly.dll"), "plain"));
        QVERIFY(writeFile(dir.filePath("Game_Data/ScriptingAssemblies.json"),
                          R"({"names":["Unity.Services.Authentication.dll"]})"));
        detected = detectGameComponents(root.path(), "Game.exe");
        QVERIFY(detected.unityGamingServices);
    }

    void unrealShippingSteamLibrary()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QDir root(temp.path());
        const QString exeRel = "RaccoonGame/Binaries/Win64/RaccoonGame-Win64-Shipping.exe";
        const auto exe = root.filePath(exeRel);
        const auto exeDir = root.filePath("RaccoonGame/Binaries/Win64");
        const auto adjacent = root.filePath("RaccoonGame/Binaries/Win64/steam_api64.dll");
        const auto engine = root.filePath("Engine/Binaries/ThirdParty/Steamworks/Steamv164/Win64/steam_api64.dll");
        QVERIFY(root.mkpath(exeDir));
        QVERIFY(root.mkpath(QFileInfo(engine).path()));
        QVERIFY(writeFile(exe, peHeader()));
        QVERIFY(writeFile(adjacent, peHeader()));
        QVERIFY(writeFile(engine, peHeader()));
        const auto kit = bundledSteamApiDll(SteamApiMode::UcOnline2, exe);
        QCOMPARE(changeSteamApiMode(root.path(), exe, "2870790", kit, SteamApiMode::UcOnline2), QString());
        QCOMPARE(activeSteamApiDll(root.path(), exe), engine);
        QVERIFY(QFileInfo::exists(exeDir + "/union-crax.ini"));
        QVERIFY(QFileInfo::exists(exeDir + "/.sprout-uc-online2-plugins/EOS_custom.dll"));
        QVERIFY(!QFileInfo::exists(root.filePath("union-crax.ini")));
        QFile untouched(adjacent);
        QVERIFY(untouched.open(QIODevice::ReadOnly));
        QCOMPARE(untouched.readAll(), peHeader());
        untouched.close();
        QCOMPARE(changeSteamApiMode(root.path(), {}, {}, {}, SteamApiMode::Original), QString());
        QFile restoredEngine(engine);
        QVERIFY(restoredEngine.open(QIODevice::ReadOnly));
        QCOMPARE(restoredEngine.readAll(), peHeader());
        QVERIFY(!QFileInfo::exists(engine + ".sprout-offline-original"));
        QVERIFY(!QFileInfo::exists(exeDir + "/union-crax.ini"));
        QVERIFY(!QFileInfo::exists(exeDir + "/.sprout-uc-online2-plugins"));
    }

    void ucMigratesLegacyUnrealLayouts()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QDir dir(root.path());
        const QString exeRel = "RaccoonGame/Binaries/Win64/RaccoonGame-Win64-Shipping.exe";
        const auto exe = dir.filePath(exeRel);
        const auto exeDir = dir.filePath("RaccoonGame/Binaries/Win64");
        const auto adjacent = dir.filePath("RaccoonGame/Binaries/Win64/steam_api64.dll");
        const auto engine = dir.filePath("Engine/Binaries/ThirdParty/Steamworks/Steamv164/Win64/steam_api64.dll");
        QVERIFY(dir.mkpath(exeDir));
        QVERIFY(dir.mkpath(QFileInfo(engine).path()));
        const QByteArray original = peHeader();
        const QByteArray replacement = original + "uc";
        const auto hash = [](const QByteArray& data) {
            return QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
        };
        QVERIFY(writeFile(exe, original));
        QVERIFY(writeFile(adjacent, replacement));
        QVERIFY(writeFile(adjacent + ".sprout-offline-original", original));
        QVERIFY(writeFile(engine, original));
        const QString appId = exeDir + "/steam_appid.txt";
        const QString config = exeDir + "/union-crax.ini";
        const QString plugin = exeDir + "/.sprout-uc-online2-plugins/EOS_custom.dll";
        const QByteArray oldPlugin = "old bundled plugin";
        QVERIFY(writeFile(appId, "480"));
        QVERIFY(writeFile(config,
            "[Settings]\nAppId=480\nogAppId=2870790\nForceOwnership=false\n"
            "EmulateTicket=true\nPassthroughTicket=false\nGetStubbedLol=false\nLocalSaves=true\n"
            "PluginsFolder=.sprout-uc-online2-plugins\nLoadOverlay=yes\n[DLC]\nUnlockAll=1\n"));
        QVERIFY(QDir(exeDir).mkpath(".sprout-uc-online2-plugins"));
        QVERIFY(writeFile(plugin, oldPlugin));
        const QJsonObject legacy{
            {"dll", "RaccoonGame/Binaries/Win64/steam_api64.dll"},
            {"replacement", hash(replacement)},
            {"appId", "2870790"},
            {"onlineFix", false},
            {"executable", exeRel},
            {"originalHash", hash(original)},
            {"mode", "uc-online2"},
            {"plugin", ".sprout-uc-online2-plugins/EOS_custom.dll"},
            {"pluginReplacement", hash(oldPlugin)},
            {"pluginFolderCreated", true},
        };
        QVERIFY(writeFile(dir.filePath(kSteamApiModeState), QJsonDocument(legacy).toJson()));
        QVERIFY(prepareUcMultiplayer(root.path(), "2870790"));
        QCOMPARE(activeSteamApiDll(root.path(), exe), engine);
        QFile adjacentRestored(adjacent);
        QVERIFY(adjacentRestored.open(QIODevice::ReadOnly));
        QCOMPARE(adjacentRestored.readAll(), original);
        adjacentRestored.close();
        QVERIFY(!QFileInfo::exists(adjacent + ".sprout-offline-original"));
        QFile engineReplaced(engine);
        QVERIFY(engineReplaced.open(QIODevice::ReadOnly));
        QCOMPARE(engineReplaced.readAll(), replacement);
        engineReplaced.close();
        QFile resource(QStringLiteral(":/uc-online2/plugins/EOS_custom.dll"));
        QVERIFY(resource.open(QIODevice::ReadOnly));
        const QByteArray expectedPlugin = resource.readAll();
        QFile installedPlugin(plugin);
        QVERIFY(installedPlugin.open(QIODevice::ReadOnly));
        QCOMPARE(installedPlugin.readAll(), expectedPlugin);
        installedPlugin.close();
        QCOMPARE(changeSteamApiMode(root.path(), {}, {}, {}, SteamApiMode::Original), QString());
        QFile engineRestored(engine);
        QVERIFY(engineRestored.open(QIODevice::ReadOnly));
        QCOMPARE(engineRestored.readAll(), original);
        QVERIFY(!QFileInfo::exists(engine + ".sprout-offline-original"));
        QVERIFY(!QFileInfo::exists(plugin));
        QVERIFY(!QFileInfo::exists(config));
        QVERIFY(!QFileInfo::exists(appId));
    }

    void unrealDetection()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QDir dir(root.path());
        const QString dll = "Engine/Binaries/ThirdParty/Steamworks/Steamv153/Win64/steam_api64.dll";
        const QString exe = "Game/Binaries/Win64/Game-Win64-Shipping.exe";
        QVERIFY(dir.mkpath(QFileInfo(exe).path()));
        QVERIFY(dir.mkpath(QFileInfo(dll).path()));
        QVERIFY(writeFile(dir.filePath(exe), peHeader()));
        QVERIFY(writeFile(dir.filePath(dll), peHeader()));
        const auto game = detectGameComponents(root.path(), dir.filePath(exe));
        QCOMPARE(game.engine, "Unreal Engine");
        QCOMPARE(game.steamLibraries, QStringList{dll});
        QCOMPARE(game.services, QStringList{"Steamworks"});
        QVERIFY(dir.mkpath("Engine/Binaries/Win64"));
        QVERIFY(writeFile(dir.filePath("Engine/Binaries/Win64/EOSSDK-Win64-Shipping.dll"), peHeader()));
        const auto withEos = detectGameComponents(root.path(), dir.filePath(exe));
        QVERIFY(withEos.eosSdk);
        QCOMPARE(withEos.services, QStringList({"Steamworks", "Epic Online Services"}));
    }

    void nativeAndUnknownDetection()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QTemporaryDir other;
        QVERIFY(other.isValid());
        QVERIFY(writeFile(other.filePath("Other.exe"), peHeader()));
        QCOMPARE(detectGameComponents(root.path(), other.filePath("Other.exe")).windowsBits, 0);
        QVERIFY(writeFile(root.filePath("Game.x86_64"), elfHeader()));
        QVERIFY(writeFile(root.filePath("Game.pck"), "GDPC"));
        QVERIFY(writeFile(root.filePath("libsteam_api.so"), elfHeader()));
        const auto game = detectGameComponents(root.path(), "Game.x86_64");
        QCOMPARE(game.engine, "Godot");
        QCOMPARE(game.elfBits, 64);
        QCOMPARE(game.windowsBits, 0);
        QCOMPARE(game.services, QStringList{"Steamworks"});
        auto x86 = peHeader();
        x86.replace(0x44, 2, QByteArray("\x4c\x01", 2));
        QVERIFY(writeFile(root.filePath("Other.exe"), x86));
        QVERIFY(writeFile(root.filePath("steam_api.dll"), peHeader()));
        const auto unknown = detectGameComponents(root.path(), "Other.exe");
        QCOMPARE(unknown.windowsBits, 32);
        QVERIFY(unknown.engine.isEmpty());
        QVERIFY(unknown.services.isEmpty());
    }

    void legacyOfflineUpgrade()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto exe = root.filePath("Game.exe");
        const auto dll = root.filePath("steam_api64.dll");
        const auto appId = root.filePath("steam_appid.txt");
        const auto offline = peHeader() + "old";
        const auto hash = QCryptographicHash::hash(offline, QCryptographicHash::Sha256).toHex();
        // v0.3.23 stored neither the executable nor the original DLL hash.
        const QJsonObject legacy{{"dll", "steam_api64.dll"}, {"appId", "123"},
                                 {"replacement", QString::fromLatin1(hash)}, {"onlineFix", false}};
        QVERIFY(writeFile(exe, peHeader()));
        QVERIFY(writeFile(dll, offline));
        QVERIFY(writeFile(dll + ".sprout-offline-original", peHeader()));
        QVERIFY(writeFile(appId, "123"));
        QVERIFY(writeFile(root.filePath(".sprout-offline.json"), QJsonDocument(legacy).toJson()));
        QCOMPARE(activeSteamApiDll(root.path(), exe), dll);
        QCOMPARE(installedSteamApiMode(root.path()), SteamApiMode::Offline);
        const auto bundled = bundledSteamApiDll(SteamApiMode::UcOnline2, exe);
        QCOMPARE(changeSteamApiMode(root.path(), exe, "123", bundled, SteamApiMode::UcOnline2), QString());
        QCOMPARE(managedSteamExecutable(root.path()), exe);
        QVERIFY(writeFile(appId, "updated"));
        QCOMPARE(changeSteamApiMode(root.path(), {}, {}, {}, SteamApiMode::Original), QString());
        QVERIFY(!QFileInfo::exists(appId));
        const auto edits = QDir(root.path()).entryList({"steam_appid.txt.sprout-edited-*"}, QDir::Files);
        QCOMPARE(edits.size(), 1);
        QFile edited(root.filePath(edits.first()));
        QVERIFY(edited.open(QIODevice::ReadOnly));
        QCOMPARE(edited.readAll(), "updated");
        QFile original(dll);
        QVERIFY(original.open(QIODevice::ReadOnly));
        QCOMPARE(original.readAll(), peHeader());
    }

    void bundledUcDlls()
    {
        for (const bool x86 : {true, false}) {
            QTemporaryDir root;
            QVERIFY(root.isValid());
            const auto exe = root.filePath("Game.exe");
            auto pe = peHeader();
            if (x86)
                pe.replace(0x44, 2, QByteArray("\x4c\x01", 2));
            const auto dll = root.filePath(x86 ? "steam_api.dll" : "steam_api64.dll");
            QVERIFY(writeFile(exe, pe));
            QVERIFY(writeFile(dll, pe));
            const auto bundled = bundledSteamApiDll(SteamApiMode::UcOnline2, exe);
            QCOMPARE(changeSteamApiMode(root.path(), exe, "123", bundled, SteamApiMode::UcOnline2), QString());
            QCOMPARE(activeSteamApiDll(root.path(), exe), dll);
            QCOMPARE(QFileInfo(dll).size(), QFileInfo(bundled).size());
            QCOMPARE(changeSteamApiMode(root.path(), {}, {}, {}, SteamApiMode::Original), QString());
            QVERIFY(!QFileInfo::exists(root.filePath("steam_appid.txt")));
            QVERIFY(!QFileInfo::exists(root.filePath("union-crax.ini")));
        }
    }

    void ucNestedDllWithOnlineFix_data()
    {
        QTest::addColumn<bool>("withLoader");
        QTest::newRow("overlay") << true;
        QTest::newRow("ini-only") << false;
    }

    void ucNestedDllWithOnlineFix()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QVERIFY(QDir(root.path()).mkpath("Game/Binaries/Win64"));
        QVERIFY(QDir(root.path()).mkpath("Engine/Steam/Win64"));
        const QString exe = root.filePath("Game/Binaries/Win64/Game.exe");
        const QString dll = root.filePath("Engine/Steam/Win64/steam_api64.dll");
        const QString replacement = root.filePath("replacement.dll");
        const QDir dir = QFileInfo(exe).dir();
        const auto appId = dir.filePath("steam_appid.txt");
        const auto config = dir.filePath("union-crax.ini");
        const auto fix = dir.filePath("OnlineFix64.dll");
        QVERIFY(writeFile(exe, peHeader()));
        QVERIFY(writeFile(dll, peHeader()));
        QVERIFY(writeFile(replacement, peHeader() + "uc"));
        QVERIFY(writeFile(appId, "old"));
        QFETCH(bool, withLoader);
        if (withLoader)
            QVERIFY(writeFile(fix, "overlay"));
        QVERIFY(writeFile(dir.filePath("OnlineFix.ini"), "[Main]"));
        QVERIFY(detectOnlineFixOverlay(root.path()).enabled);

        QCOMPARE(changeSteamApiMode(root.path(), exe, "123", replacement, SteamApiMode::UcOnline2), QString());
        QVERIFY(!detectOnlineFixOverlay(root.path()).enabled);
        QVERIFY(!QFileInfo::exists(fix));
        QVERIFY(QFileInfo::exists(config));
        QVERIFY(!QFileInfo::exists(root.filePath("Engine/Steam/Win64/union-crax.ini")));
        QCOMPARE(activeSteamApiDll(root.path(), exe), dll);
        QVERIFY(writeFile(appId, "123\r\n"));
        QCOMPARE(activeSteamApiDll(root.path(), "Game/Binaries/Win64/Game.exe"), dll);
        QVERIFY(writeFile(dir.filePath("Other.exe"), peHeader()));
        QVERIFY(activeSteamApiDll(root.path(), dir.filePath("Other.exe")).isEmpty());
        QVERIFY(writeFile(config, "changed"));
        QVERIFY(activeSteamApiDll(root.path(), exe).isEmpty());

        QCOMPARE(changeSteamApiMode(root.path(), {}, {}, {}, SteamApiMode::Original), QString());
        QVERIFY(detectOnlineFixOverlay(root.path()).enabled);
        QCOMPARE(QFileInfo::exists(fix), withLoader);
        QVERIFY(!QFileInfo::exists(config));
        const auto copies = dir.entryList({"union-crax.ini.sprout-edited-*"}, QDir::Files);
        QCOMPARE(copies.size(), 1);
        QFile edits(dir.filePath(copies.first()));
        QVERIFY(edits.open(QIODevice::ReadOnly));
        QCOMPARE(edits.readAll(), "changed");
        QVERIFY(dir.entryList({"steam_appid.txt.sprout-edited-*"}, QDir::Files).isEmpty());
        QFile previous(appId);
        QVERIFY(previous.open(QIODevice::ReadOnly));
        QCOMPARE(previous.readAll(), "old");
        QFile original(dll);
        QVERIFY(original.open(QIODevice::ReadOnly));
        QCOMPARE(original.readAll(), peHeader());
    }

    void ucRejectsAmbiguousAndDamagedFiles()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto exe = root.filePath("Game.exe");
        const auto replacement = root.filePath("replacement.dll");
        QVERIFY(writeFile(exe, peHeader()));
        QVERIFY(writeFile(replacement, peHeader() + "uc"));
        for (const QString& name : {QStringLiteral("a"), QStringLiteral("b")}) {
            QVERIFY(QDir(root.path()).mkdir(name));
            QVERIFY(writeFile(root.filePath(name + "/steam_api64.dll"), peHeader()));
        }
        QVERIFY(!changeSteamApiMode(root.path(), exe, "123", replacement, SteamApiMode::UcOnline2).isEmpty());
        QCOMPARE(installedSteamApiMode(root.path()), SteamApiMode::Original);
        QVERIFY(!QFileInfo::exists(root.filePath("union-crax.ini")));
        QVERIFY(QFile::remove(root.filePath("b/steam_api64.dll")));
        QCOMPARE(changeSteamApiMode(root.path(), exe, "123", replacement, SteamApiMode::UcOnline2), QString());
        QCOMPARE(changeSteamApiMode(root.path(), exe, "123", replacement, SteamApiMode::Offline), QString());
        QCOMPARE(installedSteamApiMode(root.path()), SteamApiMode::Offline);
        QVERIFY(QFile::exists(root.filePath("a/steam_appid.txt")));
        QVERIFY(!QFile::exists(root.filePath("steam_appid.txt")));
        QCOMPARE(changeSteamApiMode(root.path(), exe, "123", replacement, SteamApiMode::UcOnline2), QString());
        QVERIFY(!QFile::exists(root.filePath("a/steam_appid.txt")));
        QVERIFY(writeFile(root.filePath("a/steam_api64.dll.sprout-offline-original"), "damaged"));
        QVERIFY(!changeSteamApiMode(root.path(), {}, {}, {}, SteamApiMode::Original).isEmpty());
        QVERIFY(!activeSteamApiDll(root.path(), exe).isEmpty());
    }

    void offlineModeReplacesTheDllTheGameLoads_data()
    {
        // Where engines keep the Steam API DLL, relative to the install folder.
        QTest::addColumn<QString>("dllPath");
        QTest::newRow("beside the executable") << "steam_api64.dll";
        QTest::newRow("Unity") << "Game_Data/Plugins/x86_64/steam_api64.dll";
        QTest::newRow("Unreal") << "Engine/Binaries/ThirdParty/Steamworks/Steamv153/Win64/steam_api64.dll";
    }

    void offlineModeReplacesTheDllTheGameLoads()
    {
        QFETCH(QString, dllPath);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QDir dir(root.path());
        const QString exe = dir.filePath("Game.exe");
        const QString dll = dir.filePath(dllPath);
        const QString appId = QFileInfo(dll).dir().filePath("steam_appid.txt");
        const QString replacement = dir.filePath("replacement.dll");
        const QByteArray original = peHeader() + "original";
        QVERIFY(QDir().mkpath(QFileInfo(dll).path()));
        QVERIFY(writeFile(exe, peHeader()));
        QVERIFY(writeFile(dll, original));
        QVERIFY(writeFile(replacement, peHeader() + "replacement"));
        QVERIFY(writeFile(dir.filePath(".arachnel-steamidra-files"),
            QStringLiteral(R"({"version":1,"depots":[{"files":[{"path":"%1","size":%2}]}]})")
                .arg(dllPath).arg(original.size()).toUtf8()));

        QCOMPARE(changeSteamApiMode(root.path(), exe, "123", replacement, SteamApiMode::Offline), QString());
        QFile replaced(dll);
        QVERIFY(replaced.open(QIODevice::ReadOnly));
        QCOMPARE(replaced.readAll(), peHeader() + "replacement");
        replaced.close();
        QFile written(appId);
        QVERIFY(written.open(QIODevice::ReadOnly));
        QCOMPARE(written.readAll(), QByteArray("123"));
        written.close();
        QCOMPARE(QFileInfo(activeSteamApiDll(root.path(), {})).canonicalFilePath(), QFileInfo(dll).canonicalFilePath());
        // Health looks at the root executable, which is not beside the DLL in every layout.
        const LibraryHealthInput input{root.path(), {}, exe, {}, {}};
        QVERIFY(!hasIssue(checkLibraryHealth(input), QStringLiteral("wrong-size")));

        QCOMPARE(changeSteamApiMode(root.path(), {}, {}, {}, SteamApiMode::Original), QString());
        QFile restored(dll);
        QVERIFY(restored.open(QIODevice::ReadOnly));
        QCOMPARE(restored.readAll(), original);
        QVERIFY(!QFile::exists(appId));
        QVERIFY(installedSteamApiMode(root.path()) == SteamApiMode::Original);
    }

    void offlineModePrefersUnityEngineLibraryOverRootDuplicate()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QDir dir(root.path());
        const QString exe = dir.filePath("Game.exe");
        const QString rootDll = dir.filePath("steam_api64.dll");
        const QString dataDll = dir.filePath("Game_Data/Plugins/x86_64/steam_api64.dll");
        const QByteArray original = peHeader() + "original";
        const QByteArray replacement = peHeader() + "replacement";
        QVERIFY(dir.mkpath("Game_Data/Plugins/x86_64"));
        QVERIFY(writeFile(exe, peHeader()));
        QVERIFY(writeFile(rootDll, original));
        QVERIFY(writeFile(dataDll, original));
        const QString replacementFile = dir.filePath("replacement.dll");
        QVERIFY(writeFile(replacementFile, replacement));

        QCOMPARE(changeSteamApiMode(root.path(), exe, "123", replacementFile,
                                    SteamApiMode::Offline), QString());
        QCOMPARE(activeSteamApiDll(root.path(), exe), dataDll);
        QFile replaced(dataDll);
        QVERIFY(replaced.open(QIODevice::ReadOnly));
        QCOMPARE(replaced.readAll(), replacement);
        replaced.close();
        QFile untouched(rootDll);
        QVERIFY(untouched.open(QIODevice::ReadOnly));
        QCOMPARE(untouched.readAll(), original);
        untouched.close();
        QVERIFY(!QFile::exists(dir.filePath("steam_appid.txt")));
        QVERIFY(QFile::exists(QFileInfo(dataDll).dir().filePath("steam_appid.txt")));

        QCOMPARE(changeSteamApiMode(root.path(), {}, {}, {}, SteamApiMode::Original), QString());
        QFile restored(dataDll);
        QVERIFY(restored.open(QIODevice::ReadOnly));
        QCOMPARE(restored.readAll(), original);
        restored.close();
        QVERIFY(!QFile::exists(QFileInfo(dataDll).dir().filePath("steam_appid.txt")));
        QVERIFY(installedSteamApiMode(root.path()) == SteamApiMode::Original);
    }

    void offlineModePrefersUnrealShippingLibraryOverRootDuplicate()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QDir dir(root.path());
        const QString exe = dir.filePath("Game.exe");
        const QString shipping = dir.filePath("Game/Binaries/Win64/Game-Win64-Shipping.exe");
        const QString rootDll = dir.filePath("steam_api64.dll");
        const QString engineDll =
            dir.filePath("Engine/Binaries/ThirdParty/Steamworks/Steamv153/Win64/steam_api64.dll");
        const QByteArray original = peHeader() + "original";
        const QByteArray replacement = peHeader() + "replacement";
        QVERIFY(dir.mkpath("Game/Binaries/Win64"));
        QVERIFY(dir.mkpath("Engine/Binaries/ThirdParty/Steamworks/Steamv153/Win64"));
        QVERIFY(writeFile(exe, peHeader()));
        QVERIFY(writeFile(shipping, peHeader()));
        QVERIFY(writeFile(rootDll, original));
        QVERIFY(writeFile(engineDll, original));
        const QString replacementFile = dir.filePath("replacement.dll");
        QVERIFY(writeFile(replacementFile, replacement));

        QCOMPARE(changeSteamApiMode(root.path(), exe, "123", replacementFile,
                                    SteamApiMode::Offline), QString());
        QCOMPARE(activeSteamApiDll(root.path(), exe), engineDll);
        QFile replaced(engineDll);
        QVERIFY(replaced.open(QIODevice::ReadOnly));
        QCOMPARE(replaced.readAll(), replacement);
        replaced.close();
        QFile untouched(rootDll);
        QVERIFY(untouched.open(QIODevice::ReadOnly));
        QCOMPARE(untouched.readAll(), original);
        untouched.close();
        QVERIFY(QFile::exists(QFileInfo(engineDll).dir().filePath("steam_appid.txt")));

        QCOMPARE(changeSteamApiMode(root.path(), {}, {}, {}, SteamApiMode::Original), QString());
        QFile restored(engineDll);
        QVERIFY(restored.open(QIODevice::ReadOnly));
        QCOMPARE(restored.readAll(), original);
        restored.close();
        QVERIFY(installedSteamApiMode(root.path()) == SteamApiMode::Original);
    }

    void offlineModeMigratesRootDuplicateToUnityLibrary()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QDir dir(root.path());
        const QString exeRel = QStringLiteral("Game.exe");
        const QString exe = dir.filePath(exeRel);
        const QString rootDll = dir.filePath(QStringLiteral("steam_api64.dll"));
        const QString dataDll = dir.filePath(QStringLiteral("Game_Data/Plugins/x86_64/steam_api64.dll"));
        const QByteArray original = peHeader() + "original";
        const QByteArray replacement = peHeader() + "replacement";
        const auto hash = [](const QByteArray& data) {
            return QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
        };
        QVERIFY(dir.mkpath(QStringLiteral("Game_Data/Plugins/x86_64")));
        QVERIFY(writeFile(exe, peHeader()));
        QVERIFY(writeFile(rootDll, replacement));
        QVERIFY(writeFile(rootDll + QStringLiteral(".sprout-offline-original"), original));
        QVERIFY(writeFile(dataDll, original));
        QVERIFY(writeFile(dir.filePath(QStringLiteral("steam_appid.txt")), "123"));
        const QJsonObject legacy{
            {"dll", "steam_api64.dll"},
            {"replacement", hash(replacement)},
            {"appId", "123"},
            {"onlineFix", false},
            {"executable", exeRel},
            {"originalHash", hash(original)},
        };
        QVERIFY(writeFile(dir.filePath(QStringLiteral(".sprout-offline.json")),
                          QJsonDocument(legacy).toJson()));

        // An unreadable destination must leave the legacy restore point usable.
        const auto blocked = QFileInfo(dataDll).dir().filePath("steam_appid.txt");
        QVERIFY(dir.mkdir(blocked));
        QVERIFY(!prepareOfflineMode(root.path()));
        QVERIFY(QFileInfo::exists(rootDll + QStringLiteral(".sprout-offline-original")));
        QVERIFY(!QFileInfo::exists(dataDll + QStringLiteral(".sprout-offline-original")));
        QVERIFY(QFileInfo::exists(dir.filePath("steam_appid.txt")));
        QVERIFY(dir.rmdir(blocked));
#ifdef Q_OS_WIN
        // Permit reads but deny replacement of the state file at commit time.
        const auto path = QDir::toNativeSeparators(dir.filePath(".sprout-offline.json"));
        HANDLE lock = CreateFileW(path.toStdWString().c_str(), GENERIC_READ, FILE_SHARE_READ,
                                  nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        QVERIFY(lock != INVALID_HANDLE_VALUE);
        const bool migrated = prepareOfflineMode(root.path());
        CloseHandle(lock);
        QVERIFY(!migrated);
        QVERIFY(QFileInfo::exists(rootDll + QStringLiteral(".sprout-offline-original")));
        QVERIFY(!QFileInfo::exists(dataDll + QStringLiteral(".sprout-offline-original")));
        QVERIFY(QFileInfo::exists(dir.filePath("steam_appid.txt")));
        QVERIFY(!QFileInfo::exists(blocked));
#endif
        QVERIFY(prepareOfflineMode(root.path()));
        QCOMPARE(activeSteamApiDll(root.path(), exe), dataDll);
        QFile replaced(dataDll);
        QVERIFY(replaced.open(QIODevice::ReadOnly));
        QCOMPARE(replaced.readAll(), replacement);
        replaced.close();
        QFile restoredRoot(rootDll);
        QVERIFY(restoredRoot.open(QIODevice::ReadOnly));
        QCOMPARE(restoredRoot.readAll(), original);
        restoredRoot.close();
        QVERIFY(!QFileInfo::exists(rootDll + QStringLiteral(".sprout-offline-original")));
        QVERIFY(!QFileInfo::exists(dir.filePath(QStringLiteral("steam_appid.txt"))));
        QVERIFY(QFileInfo::exists(QFileInfo(dataDll).dir().filePath(QStringLiteral("steam_appid.txt"))));

        QCOMPARE(changeSteamApiMode(root.path(), {}, {}, {}, SteamApiMode::Original), QString());
        QFile restored(dataDll);
        QVERIFY(restored.open(QIODevice::ReadOnly));
        QCOMPARE(restored.readAll(), original);
        restored.close();
        QVERIFY(!QFileInfo::exists(QFileInfo(dataDll).dir().filePath(QStringLiteral("steam_appid.txt"))));
    }

    void nestedUnrealOfflineMode()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QDir package(root.filePath("WindowsNoEditor"));
        const auto exe = package.filePath("Game.exe");
        const auto shipping = package.filePath("Game/Binaries/Win64/Game-Win64-Shipping.exe");
        const auto adjacent = package.filePath("steam_api64.dll");
        const auto sdk = package.filePath("Engine/Binaries/ThirdParty/Steamworks/Steamv151/Win64/steam_api64.dll");
        const auto replacement = root.filePath("replacement.dll");
        QVERIFY(package.mkpath("Game/Binaries/Win64"));
        QVERIFY(package.mkpath("Engine/Binaries/ThirdParty/Steamworks/Steamv151/Win64"));
        QVERIFY(writeFile(exe, peHeader()));
        QVERIFY(writeFile(adjacent, peHeader()));
        QVERIFY(writeFile(replacement, peHeader() + "replacement"));
        const auto offline = SteamApiMode::Offline;
        QCOMPARE(changeSteamApiMode(root.path(), exe, "123", replacement, offline), QString());
        QCOMPARE(activeSteamApiDll(root.path(), exe), adjacent);
        QVERIFY(writeFile(shipping, peHeader()));
        QVERIFY(writeFile(sdk, peHeader() + "unrelated"));
        QCOMPARE(managedRuntimeExecutable(root.path(), exe), shipping);
        QVERIFY(!prepareOfflineMode(root.path()));
        QVERIFY(writeFile(sdk, peHeader()));
        QVERIFY(prepareOfflineMode(root.path()));
        QCOMPARE(activeSteamApiDll(root.path(), exe), sdk);
        QVERIFY(prepareOfflineMode(root.path()));
        QCOMPARE(changeSteamApiMode(root.path(), {}, {}, {}, SteamApiMode::Original), QString());
        QCOMPARE(changeSteamApiMode(root.path(), shipping, "123", replacement, offline), QString());
        QCOMPARE(activeSteamApiDll(root.path(), shipping), sdk);
        QCOMPARE(changeSteamApiMode(root.path(), {}, {}, {}, SteamApiMode::Original), QString());
        QCOMPARE(changeSteamApiMode(root.path(), exe, "123", replacement, offline), QString());
        QCOMPARE(activeSteamApiDll(root.path(), exe), sdk);
    }

    void offlineModeMigratesRootDuplicateToUnrealShippingLibrary()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QDir dir(root.path());
        const QString exe = dir.filePath(QStringLiteral("Game/Binaries/Win64/Game-Win64-Shipping.exe"));
        const QString rootDll = dir.filePath(QStringLiteral("steam_api64.dll"));
        const QString engineDll =
            dir.filePath(QStringLiteral("Engine/Binaries/ThirdParty/Steamworks/Steamv153/Win64/steam_api64.dll"));
        const QByteArray original = peHeader() + "original";
        const QByteArray replacement = peHeader() + "replacement";
        const auto hash = [](const QByteArray& data) {
            return QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
        };
        QVERIFY(dir.mkpath(QStringLiteral("Game/Binaries/Win64")));
        QVERIFY(dir.mkpath(QStringLiteral("Engine/Binaries/ThirdParty/Steamworks/Steamv153/Win64")));
        QVERIFY(writeFile(exe, peHeader()));
        QVERIFY(writeFile(rootDll, replacement));
        QVERIFY(writeFile(rootDll + QStringLiteral(".sprout-offline-original"), original));
        QVERIFY(writeFile(engineDll, original));
        QVERIFY(writeFile(dir.filePath(QStringLiteral("steam_appid.txt")), "123"));
        const QJsonObject legacy{
            {"dll", "steam_api64.dll"},
            {"replacement", hash(replacement)},
            {"appId", "123"},
            {"onlineFix", false},
            {"executable", "Game/Binaries/Win64/Game-Win64-Shipping.exe"},
            {"originalHash", hash(original)},
        };
        QVERIFY(writeFile(dir.filePath(QStringLiteral(".sprout-offline.json")),
                          QJsonDocument(legacy).toJson()));

        QVERIFY(prepareOfflineMode(root.path()));
        QCOMPARE(activeSteamApiDll(root.path(), exe), engineDll);
        QFile replaced(engineDll);
        QVERIFY(replaced.open(QIODevice::ReadOnly));
        QCOMPARE(replaced.readAll(), replacement);
        replaced.close();
        QFile restoredRoot(rootDll);
        QVERIFY(restoredRoot.open(QIODevice::ReadOnly));
        QCOMPARE(restoredRoot.readAll(), original);
        restoredRoot.close();
        QVERIFY(QFileInfo::exists(QFileInfo(engineDll).dir().filePath(QStringLiteral("steam_appid.txt"))));
        QVERIFY(!QFileInfo::exists(dir.filePath(QStringLiteral("steam_appid.txt"))));

        QCOMPARE(changeSteamApiMode(root.path(), {}, {}, {}, SteamApiMode::Original), QString());
        QFile restored(engineDll);
        QVERIFY(restored.open(QIODevice::ReadOnly));
        QCOMPARE(restored.readAll(), original);
        restored.close();
        QVERIFY(!QFileInfo::exists(QFileInfo(engineDll).dir().filePath(QStringLiteral("steam_appid.txt"))));
    }

    void offlineModeWithoutASteamApiDll()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString exe = QDir(root.path()).filePath("Game.exe");
        const QString replacement = QDir(root.path()).filePath("replacement.dll");
        QVERIFY(writeFile(exe, peHeader()));
        QVERIFY(writeFile(replacement, peHeader()));
        const QString error = changeSteamApiMode(root.path(), exe, "123", replacement, SteamApiMode::Offline);
        QVERIFY2(error.contains("steam_api64.dll"), qPrintable(error));
        QVERIFY(installedSteamApiMode(root.path()) == SteamApiMode::Original);
    }

    void offlineAppIdIsNotOnlineFix()
    {
        // An Online Fix INI left without its DLLs: Online Fix is off, before and after.
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QDir dir(root.path());
        const QString exe = dir.filePath("Game.exe");
        const QString replacement = dir.filePath("replacement.dll");
        QVERIFY(writeFile(exe, peHeader()));
        QVERIFY(writeFile(dir.filePath("steam_api64.dll"), peHeader() + "original"));
        QVERIFY(writeFile(dir.filePath("OnlineFix.ini"), "[Main]\nFakeAppId=480\n"));
        QVERIFY(writeFile(replacement, peHeader() + "replacement"));
        QVERIFY(!detectOnlineFixOverlay(root.path()).enabled);

        QCOMPARE(changeSteamApiMode(root.path(), exe, "123", replacement, SteamApiMode::Offline), QString());
        QVERIFY(QFile::exists(dir.filePath("steam_appid.txt")));
        QVERIFY(!detectOnlineFixOverlay(root.path()).enabled);
    }

    void stalePaks()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const LibraryHealthInput input{root.path(), {}, {}, {}, {}};
        const QString code = QStringLiteral("stale-paks");
        QVERIFY(QDir(root.path()).mkpath(QStringLiteral("Game/Content/Paks")));
        const QString shipped = root.filePath(QStringLiteral("Game/Content/Paks/shipped.pak"));
        const QString extra = root.filePath(QStringLiteral("Game/Content/Paks/stale.ucas"));
        QVERIFY(writeFile(shipped, {}));
        QVERIFY(writeFile(extra, {}));
        QVERIFY(!hasIssue(checkLibraryHealth(input), code));
        QVERIFY(writeFile(root.filePath(QStringLiteral(".arachnel-steamidra-files")),
                          R"({"version":1,"depots":[{"files":[{"path":"Game/Content/Paks/shipped.pak","size":0,"dir":false}]}]})"));
        const auto issue = findIssue(checkLibraryHealth(input), code);
        QCOMPARE(issue.value(QStringLiteral("count")).toInt(), 1);
        QCOMPARE(issue.value(QStringLiteral("minimum")).toBool(), false);
        QVERIFY(QFile::remove(extra));
        QVERIFY(!hasIssue(checkLibraryHealth(input), code));
    }

    void stalePaksCaseMismatch()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QVERIFY(QDir(root.path()).mkpath(QStringLiteral("Game/Content/Paks")));
        QVERIFY(writeFile(root.filePath(QStringLiteral("Game/Content/Paks/base.pak")), {}));
        QVERIFY(writeFile(root.filePath(QStringLiteral(".arachnel-steamidra-files")),
                          R"({"version":1,"depots":[{"files":[{"path":"Game/Content/Paks/Base.pak","size":0,"dir":false}]}]})"));

        bool caseSensitive = true;
#if defined(Q_OS_WIN)
        caseSensitive = !QFile::exists(root.filePath(QStringLiteral("Game/Content/Paks/Base.pak")));
#endif
        const auto result = checkLibraryHealth({root.path(), {}, {}, {}, {}});
        QCOMPARE(hasIssue(result, QStringLiteral("stale-paks")), caseSensitive);
    }
};

QTEST_GUILESS_MAIN(LibraryHealthTests)
#include "library_health_tests.moc"
