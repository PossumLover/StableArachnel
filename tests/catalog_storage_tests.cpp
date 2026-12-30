#include "clear_launcher_data.h"
#include "trailer_cache.h"

#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QtTest>

using namespace arachnel::core;

class CatalogStorageTests : public QObject
{
    Q_OBJECT

    static void respond(QTcpSocket* socket, const QByteArray& body, int status = 200)
    {
        socket->write("HTTP/1.1 " + QByteArray::number(status) + " Result\r\nConnection: close\r\n"
                      "Content-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body);
        socket->disconnectFromHost();
    }

private slots:
    void resetPreservesGameData()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QStringList files{"compatdata/game/pfx/save", "backups/game/original",
                                "settings.json", "cache/.hidden"};
        for (const auto& name : files) {
            QFile file(root.filePath(name));
            QVERIFY(QDir().mkpath(QFileInfo(file).absolutePath()));
            QVERIFY(file.open(QIODevice::WriteOnly));
        }
        QVERIFY(insideLauncherData(root.path(), root.path()));
        QVERIFY(insideLauncherData(root.path(), root.filePath("nested/games")));
        QVERIFY(!insideLauncherData(root.path(), root.path() + "-other/games"));
        QVERIFY(!insideLauncherData(root.path(), QString()));
        QVERIFY(clearLauncherData(root.path()));
        for (int i = 0; i < files.size(); ++i)
            QCOMPARE(QFile::exists(root.filePath(files.at(i))), i < 2);
    }

    void signedSegmentsSurviveRetry()
    {
        QStandardPaths::setTestModeEnabled(true);
        QList<QTcpSocket*> first, second;
        QTcpSocket* refreshed = nullptr;
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        connect(&server, &QTcpServer::newConnection, &server, [&]() {
            auto* socket = server.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, &server, [&, socket]() {
                if (!socket->peek(socket->bytesAvailable()).contains("\r\n\r\n"))
                    return;
                const auto path = socket->readAll().split(' ').at(1);
                if (path == "/master.m3u8")
                    respond(socket, "#EXTM3U\n#EXT-X-STREAM-INF:RESOLUTION=1280x720\nv.m3u8\n");
                else if (path == "/master.m3u8?refresh")
                    refreshed = socket;
                else if (path == "/v.m3u8")
                    respond(socket, "#EXTM3U\ns.ts?id=1\ns.ts?id=2\n#EXT-X-ENDLIST\n");
                else if (path == "/s.ts?id=1")
                    first.append(socket);
                else if (path == "/s.ts?id=2")
                    second.append(socket);
                else
                    respond(socket, "unknown", 404);
            });
        });
        TrailerCache cache;
        QSignalSpy failed(&cache, &TrailerCache::failed);
        QSignalSpy ready(&cache, &TrailerCache::ready);
        const QString url = QStringLiteral("http://127.0.0.1:%1/master.m3u8").arg(server.serverPort());
        cache.prefetch(url);
        QTRY_VERIFY(first.size() == 1 && second.size() == 1);
        respond(first.front(), "error", 500);
        QTRY_COMPARE(failed.size(), 1);
        cache.prefetch(url);
        QTRY_VERIFY(first.size() == 2 && second.size() == 2);
        cache.prefetch(url + "?refresh");
        QTRY_VERIFY(refreshed);
        respond(second.front(), "obsolete");
        respond(first.back(), "one");
        respond(second.back(), "two");
        QTRY_COMPARE(ready.size(), 1);
        respond(refreshed, "error", 500);
        QTRY_COMPARE(failed.size(), 2);
        QVERIFY(!cache.localUrlFor(url).isEmpty());
        QDir dir = QFileInfo(QUrl(cache.localUrlFor(url)).toLocalFile()).dir();
        QFile playlist(dir.filePath("video.m3u8"));
        QVERIFY(playlist.open(QIODevice::ReadOnly));
        const auto lines = playlist.readAll().split('\n');
        playlist.close();
        QVERIFY(lines.size() >= 3);
        for (int i = 1; i <= 2; ++i) {
            QFile segment(dir.filePath(QString::fromUtf8(lines.at(i))));
            QVERIFY(segment.open(QIODevice::ReadOnly));
            QCOMPARE(segment.readAll(), i == 1 ? QByteArray("one") : QByteArray("two"));
        }
        QVERIFY(dir.removeRecursively());
    }
};

QTEST_GUILESS_MAIN(CatalogStorageTests)
#include "catalog_storage_tests.moc"
