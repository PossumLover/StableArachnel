#include "library_health.h"
#include "library_model.h"
#include "offline_mode.h"
#include "online_fix_overlay.h"

#include <QDir>
#include <QFile>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QVariantMap>
#include <QtTest>

#if defined(Q_OS_WIN)
#include "steam_shortcut_service.h"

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
        QVERIFY(dir.mkpath(QStringLiteral("Game.app")));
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
        QVERIFY(hasIssue(checkLibraryHealth(input), code));

        QVERIFY(QDir(root.path()).rmdir(QStringLiteral("Other/Game.app")));
        QVERIFY(writeFile(root.filePath(QStringLiteral("Other/UnityPlayer.so")), elfHeader()));
        QVERIFY(!hasIssue(checkLibraryHealth(input), code));
        QVERIFY(writeFile(root.filePath(QStringLiteral("Other/UnityPlayer.dll")), {}));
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
        QCOMPARE(changeOfflineMode(root.path(), exe, "123", replacement), QString());
        QVERIFY(!hasIssue(checkLibraryHealth(input), code));

        QVERIFY(writeFile(dll, pe + "changed DLL"));
        QVERIFY(hasIssue(checkLibraryHealth(input), code));
        QCOMPARE(changeOfflineMode(root.path(), {}, {}, {}), QString());
        QFile updated(dll);
        QVERIFY(updated.open(QIODevice::ReadOnly));
        QCOMPARE(updated.readAll(), pe + "changed DLL");
        QVERIFY(!offlineModeEnabled(root.path()));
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

        QCOMPARE(changeOfflineMode(root.path(), exe, "123", replacement), QString());
        QFile replaced(dll);
        QVERIFY(replaced.open(QIODevice::ReadOnly));
        QCOMPARE(replaced.readAll(), peHeader() + "replacement");
        replaced.close();
        QFile written(appId);
        QVERIFY(written.open(QIODevice::ReadOnly));
        QCOMPARE(written.readAll(), QByteArray("123"));
        written.close();
        QCOMPARE(QFileInfo(activeOfflineDll(root.path())).canonicalFilePath(), QFileInfo(dll).canonicalFilePath());
        // Health looks at the root executable, which is not beside the DLL in every layout.
        const LibraryHealthInput input{root.path(), {}, exe, {}, {}};
        QVERIFY(!hasIssue(checkLibraryHealth(input), QStringLiteral("wrong-size")));

        QCOMPARE(changeOfflineMode(root.path(), {}, {}, {}), QString());
        QFile restored(dll);
        QVERIFY(restored.open(QIODevice::ReadOnly));
        QCOMPARE(restored.readAll(), original);
        QVERIFY(!QFile::exists(appId));
        QVERIFY(!offlineModeEnabled(root.path()));
    }

    void offlineModeWithoutASteamApiDll()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString exe = QDir(root.path()).filePath("Game.exe");
        const QString replacement = QDir(root.path()).filePath("replacement.dll");
        QVERIFY(writeFile(exe, peHeader()));
        QVERIFY(writeFile(replacement, peHeader()));
        const QString error = changeOfflineMode(root.path(), exe, "123", replacement);
        QVERIFY2(error.contains("steam_api64.dll"), qPrintable(error));
        QVERIFY(!offlineModeEnabled(root.path()));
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

        QCOMPARE(changeOfflineMode(root.path(), exe, "123", replacement), QString());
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
