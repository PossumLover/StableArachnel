#include "catalog_disk_cache.h"
#include "file_utils.h"
#include "http_download_session.h"
#include "presence_service.h"
#include "runtime_installer_wait.h"
#include "version_compare.h"
#include <QtConcurrent>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QScopeGuard>
#include <QTcpServer>
#include <QTcpSocket>
#include <QtTest>
#include <filesystem>
#ifdef Q_OS_LINUX
#include <sys/stat.h>
#endif
#ifdef Q_OS_WIN
#include "process_launcher.h"
#include "process_tracker.h"
#include <QProcess>
namespace arachnel {
void logDiagnostic(const QString&) {}
}
#endif

using namespace arachnel::core;

namespace {
bool writeFile(const QString& path, const QByteArray& data)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.flush();
}

QByteArray contents(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

// Split the response across event loop turns so the tests exercise readyRead,
// not just a body delivered in the finished callback.
QString serve(QTcpServer& server, const QByteArray& body, bool truncate = false)
{
    if (!server.listen(QHostAddress::LocalHost)) return {};
    QObject::connect(&server, &QTcpServer::newConnection, &server, [&server, body, truncate] {
        auto* socket = server.nextPendingConnection();
        QObject::connect(socket, &QTcpSocket::readyRead, socket, [socket, body, truncate] {
            socket->readAll();
            socket->write("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: " +
                          QByteArray::number(body.size()) + "\r\n\r\n");
            socket->write(body.first(body.size() / 2));
            QTimer::singleShot(30, socket, [socket, body, truncate] {
                if (!truncate) socket->write(body.sliced(body.size() / 2));
                socket->disconnectFromHost();
            });
        }, Qt::SingleShotConnection);
    });
    return QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort());
}

// Replies with status, extra header lines and body; the request it got goes into *request.
QString serveReply(QTcpServer& server, const QByteArray& status, const QByteArray& headers, const QByteArray& body,
                   QByteArray* request)
{
    if (!server.listen(QHostAddress::LocalHost)) return {};
    QObject::connect(&server, &QTcpServer::newConnection, &server, [&server, status, headers, body, request] {
        auto* socket = server.nextPendingConnection();
        QObject::connect(socket, &QTcpSocket::readyRead, socket, [socket, status, headers, body, request] {
            *request += socket->readAll();
            socket->write("HTTP/1.1 " + status + "\r\nConnection: close\r\nContent-Length: "
                          + QByteArray::number(body.size()) + "\r\n" + headers + "\r\n" + body);
            socket->disconnectFromHost();
        }, Qt::SingleShotConnection);
    });
    return QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort());
}
}

class ReliabilityTests : public QObject {
    Q_OBJECT
private slots:
    void removingDirectoryLinkKeepsTarget()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString target = root.filePath("external");
        const QString link = root.filePath("game");
        QVERIFY(QDir().mkpath(target));
        QVERIFY(writeFile(target + "/save", "keep"));
        std::error_code error;
        std::filesystem::create_directory_symlink(QFileInfo(target).filesystemFilePath(),
                                                  QFileInfo(link).filesystemFilePath(), error);
        if (error)
            QSKIP("Directory symlinks unavailable");
        QVERIFY(removePathRecursive(link));
        QVERIFY(!QFileInfo(link).isSymLink());
        QCOMPARE(contents(target + "/save"), QByteArray("keep"));
    }

    void versionMarkersCompareByNumber()
    {
        using arachnel::core::compareVersionMarkers;
        // Steam build ids that grow a digit: plain string order had these backwards.
        QVERIFY(compareVersionMarkers(QStringLiteral("1000"), QStringLiteral("999")) > 0);
        QVERIFY(compareVersionMarkers(QStringLiteral("99999999"), QStringLiteral("100000000")) < 0);
        QVERIFY(compareVersionMarkers(QStringLiteral("25988036"), QStringLiteral("23966345")) > 0);
        // Dotted versions.
        QVERIFY(compareVersionMarkers(QStringLiteral("1.10"), QStringLiteral("1.9")) > 0);
        QVERIFY(compareVersionMarkers(QStringLiteral("v2.0.10b"), QStringLiteral("v2.0.9b")) > 0);
        QVERIFY(compareVersionMarkers(QStringLiteral("1.2"), QStringLiteral("1.2.1")) < 0);
        // Leading zeros are the same number; equal strings are equal.
        QCOMPARE(compareVersionMarkers(QStringLiteral("007"), QStringLiteral("7")), 0);
        QCOMPARE(compareVersionMarkers(QStringLiteral("1.0"), QStringLiteral("1.0")), 0);
        // Text parts still order as text.
        QVERIFY(compareVersionMarkers(QStringLiteral("beta"), QStringLiteral("alpha")) > 0);
    }

    void slowInstallerCanBeCancelled()
    {
        struct State { std::atomic_bool started{false}, cancelled{false}; };
        auto state = std::make_shared<State>();
        auto worker = QtConcurrent::run([state, exe = QCoreApplication::applicationFilePath()] {
            QProcess process;
            process.start(exe, {"--idle-test-child"});
            if (!process.waitForStarted(3000)) return false;
            state->started = true;
            return !waitForRuntimeInstaller(process, &state->cancelled, QDeadlineTimer(8000))
                && process.state() == QProcess::NotRunning;
        });
        QTRY_VERIFY_WITH_TIMEOUT(state->started.load(), 3000);
        QTimer::singleShot(50, this, [state] { state->cancelled = true; });
        QTRY_VERIFY_WITH_TIMEOUT(worker.isFinished(), 3000);
        QVERIFY(worker.result());
    }
