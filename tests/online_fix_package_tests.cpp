#include "online_fix_package.h"

#include <QDir>
#include <QCryptographicHash>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

using namespace arachnel::core;

namespace {
bool put(const QString& path, const QByteArray& data)
{
    QFile file(path);
    return QDir().mkpath(QFileInfo(path).absolutePath()) && file.open(QIODevice::WriteOnly)
        && file.write(data) == data.size();
}

QByteArray get(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

struct Fixture {
    QTemporaryDir source;
    QTemporaryDir game;

    bool make(const QString& prefix, const QByteArray& identity)
    {
        const QByteArray ini = "[Main]\r\n" + identity + "\r\n[Hashes]\r\n0=example\r\n";
        return put(source.filePath(prefix + "OnlineFix.ini"), ini)
            && put(source.filePath(prefix + "OnlineFix64.dll"), "sample core")
            && put(source.filePath(prefix + "winmm.dll"), "sample loader")
            && put(source.filePath(prefix + "dlllist.txt"), "OnlineFix64.dll\r\n");
    }
};
}

class OnlineFixPackageTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { QStandardPaths::setTestModeEnabled(true); }

    void steamRoundTrip()
    {
        Fixture f;
        QVERIFY(f.make({}, "RealAppId=5118500"));
        const QString rel = "Safari-TV_Data/Plugins/x86_64/steam_api64.dll";
        QVERIFY(put(f.source.filePath(rel), "nested"));
        QVERIFY(put(f.game.filePath("winmm.dll"), "original"));
        QVERIFY(put(f.game.filePath("save"), "unrelated"));
        auto apply = [&] { return importOnlineFixPackage(f.game.path(), "5118500", f.source.path()); };
        QCOMPARE(apply(), QString());
        QVERIFY(hasOnlineFixPackageBackup(f.game.path()));
        QString key = QFileInfo(f.game.path()).canonicalFilePath();
#ifdef Q_OS_WIN
        key = key.toCaseFolded();
#endif
        const QDir backup(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)
                          + "/backups/online-fix-packages/"
                          + QCryptographicHash::hash(key.toUtf8(), QCryptographicHash::Sha256).toHex());
        const auto journal = QJsonDocument::fromJson(get(backup.filePath("manifest.json"))).object();
        const auto files = journal.value("files").toArray();
        QCOMPARE(files.size(), 5);
        QSet<QString> paths;
        for (int i = 0; i < files.size(); ++i) {
            const auto entry = files.at(i).toObject();
            const QString path = entry.value("path").toString();
            paths.insert(path);
            QCOMPARE(entry.value("original"), QJsonValue(path == "winmm.dll"));
            if (path == "winmm.dll")
                QCOMPARE(get(backup.filePath(QString::number(i))), "original");
        }
        const QSet<QString> expected{"OnlineFix.ini", "OnlineFix64.dll", "dlllist.txt", "winmm.dll", rel};
        QCOMPARE(paths, expected);
        const QJsonArray directories{"Safari-TV_Data", "Safari-TV_Data/Plugins", "Safari-TV_Data/Plugins/x86_64"};
        QCOMPARE(journal.value("directories").toArray(), directories);
        QCOMPARE(apply(), "Restore the previous import before applying another package.");
        QCOMPARE(get(f.game.filePath(rel)), "nested");
        QCOMPARE(get(f.game.filePath("OnlineFix.ini")), get(f.source.filePath("OnlineFix.ini")));
        QCOMPARE(get(f.game.filePath("winmm.dll")), "sample loader");
        QVERIFY(put(f.game.filePath("winmm.dll"), "later edit"));
        QCOMPARE(restoreOnlineFixPackage(f.game.path()), QString());
        QCOMPARE(get(f.game.filePath("winmm.dll")), "original");
        QCOMPARE(get(f.game.filePath("save")), "unrelated");
        QVERIFY(!QFileInfo::exists(f.game.filePath("OnlineFix.ini")));
        QVERIFY(!QFileInfo::exists(f.game.filePath("Safari-TV_Data")));
        QVERIFY(!hasOnlineFixPackageBackup(f.game.path()));
        QCOMPARE(apply(), QString());
        QCOMPARE(restoreOnlineFixPackage(f.game.path()), QString());
    }

    void gdkNested()
    {
        Fixture f;
        const QString prefix = "Dungeons/Binaries/WinGDK/";
        const QString ini = f.game.filePath(prefix + "OnlineFix.ini");
        QVERIFY(f.make(prefix, "ProductId=9P5786PJB9RP"));
        QVERIFY(put(f.source.filePath("GDK_Helper.bat"), "fixture"));
        auto apply = [&] { return importOnlineFixPackage(f.game.path(), {}, f.source.path()); };
        QCOMPARE(apply(), "The package layout does not match the installed game folder.");
        QVERIFY(put(ini, "[Main]\nProductId=OTHER\n"));
        QCOMPARE(apply(), "This GDK update requires an installed OnlineFix.ini with ProductId 9P5786PJB9RP at the same path.");
        QVERIFY(!QFileInfo::exists(f.game.filePath("GDK_Helper.bat")));
        const QByteArray original = "[Main]\nProductId=9P5786PJB9RP\n";
        QVERIFY(put(ini, original));
        QCOMPARE(apply(), QString());
        QCOMPARE(get(f.game.filePath("GDK_Helper.bat")), "fixture");
        QCOMPARE(get(f.game.filePath(prefix + "OnlineFix64.dll")), "sample core");
        QCOMPARE(restoreOnlineFixPackage(f.game.path()), QString());
        QCOMPARE(get(ini), original);
        QVERIFY(!QFileInfo::exists(f.game.filePath("GDK_Helper.bat")));
    }

    void rejectMismatchOrPartialPackage()
    {
        Fixture f;
        QVERIFY(f.make({}, "RealAppId=3296060\nFakeAppId=480"));
        auto apply = [&](const QString& id) {
            return importOnlineFixPackage(f.game.path(), id, f.source.path());
        };
        QCOMPARE(apply("480"), "The package's Steam App ID could not be matched to this installation.");
        QCOMPARE(apply({}), "The package's Steam App ID could not be matched to this installation.");
        QVERIFY(!QFileInfo::exists(f.game.filePath("OnlineFix.ini")));
        QVERIFY(put(f.game.filePath("OnlineFix.ini"), "[Main]\nRealAppId=999\n"));
        QCOMPARE(apply("3296060"), "The package's Steam App ID could not be matched to this installation.");
        QVERIFY(put(f.game.filePath("OnlineFix.ini"), "[Main]\nRealAppId=3296060\n"));
        QCOMPARE(apply({}), QString());
        QCOMPARE(restoreOnlineFixPackage(f.game.path()), QString());
        QVERIFY(put(f.source.filePath("dlllist.txt"), "OnlineFix64.dll\nmissing.dll\n"));
        QCOMPARE(apply("3296060"), "Missing or invalid DLL in dlllist.txt: missing.dll");
        QVERIFY(!hasOnlineFixPackageBackup(f.game.path()));
        QVERIFY(!QFileInfo::exists(f.game.filePath("winmm.dll")));
    }

    void rejectOverlapAndConflictingPaths()
    {
        Fixture f;
        QVERIFY(f.make({}, "RealAppId=123"));
        QCOMPARE(importOnlineFixPackage(f.source.path(), "123", f.source.path()), "Choose separate game and package folders.");
        QVERIFY(put(f.game.filePath("OnlineFix64.dll.arachnel-off"), "parked"));
        auto apply = [&] { return importOnlineFixPackage(f.game.path(), "123", f.source.path()); };
        QCOMPARE(apply(), "Restore the active Online Fix layout before importing a package here.");
        QVERIFY(QFile::remove(f.game.filePath("OnlineFix64.dll.arachnel-off")));
        QVERIFY(QDir().mkpath(f.game.filePath("winmm.dll")));
        QCOMPARE(apply(), "Cannot replace this game path: winmm.dll");
        QVERIFY(!hasOnlineFixPackageBackup(f.game.path()));
    }

    void restoreAfterToggle()
    {
        Fixture f;
        QVERIFY(f.make({}, "RealAppId=123"));
        QCOMPARE(importOnlineFixPackage(f.game.path(), "123", f.source.path()), QString());
        const QString dll = f.game.filePath("OnlineFix64.dll");
        QVERIFY(QFile::rename(dll, dll + ".arachnel-off"));
        QCOMPARE(restoreOnlineFixPackage(f.game.path()), "Enable Online Fix again before restoring OnlineFix64.dll.");
        QVERIFY(hasOnlineFixPackageBackup(f.game.path()));
        QCOMPARE(get(f.game.filePath("winmm.dll")), "sample loader");
        QVERIFY(QFile::rename(dll + ".arachnel-off", dll));
        QCOMPARE(restoreOnlineFixPackage(f.game.path()), QString());
        QVERIFY(!QFileInfo::exists(dll));
    }

    void failedReadRollsBack()
    {
        Fixture f;
        QVERIFY(f.make({}, "RealAppId=123"));
        QVERIFY(put(f.game.filePath("dlllist.txt"), "original list"));
        const QString blocked = f.source.filePath("zz-last.dat");
        QVERIFY(put(blocked, "unreadable"));
#ifdef Q_OS_WIN
        const HANDLE handle = CreateFileW(reinterpret_cast<LPCWSTR>(blocked.utf16()), GENERIC_READ,
                                          0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        QVERIFY(handle != INVALID_HANDLE_VALUE);
#else
        QVERIFY(QFile::setPermissions(blocked, {}));
        if (QFileInfo(blocked).isReadable())
            QSKIP("This user can read files with no permission bits.");
#endif
        const auto error = importOnlineFixPackage(f.game.path(), "123", f.source.path());
#ifdef Q_OS_WIN
        CloseHandle(handle);
#endif
        QCOMPARE(error, "Could not import zz-last.dat.");
        QCOMPARE(get(f.game.filePath("dlllist.txt")), "original list");
        QVERIFY(!QFileInfo::exists(f.game.filePath("OnlineFix.ini")));
        QVERIFY(!hasOnlineFixPackageBackup(f.game.path()));
    }

    void validationErrors_data()
    {
        QTest::addColumn<QString>("scenario");
        QTest::addColumn<QString>("expected");
        QTest::newRow("ini") << QString("ini") << QString("The selected folder contains no OnlineFix.ini.");
        QTest::newRow("list") << QString("list") << QString("The package is missing a readable dlllist.txt beside OnlineFix.ini.");
        QTest::newRow("core") << QString("core") << QString("The package needs its Online Fix DLL and winmm.dll loader.");
        QTest::newRow("loader") << QString("loader") << QString("The package needs its Online Fix DLL and winmm.dll loader.");
        QTest::newRow("invalid-list") << QString("invalid-list") << QString("Missing or invalid DLL in dlllist.txt: ../OnlineFix64.dll");
        QTest::newRow("active-layout") << QString("active-layout") << QString("Restore the active Online Fix layout before importing a package here.");
        QTest::newRow("id") << QString("id") << QString("The package's Steam App ID could not be matched to this installation.");
        QTest::newRow("gdk") << QString("gdk") << QString("This GDK update requires an installed OnlineFix.ini with ProductId PRODUCT at the same path.");
    }

    void validationErrors()
    {
        QFETCH(QString, scenario);
        QFETCH(QString, expected);
        Fixture f;
        QVERIFY(f.make({}, scenario == "gdk" ? "ProductId=PRODUCT" : "RealAppId=123"));
        if (scenario == "ini")
            QVERIFY(QFile::remove(f.source.filePath("OnlineFix.ini")));
        if (scenario == "list")
            QVERIFY(QFile::remove(f.source.filePath("dlllist.txt")));
        if (scenario == "core")
            QVERIFY(put(f.source.filePath("dlllist.txt"), "\n"));
        if (scenario == "loader")
            QVERIFY(QFile::remove(f.source.filePath("winmm.dll")));
        if (scenario == "invalid-list")
            QVERIFY(put(f.source.filePath("dlllist.txt"), "../OnlineFix64.dll\n"));
        if (scenario == "active-layout")
            QVERIFY(put(f.game.filePath("unsteam.dll"), "existing"));
        QCOMPARE(importOnlineFixPackage(f.game.path(), scenario == "id" ? "999" : "123", f.source.path()), expected);
        QVERIFY(!hasOnlineFixPackageBackup(f.game.path()));
        QVERIFY(!QFile::exists(f.game.filePath("OnlineFix.ini")));
    }

    void restorePreflightAndPreservesNewFiles()
    {
        Fixture f;
        QVERIFY(f.make({}, "RealAppId=123"));
        QVERIFY(put(f.source.filePath("Extra/original.dat"), "imported"));
        QVERIFY(put(f.game.filePath("winmm.dll"), "original"));
        QCOMPARE(importOnlineFixPackage(f.game.path(), "123", f.source.path()), QString());
        QVERIFY(QFile::remove(f.game.filePath("OnlineFix64.dll")));
        QVERIFY(QDir().mkpath(f.game.filePath("OnlineFix64.dll")));
        QCOMPARE(restoreOnlineFixPackage(f.game.path()), "Invalid restore path: OnlineFix64.dll");
        QCOMPARE(get(f.game.filePath("winmm.dll")), "sample loader");
        QVERIFY(QDir().rmdir(f.game.filePath("OnlineFix64.dll")));
        QVERIFY(put(f.game.filePath("Extra/new-save.dat"), "save"));
        QCOMPARE(restoreOnlineFixPackage(f.game.path()), QString());
        QCOMPARE(get(f.game.filePath("winmm.dll")), "original");
        QCOMPARE(get(f.game.filePath("Extra/new-save.dat")), "save");
        QVERIFY(!QFile::exists(f.game.filePath("Extra/original.dat")));
    }
};

QTEST_GUILESS_MAIN(OnlineFixPackageTests)
#include "online_fix_package_tests.moc"
