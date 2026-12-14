#include "external_games.h"

#include <QDir>
#include <QFile>
#include <QSettings>
#include <QTemporaryDir>
#include <QtTest>

using arachnel::core::ExternalGames;

namespace {

bool writeFixture(const QString& path, const QByteArray& data)
{
    QFile file(path);
    return QDir().mkpath(QFileInfo(path).absolutePath()) && file.open(QIODevice::WriteOnly)
           && file.write(data) == data.size();
}

bool installFixture(const QString& root, const QString& id, const QString& name)
{
    const auto manifest = QStringLiteral(R"("AppState" {
        "appid" "%1" "name" "%2" "installdir" "Game %1" "StateFlags" "4"
        "UserConfig" { "appid" "999" "name" "Not the game" }
    })").arg(id, name);
    return QDir(root).mkpath(QStringLiteral("steamapps/common/Game ") + id)
           && writeFixture(QDir(root).filePath(QStringLiteral("steamapps/appmanifest_%1.acf").arg(id)),
                           manifest.toUtf8());
}

} // namespace

class ExternalGamesTests : public QObject {
    Q_OBJECT

private slots:
    void discoversMultipleLibraries()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const auto second = tmp.filePath(QStringLiteral("Second Library"));
        const auto legacy = tmp.filePath(QStringLiteral("Old"));
        QVERIFY(installFixture(tmp.path(), QStringLiteral("10"), QStringLiteral("Zoo")));
        QVERIFY(installFixture(second, QStringLiteral("20"), QStringLiteral("A \\\"Game\\\"")));
        QVERIFY(installFixture(legacy, QStringLiteral("30"), QStringLiteral("Bravo")));
        QVERIFY(installFixture(legacy, QStringLiteral("10"), QStringLiteral("Zoo")));
        QString escaped = QDir::toNativeSeparators(second);
        escaped.replace(QStringLiteral("\\"), QStringLiteral("\\\\"));
        const auto folders = QStringLiteral(R"("LibraryFolders" {
            // Modern and legacy entries
            "1" { "path" "%1" "apps" { "20" "512" } }
            "2" "%2"
        })").arg(escaped, legacy);
        QVERIFY(writeFixture(tmp.filePath(QStringLiteral("steamapps/libraryfolders.vdf")), folders.toUtf8()));

        const auto entries = ExternalGames::discoverSteam({tmp.path()});
        QCOMPARE(entries.size(), 3);
        QCOMPARE(entries.at(0).toMap().value("name").toString(), QStringLiteral("A \"Game\""));
        QCOMPARE(entries.at(0).toMap().value("appId").toString(), QStringLiteral("20"));
        QCOMPARE(entries.at(1).toMap().value("key").toString(), QStringLiteral("steam:30"));
        QCOMPARE(entries.at(2).toMap().value("name").toString(), QStringLiteral("Zoo"));
    }

    void ignoresInvalidOrUninstalledGames()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        QVERIFY(QDir(tmp.path()).mkpath(QStringLiteral("steamapps/common/Present")));
        const QList<QByteArray> fixtures = {
            R"("AppState" { "appid" "1" "name" "Truncated" "installdir" "Present")",
            R"("AppState" { "appid" "100" "name" "Mismatch" "installdir" "Present" })",
            R"("AppState" { "appid" "3" "name" "Missing" "installdir" "Absent" })",
            R"("AppState" { "appid" "4" "name" "Parent" "installdir" ".." })",
            R"("AppState" { "appid" "5" "name" "Uninstalled" "installdir" "Present" "StateFlags" "1" })",
            R"("AppState" { "name" "Nested" "installdir" "Present" "other" { "appid" "6" } })"
        };
        for (qsizetype i = 0; i < fixtures.size(); ++i)
            QVERIFY(writeFixture(tmp.filePath(QStringLiteral("steamapps/appmanifest_%1.acf").arg(i + 1)),
                                 fixtures.at(i)));
        QVERIFY(ExternalGames::discoverSteam({tmp.path()}).isEmpty());
    }

    void previewOnlyPersistsSelection()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        QVERIFY(installFixture(tmp.path(), QStringLiteral("42"), QStringLiteral("Selected")));
        QVERIFY(installFixture(tmp.path(), QStringLiteral("43"), QStringLiteral("Skipped")));
        const auto ini = tmp.filePath(QStringLiteral("test.ini"));
        const auto url = QUrl::fromLocalFile(tmp.path());
        {
            QSettings settings(ini, QSettings::IniFormat);
            ExternalGames games(settings);
            QVERIFY(!games.scanning());
            QVERIFY(games.preview().isEmpty());
            games.scanSteam(url);
            QTRY_VERIFY(!games.scanning());
            QCOMPARE(games.preview().size(), 2);
            QVERIFY(games.shortcuts().isEmpty());
            QVERIFY(settings.allKeys().isEmpty());
            QVERIFY(!games.addSteam({QStringLiteral("steam:99")}));
            QVERIFY(games.addSteam({QStringLiteral("steam:42"), QStringLiteral("steam:42")}));
            QCOMPARE(games.shortcuts().size(), 1);
            QVERIFY(games.preview().isEmpty());
        }
        QSettings settings(ini, QSettings::IniFormat);
        ExternalGames restored(settings);
        QCOMPARE(restored.shortcuts().size(), 1);
        QCOMPARE(restored.shortcuts().first().toMap().value("appId").toString(), QStringLiteral("42"));
        restored.scanSteam(url);
        QTRY_VERIFY(!restored.scanning());
        QCOMPARE(restored.preview().size(), 1);
        QCOMPARE(restored.skipped(), 1);
        QCOMPARE(restored.preview().first().toMap().value("appId").toString(), QStringLiteral("43"));
        QVERIFY(restored.removeShortcut(QStringLiteral("steam:42")));
        QVERIFY(ExternalGames(settings).shortcuts().isEmpty());
        QVERIFY(QFileInfo::exists(tmp.filePath(QStringLiteral("steamapps/appmanifest_42.acf"))));
        QVERIFY(QFileInfo(tmp.filePath(QStringLiteral("steamapps/common/Game 42"))).isDir());
    }

    void localSelectionAndRemoval()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const auto folder = tmp.filePath(QStringLiteral("Local Game"));
        const auto program = QDir(folder).filePath(QStringLiteral("bin/game.exe"));
        const auto outside = tmp.filePath(QStringLiteral("Local Game Other/game.exe"));
        for (const auto& path : {program, outside}) {
            QVERIFY(writeFixture(path, "fixture only"));
#ifndef Q_OS_WIN
            QVERIFY(QFile::setPermissions(path, QFile::permissions(path) | QFileDevice::ExeOwner));
#endif
        }
        const auto root = QUrl::fromLocalFile(folder);
        const auto exe = QUrl::fromLocalFile(program);
        QSettings settings(tmp.filePath(QStringLiteral("test.ini")), QSettings::IniFormat);
        ExternalGames games(settings);
        QVERIFY(!games.addLocal(root, root));
        QVERIFY(!games.addLocal(root, QUrl::fromLocalFile(outside)));
        QVERIFY(!games.addLocal(root, QUrl(QStringLiteral("https://example.invalid/game.exe"))));
        QVERIFY(games.shortcuts().isEmpty());
        QVERIFY(games.addLocal(root, exe));
        QVERIFY(!games.addLocal(root, exe));
        ExternalGames restored(settings);
        QCOMPARE(restored.shortcuts().size(), 1);
        const auto entry = restored.shortcuts().first().toMap();
        QCOMPARE(entry.value("name").toString(), QStringLiteral("Local Game"));
        QCOMPARE(entry.value("executable").toString(), QFileInfo(program).canonicalFilePath());
        QVERIFY(restored.removeShortcut(entry.value("key").toString()));
        QVERIFY(ExternalGames(settings).shortcuts().isEmpty());
        QFile fixture(program);
        QVERIFY(fixture.open(QIODevice::ReadOnly));
        QCOMPARE(fixture.readAll(), QByteArray("fixture only"));
    }

    void steamUrlsUseOnlyActualNumericIds()
    {
        QCOMPARE(ExternalGames::steamUrl(QStringLiteral("12345")).toString(),
                 QStringLiteral("steam://rungameid/12345"));
        for (const auto& invalid : {"", "0", "-1", "+1", "01", "12/3", "9?x", "4294967296"})
            QVERIFY(ExternalGames::steamUrl(QString::fromLatin1(invalid)).isEmpty());
    }
};

QTEST_GUILESS_MAIN(ExternalGamesTests)
#include "external_games_tests.moc"