#ifdef Q_OS_WIN
    void pendingLaunch_data()
    {
        QTest::addColumn<bool>("starts");
        QTest::newRow("slow-game") << true;
        QTest::newRow("never-starts") << false;
    }
    void pendingLaunch()
    {
        QFETCH(bool, starts);
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString exe = temp.filePath(QFileInfo(QCoreApplication::applicationFilePath()).fileName());
        QVERIFY(QFile::copy(QCoreApplication::applicationFilePath(), exe));
        QProcess child;
        qint64 observed = -1;
        ProcessLauncher::awaitDetachedGame(exe, this, starts ? 6000 : 500,
                                          [&](qint64 pid) { observed = pid; });
        if (starts) QTimer::singleShot(800, &child, [&] { child.start(exe, {"--idle-test-child"}); });
        QTRY_VERIFY_WITH_TIMEOUT(observed >= 0, 7000);
        if (starts) {
            QVERIFY(observed > 0);
            QCOMPARE(observed, child.processId());
            ProcessTracker::release(observed);
            child.kill();
            QVERIFY(child.waitForFinished(3000));
        } else {
            QCOMPARE(observed, 0); // same-named parent never qualifies
        }
    }
#endif
    void cacheKeyIncludesEveryTailByte()
    {
        for (int length = 32; length < 64; ++length) {
            QByteArray payload(length, 'a');
            const auto before = CatalogDiskCache::payloadFingerprint(payload);
            for (int i = 32; i < length; ++i) {
                payload[i] = 'b';
                QVERIFY(CatalogDiskCache::payloadFingerprint(payload) != before);
                payload[i] = 'a';
            }
        }
    }

    void moveRefusesOccupiedDestination()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        auto src = temp.filePath("src"), dst = temp.filePath("dst");
        QVERIFY(QDir().mkpath(src) && QDir().mkpath(dst));
        QVERIFY(writeFile(src + "/.marker", "new"));
        QVERIFY(writeFile(dst + "/.marker", "old"));
        QString error;
        QVERIFY(!movePathRecursive(src, dst, &error));
        QCOMPARE(error, "Missing source or destination already exists: " + dst);
        QCOMPARE(contents(src + "/.marker"), "new");
        QCOMPARE(contents(dst + "/.marker"), "old");
    }

#ifdef Q_OS_LINUX
    void crossVolumeMovePreservesInstall()
    {
        QTemporaryDir source, dest(QStringLiteral("/dev/shm/sprout-test-XXXXXX"));
        if (!dest.isValid()) QSKIP("No writable /dev/shm");
        QVERIFY(source.isValid());
        const auto src = source.filePath("game"), dst = dest.filePath("game");
        QVERIFY(QDir().mkpath(src + "/.hidden"));
        QVERIFY(writeFile(src + "/.hidden/marker", "owned"));
        std::filesystem::create_symlink(".hidden/marker", QFileInfo(src + "/link").filesystemFilePath());
        QVERIFY(movePathRecursive(src, dst));
        QVERIFY(!QFileInfo::exists(src));
        QCOMPARE(contents(dst + "/.hidden/marker"), "owned");
        QVERIFY(QFileInfo(dst + "/link").isSymLink());
        QCOMPARE(contents(dst + "/link"), "owned");
    }

    void repairMergesCollidingDirectories()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const auto canonical = temp.filePath("game/assets"), incoming = temp.filePath("game\\assets");
        QVERIFY(QDir().mkpath(canonical) && QDir().mkpath(incoming));
        QVERIFY(writeFile(canonical + "/one", "first"));
        QVERIFY(writeFile(incoming + "/.two", "second"));
        QVERIFY(healWindowsInstallLayout(temp.path()) > 0);
        QCOMPARE(contents(canonical + "/one"), "first");
        QCOMPARE(contents(canonical + "/.two"), "second");
    }

    void failedSourceCleanupKeepsPublishedGame()
    {
        namespace fs = std::filesystem;
        QTemporaryDir source, dest(QStringLiteral("/dev/shm/sprout-test-XXXXXX"));
        if (!dest.isValid()) QSKIP("No writable /dev/shm");
        QVERIFY(source.isValid());
        const auto src = source.filePath("game"), dst = dest.filePath("game");
        QVERIFY(QDir().mkpath(src));
        QVERIFY(writeFile(src + "/save", "progress"));
        const auto parent = QFileInfo(source.path()).filesystemFilePath();
        fs::permissions(parent, fs::perms::owner_read | fs::perms::owner_exec);
        auto restore = qScopeGuard([&] { fs::permissions(parent, fs::perms::owner_all); });
        if (QFileInfo(source.path()).isWritable()) QSKIP("Source deletion is permitted");
        QString warning;
        QVERIFY(movePathRecursive(src, dst, nullptr, {}, &warning));
        QVERIFY(!warning.isEmpty());
        QCOMPARE(contents(dst + "/save"), "progress");
    }
#endif

    void moveRefusesBadSourceOrTarget()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const auto src = temp.filePath("game");
        QVERIFY(QDir().mkpath(src));
        QVERIFY(writeFile(src + "/save", "progress"));
        QString error;
        QVERIFY(!movePathRecursive(src, src + "/nested/game", &error));
        QCOMPARE(error, QString("Destination is inside the source folder"));
        QCOMPARE(contents(src + "/save"), "progress");
        QVERIFY(!QFileInfo::exists(src + "/nested"));
        QVERIFY(!movePathRecursive(src, src + "/game2", &error));
        QCOMPARE(error, QString("Destination is inside the source folder"));
        QVERIFY(!movePathRecursive(temp.filePath("absent"), temp.filePath("moved"), &error));
        QCOMPARE(error, "Missing source or destination already exists: " + temp.filePath("moved"));
        QVERIFY(!movePathRecursive(src, {}, &error));
    }

    void moveRenamesOnSameVolume()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const auto src = temp.filePath("game"), dst = temp.filePath("library/game");
        QVERIFY(QDir().mkpath(src + "/sub"));
        QVERIFY(writeFile(src + "/sub/file", "x"));
        int progressCalls = 0;
        QString error, warning;
        QVERIFY(movePathRecursive(src, dst, &error, [&](qint64, qint64) { ++progressCalls; }, &warning));
        QVERIFY(!QFileInfo::exists(src));
        QCOMPARE(contents(dst + "/sub/file"), "x");
        QCOMPARE(progressCalls, 0);
        QVERIFY(warning.isEmpty());
    }

    void healUnityScriptingAssemblies_data()
    {
        QTest::addColumn<QByteArray>("json");
        QTest::addColumn<bool>("win64");
        QTest::addColumn<QStringList>("names");
        const QByteArray posix = R"({"names":["Facepunch.Steamworks.Posix.dll","A.dll"],"types":[1,2]})";
        QTest::newRow("empty") << QByteArray("  ") << true << QStringList{};
        QTest::newRow("posix without win64 dll") << posix << false << QStringList{};
        QTest::newRow("posix swapped for win64") << posix << true
            << QStringList{"Facepunch.Steamworks.Win64.dll", "A.dll"};
        QTest::newRow("trailing bytes trimmed") << QByteArray(R"({"names":["A.dll"],"types":[1]}{"x":1})") << false
            << QStringList{"A.dll"};
        QTest::newRow("not json") << QByteArray("not json") << true << QStringList{};
        QTest::newRow("names and types differ") << QByteArray(R"({"names":["Facepunch.Steamworks.Posix.dll"],"types":[]})")
            << true << QStringList{};
        QTest::newRow("nothing to swap") << QByteArray(R"({"names":["A.dll"],"types":[1]})") << true << QStringList{};
    }

    void healUnityScriptingAssemblies()
    {
        QFETCH(QByteArray, json);
        QFETCH(bool, win64);
        QFETCH(QStringList, names);
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString managed = temp.filePath("Game_Data/Managed");
        QVERIFY(QDir().mkpath(managed));
        const QString file = managed + "/ScriptingAssemblies.json";
        QVERIFY(writeFile(file, json));
        if (win64)
            QVERIFY(writeFile(managed + "/Facepunch.Steamworks.Win64.dll", "MZ"));
        QCOMPARE(arachnel::core::healUnityScriptingAssemblies(temp.path()), names.isEmpty() ? 0 : 1);
        if (names.isEmpty()) {
            QCOMPARE(contents(file), json);
            return;
        }
        const QJsonObject root = QJsonDocument::fromJson(contents(file)).object();
        QCOMPARE(root.value("names").toVariant().toStringList(), names);
        QCOMPARE(root.value("types").toArray().size(), names.size());
        QVERIFY(!contents(file).contains('\n'));
    }

#ifdef Q_OS_WIN
    void moveCopiesWhenRenameIsBlocked()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const auto src = temp.filePath("game"), dst = temp.filePath("library/game");
        QVERIFY(QDir().mkpath(src + "/sub"));
        const QByteArray data(1000, 'd');
        QVERIFY(writeFile(src + "/data.bin", data));
        QVERIFY(writeFile(src + "/sub/readme", "hi"));
        QFile held(src + "/data.bin");
        QVERIFY(held.open(QIODevice::ReadOnly)); // an open file blocks renaming its folder
        qint64 lastCopied = 0, lastTotal = 0;
        QString error, warning;
        const bool moved = movePathRecursive(src, dst, &error, [&](qint64 copied, qint64 total) {
            lastCopied = copied;
            lastTotal = total;
        }, &warning);
        held.close();
        QVERIFY2(moved, qPrintable(error));
        QCOMPARE(contents(dst + "/data.bin"), data);
        QCOMPARE(contents(dst + "/sub/readme"), "hi");
        QCOMPARE(lastTotal, 1002);
        QCOMPARE(lastCopied, lastTotal);
        QVERIFY(warning.startsWith("Game moved, but some files remain in "));
        QCOMPARE(QDir(temp.filePath("library")).entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot),
                 QStringList{"game"});
    }
#endif

#ifdef Q_OS_LINUX
    void moveAbortsWhenSourceChanges()
    {
        QTemporaryDir source, dest(QStringLiteral("/dev/shm/sprout-test-XXXXXX"));
        if (!dest.isValid()) QSKIP("No writable /dev/shm");
        QVERIFY(source.isValid());
        const auto src = source.filePath("game"), dst = dest.filePath("game");
        QVERIFY(QDir().mkpath(src));
        QVERIFY(writeFile(src + "/a", "first"));
        QVERIFY(writeFile(src + "/b", "second"));
        bool touched = false;
        QString error;
        QVERIFY(!movePathRecursive(src, dst, &error, [&](qint64, qint64) {
            if (!touched)
                touched = writeFile(src + "/new-save", "x");
        }));
        QVERIFY(touched);
        QCOMPARE(error, "Game files changed while moving: " + src);
        QVERIFY(!QFileInfo::exists(dst));
        QCOMPARE(contents(src + "/a"), "first");
        QCOMPARE(QDir(dest.path()).entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot), QStringList{});
    }

    void moveAbortsWhenSourceLosesFile()
    {
        QTemporaryDir source, dest(QStringLiteral("/dev/shm/sprout-test-XXXXXX"));
        if (!dest.isValid()) QSKIP("No writable /dev/shm");
        QVERIFY(source.isValid());
        const auto src = source.filePath("game"), dst = dest.filePath("game");
        QVERIFY(QDir().mkpath(src));
        QVERIFY(writeFile(src + "/a", "first"));
        QVERIFY(writeFile(src + "/b", "second"));
        QString error;
        QVERIFY(!movePathRecursive(src, dst, &error, [&](qint64 copied, qint64 total) {
            if (copied == total)
                QFile::remove(src + "/a");
        }));
        QCOMPARE(error, "Game files changed while moving: " + src);
        QVERIFY(!QFileInfo::exists(dst));
        QCOMPARE(contents(src + "/b"), "second");
    }

    void moveRefusesUnsupportedFiles()
    {
        QTemporaryDir source, dest(QStringLiteral("/dev/shm/sprout-test-XXXXXX"));
        if (!dest.isValid()) QSKIP("No writable /dev/shm");
        QVERIFY(source.isValid());
        const auto src = source.filePath("game"), dst = dest.filePath("game");
        QVERIFY(QDir().mkpath(src));
        QCOMPARE(::mkfifo(QFile::encodeName(src + "/pipe").constData(), 0600), 0);
        QString error;
        QVERIFY(!movePathRecursive(src, dst, &error));
        QCOMPARE(error, "Unsupported file in " + src);
        QVERIFY(!QFileInfo::exists(dst));
        QVERIFY(QFileInfo::exists(src + "/pipe"));
    }

    void healLayoutSplitsBackslashNames()
    {
        namespace fs = std::filesystem;
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString root = temp.path();
        QVERIFY(writeFile(root + "/Data\\Managed\\a.dll", "new"));
        QVERIFY(QDir().mkpath(root + "/Dir\\Sub"));
        QVERIFY(writeFile(root + "/Dir\\Sub/f", "inside"));
        QVERIFY(writeFile(root + "/..\\escape", "x"));
        QVERIFY(QDir().mkpath(root + "/Old") && QDir().mkpath(root + "/Keep"));
        QVERIFY(writeFile(root + "/Old/b.txt", "stale"));
        QVERIFY(writeFile(root + "/Old\\b.txt", "fresh"));
        QVERIFY(writeFile(root + "/Keep/c.txt", "kept"));
        QVERIFY(writeFile(root + "/Keep\\c.txt", "older"));
        const auto now = fs::file_time_type::clock::now();
        fs::last_write_time(QFile::encodeName(root + "/Old/b.txt").toStdString(), now - std::chrono::hours(2));
        fs::last_write_time(QFile::encodeName(root + "/Old\\b.txt").toStdString(), now - std::chrono::hours(1));
        fs::last_write_time(QFile::encodeName(root + "/Keep\\c.txt").toStdString(), now - std::chrono::hours(2));
        QVERIFY(writeFile(root + "/.arachnel-steamidra", R"({"launch":{"path":"Bin\\Game.exe"},"v":1})"));

        QCOMPARE(healWindowsInstallLayout(root), 3);
        QCOMPARE(contents(root + "/Data/Managed/a.dll"), "new");
        QCOMPARE(contents(root + "/Dir/Sub/f"), "inside");
        QCOMPARE(contents(root + "/Old/b.txt"), "fresh");
        QVERIFY(!QFileInfo::exists(root + "/Old\\b.txt"));
        QCOMPARE(contents(root + "/Keep/c.txt"), "kept");
        QVERIFY(QFileInfo::exists(root + "/Keep\\c.txt"));
        QVERIFY(QFileInfo::exists(root + "/..\\escape"));
        const QJsonObject marker = QJsonDocument::fromJson(contents(root + "/.arachnel-steamidra")).object();
        QCOMPARE(marker.value("launch").toObject().value("path").toString(), QString("Bin/Game.exe"));
        QCOMPARE(marker.value("v").toInt(), 1);

        QTemporaryDir plain;
        QVERIFY(writeFile(plain.filePath(".arachnel-steamidra"), "path=Bin\\\\Game.exe;Tools\\x"));
        QCOMPARE(healWindowsInstallLayout(plain.path()), 0);
        QCOMPARE(contents(plain.filePath(".arachnel-steamidra")), "path=Bin/Game.exe;Tools/x");
        QCOMPARE(healWindowsInstallLayout({}), 0);
    }
#endif

    void directDownload_data()
    {
        QTest::addColumn<bool>("truncate");
        QTest::addColumn<bool>("unwritable");
        QTest::newRow("complete") << false << false;
        QTest::newRow("truncated") << true << false;
        QTest::newRow("commit-failure") << false << true;
    }
    void directDownloadNaming_data()
    {
        QTest::addColumn<QString>("path");
        QTest::addColumn<QByteArray>("status");
        QTest::addColumn<QByteArray>("headers");
        QTest::addColumn<QString>("referer");
        QTest::addColumn<QString>("savedAs");
        QTest::addColumn<QString>("error");
        QTest::newRow("name from the link") << "/files/archive.7z" << QByteArray("200 OK") << QByteArray() << ""
                                            << "archive.7z" << "";
        QTest::newRow("name from content-disposition")
            << "/get?id=1" << QByteArray("200 OK") << QByteArray("Content-Disposition: attachment; filename=\"My Game.zip\"\r\n")
            << "https://ref.example/page" << "My Game.zip" << "";
        QTest::newRow("unsafe disposition name is cleaned")
            << "/x" << QByteArray("200 OK") << QByteArray("Content-Disposition: attachment; filename=\"a/b:c?.zip\"\r\n")
            << "" << "CLEANED" << "";
        QTest::newRow("dot-dot name becomes download.bin")
            << "/x" << QByteArray("200 OK") << QByteArray("Content-Disposition: attachment; filename=\"..\"\r\n")
            << "" << "download.bin" << "";
        QTest::newRow("no name at all") << "/" << QByteArray("200 OK") << QByteArray() << "" << "download.bin" << "";
        QTest::newRow("server error") << "/missing.zip" << QByteArray("404 Not Found") << QByteArray() << "" << ""
                                      << "ERROR";
    }
    void directDownloadNaming()
    {
        QFETCH(QString, path);
        QFETCH(QByteArray, status);
        QFETCH(QByteArray, headers);
        QFETCH(QString, referer);
        QFETCH(QString, savedAs);
        QFETCH(QString, error);
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString saveDir = temp.filePath("nested/dir");
        QTcpServer server;
        QByteArray request;
        const auto base = serveReply(server, status, headers, "PKpayload", &request);
        QVERIFY(!base.isEmpty());
        HttpDownloadSession http;
        QSignalSpy done(&http, &HttpDownloadSession::httpFinished), failed(&http, &HttpDownloadSession::httpFailed);
        QVERIFY(http.addJob("1", base + path, referer, saveDir));
        QVERIFY(!http.addJob("1", base + path, referer, saveDir)); // already running
        QTRY_COMPARE(done.size() + failed.size(), 1);
        QCOMPARE(request.contains("\r\nReferer: " + referer.toUtf8() + "\r\n"), !referer.isEmpty());
        QVERIFY(request.contains("Arachnel/0.1"));
        const QStringList files = QDir(saveDir).entryList(QDir::Files);
        if (!error.isEmpty()) {
            QCOMPARE(failed.size(), 1);
            QVERIFY(!failed.first().at(1).toString().isEmpty());
            QVERIFY(files.isEmpty());
            return;
        }
        QCOMPARE(done.size(), 1);
        QCOMPARE(files.size(), 1);
        if (savedAs != QLatin1String("CLEANED"))
            QCOMPARE(files.first(), savedAs);
        else
            QVERIFY2(!files.first().contains('/') && !files.first().contains(':') && files.first().endsWith(".zip"),
                     qPrintable(files.first()));
        QCOMPARE(done.first().at(1).toString(), QDir(saveDir).absoluteFilePath(files.first()));
        QCOMPARE(contents(QDir(saveDir).filePath(files.first())), QByteArray("PKpayload"));
    }
    void refusedDownloadPreservesArchive()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const auto path = temp.filePath("game.zip");
        QVERIFY(writeFile(path, "previous"));
        QTcpServer server;
        QByteArray request;
        const auto base = serveReply(server, "200 OK", {}, "Access denied", &request);
        QVERIFY(!base.isEmpty());
        HttpDownloadSession http;
        QSignalSpy failed(&http, &HttpDownloadSession::httpFailed);
        QVERIFY(http.addJob("1", base + "/game.zip", {}, temp.path()));
        QTRY_COMPARE(failed.size(), 1);
        QVERIFY(failed.first().at(1).toString().contains("Access denied"));
        QCOMPARE(contents(path), QByteArray("previous"));
    }

    void emptyDownloadPreservesArchive()
    {
        for (const QByteArray status : {QByteArray("200 OK"), QByteArray("204 No Content")}) {
            QTemporaryDir temp;
            QVERIFY(temp.isValid());
            const auto path = temp.filePath("game.zip");
            QVERIFY(writeFile(path, "previous"));
            QTcpServer server;
            QByteArray request;
            const auto base = serveReply(server, status, {}, {}, &request);
            QVERIFY(!base.isEmpty());
            HttpDownloadSession http;
            QSignalSpy done(&http, &HttpDownloadSession::httpFinished);
            QSignalSpy failed(&http, &HttpDownloadSession::httpFailed);
            QVERIFY(http.addJob("1", base + "/game.zip", {}, temp.path()));
            QTRY_COMPARE(failed.size(), 1);
            QCOMPARE(done.size(), 0);
            QCOMPARE(contents(path), QByteArray("previous"));
        }
    }

    void directDownloadRefusals()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QVERIFY(writeFile(temp.filePath("file"), "x"));
        HttpDownloadSession http;
        QVERIFY(!http.addJob({}, "http://127.0.0.1:1/a", {}, temp.path()));
        QVERIFY(!http.addJob("1", {}, {}, temp.path()));
        QVERIFY(!http.addJob("1", "http://127.0.0.1:1/a", {}, {}));
        QVERIFY(!http.addJob("1", "ftp://127.0.0.1/a", {}, temp.path()));
        QVERIFY(!http.addJob("1", "file:///etc/passwd", {}, temp.path()));
        QVERIFY(!http.addJob("1", "http://127.0.0.1:1/a", {}, temp.filePath("file/sub")));
    }
    void directDownload()
    {
        QFETCH(bool, truncate);
        QFETCH(bool, unwritable);
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const auto target = temp.filePath("archive");
        if (unwritable) QVERIFY(QDir().mkdir(target));
        else QVERIFY(writeFile(target, "previous"));
        const QByteArray body(2 * 1024 * 1024 + 37, 'a');
        QTcpServer server;
        const auto base = serve(server, body, truncate);
        QVERIFY(!base.isEmpty());
        HttpDownloadSession http;
        QSignalSpy done(&http, &HttpDownloadSession::httpFinished), failed(&http, &HttpDownloadSession::httpFailed);
        QVERIFY(http.addJob("1", base + "/archive", {}, temp.path()));
        QTRY_COMPARE(done.size() + failed.size(), 1);
        QCOMPARE(done.size(), int(!truncate && !unwritable));
        if (unwritable) QVERIFY(QFileInfo(target).isDir());
        else QCOMPARE(contents(target), truncate ? QByteArray("previous") : body);
    }

    void presenceResponse_data()
    {
        QTest::addColumn<QByteArray>("payload");
        QTest::addColumn<bool>("valid");
        QTest::newRow("invalid-json") << QByteArray("<html>Error</html>") << false;
        QTest::newRow("missing-roster") << QByteArray("{}") << false;
        QTest::newRow("bad-row") << QByteArray(R"({"friends":[{}]})") << false;
        QTest::newRow("empty-roster") << QByteArray(R"({"friends":[]})") << true;
    }
    void presenceResponse()
    {
        QFETCH(QByteArray, payload);
        QFETCH(bool, valid);
        QTcpServer server;
        PresenceService presence;
        presence.setRelayBaseUrl(serve(server, payload));
        QSignalSpy roster(&presence, &PresenceService::friendsPresenceReceived);
        QSignalSpy state(&presence, &PresenceService::relayStateChanged);
        presence.refresh();
        QTRY_COMPARE(state.size(), 1);
        QCOMPARE(state.first().first().toBool(), valid);
        QCOMPARE(roster.size(), int(valid));
    }
};

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    if (app.arguments().contains(QStringLiteral("--idle-test-child"))) {
        QTimer::singleShot(10000, &app, &QCoreApplication::quit);
        return app.exec();
    }
    ReliabilityTests tests;
    return QTest::qExec(&tests, argc, argv);
}
#include "reliability_tests.moc"
