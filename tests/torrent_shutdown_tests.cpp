#include <QtTest>
#include <QSemaphore>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QThreadPool>
#include <atomic>
#include <libtorrent/create_torrent.hpp>
#include <libtorrent/extensions.hpp>
#include <libtorrent/magnet_uri.hpp>
#include <libtorrent/torrent_info.hpp>
#include <QSignalSpy>
#include "torrent_metadata_fetcher.h"
#include "torrent_session.h"
#include "../src/core/torrent/torrent_session_internal.h"
} // namespace arachnel::core

namespace arachnel::core {
struct ShutdownLatch {
    QSemaphore release;
    std::atomic_bool started{false};
    std::atomic_bool done{false};
};

struct SlowExtension : lt::plugin {
    explicit SlowExtension(std::shared_ptr<ShutdownLatch> latch) : latch(std::move(latch)) {}
    ~SlowExtension() override {
        latch->started = true;
        latch->release.tryAcquire(1, 2000);
        latch->done = true;
    }
    std::shared_ptr<ShutdownLatch> latch;
};


// A seed on 127.0.0.1 for one generated file, and a TorrentSession that only talks to it.
struct LocalSeed {
    QTemporaryDir seedDir;
    QByteArray content;
    std::shared_ptr<lt::torrent_info> info;
    std::unique_ptr<lt::session> session;

    static lt::settings_pack localSettings()
    {
        lt::settings_pack settings;
        settings.set_bool(lt::settings_pack::enable_dht, false);
        settings.set_bool(lt::settings_pack::enable_lsd, false);
        settings.set_bool(lt::settings_pack::enable_upnp, false);
        settings.set_bool(lt::settings_pack::enable_natpmp, false);
        settings.set_bool(lt::settings_pack::allow_multiple_connections_per_ip, true);
        settings.set_str(lt::settings_pack::listen_interfaces, "127.0.0.1:0");
        settings.set_int(lt::settings_pack::alert_mask, lt::alert_category::all);
        // Test pacing only: reconnect to the seed at once after a resume (default 60 s).
        settings.set_int(lt::settings_pack::min_reconnect_time, 1);
        settings.set_int(lt::settings_pack::stop_tracker_timeout, 1);
        return settings;
    }

    bool start()
    {
        content.resize(300 * 1024);
        for (qsizetype i = 0; i < content.size(); ++i)
            content[i] = static_cast<char>((i * 7 + i / 1024) & 0xff);
        if (!QDir(seedDir.path()).mkpath(QStringLiteral("Game")))
            return false;
        QFile file(seedDir.filePath(QStringLiteral("Game/data.bin")));
        if (!file.open(QIODevice::WriteOnly) || file.write(content) != content.size())
            return false;
        file.close();
        lt::file_storage fs;
        lt::add_files(fs, seedDir.filePath(QStringLiteral("Game")).toStdString());
        lt::create_torrent torrent(fs, 16 * 1024);
        lt::set_piece_hashes(torrent, seedDir.path().toStdString());
        std::vector<char> encoded;
        lt::bencode(std::back_inserter(encoded), torrent.generate());
        info = std::make_shared<lt::torrent_info>(encoded.data(), static_cast<int>(encoded.size()));
        session = std::make_unique<lt::session>(lt::session_params{localSettings()});
        lt::add_torrent_params params;
        params.ti = info;
        params.save_path = seedDir.path().toStdString();
        const lt::torrent_handle handle = session->add_torrent(params);
        // Only serve once the file is checked: a peer that connects earlier is turned away.
        QElapsedTimer waited;
        waited.start();
        while (handle.status().state != lt::torrent_status::seeding && waited.elapsed() < 10000)
            QTest::qWait(20);
        return handle.status().state == lt::torrent_status::seeding;
    }
    QString magnet() const
    {
        return QString::fromStdString(lt::make_magnet_uri(*info))
            + QStringLiteral("&x.pe=127.0.0.1:%1").arg(session->listen_port());
    }
};

class TorrentSessionTests : public QObject {
    Q_OBJECT

    // The engine winds down on the thread pool. With the public trackers Sprout adds, that
    // waits on their name lookups (about 10 s), so tests that download wait for it here
    // rather than in cleanupTestCase's short budget.
    static void waitForEngineShutdown() {
        QVERIFY(QThreadPool::globalInstance()->waitForDone(60000));
    }
private slots:
    void initTestCase() {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(QStringLiteral("SproutTests"));
        QCoreApplication::setApplicationName(QStringLiteral("SproutShutdownTests"));
    }
    void unusedEngineStaysDormant() {
        TorrentSession session;
        QVERIFY(!session.m_impl);
        QVERIFY(session.isAvailable());
        session.shutdown();
        QVERIFY(!session.isAvailable());
        QVERIFY(!session.addJob(QStringLiteral("late"), {}, {}));
        session.shutdown();
    }
    void slowEngineShutdownKeepsEventLoopAlive() {
        TorrentSession session;
        lt::settings_pack settings;
        settings.set_bool(lt::settings_pack::enable_dht, false);
        settings.set_bool(lt::settings_pack::enable_lsd, false);
        settings.set_bool(lt::settings_pack::enable_upnp, false);
        settings.set_bool(lt::settings_pack::enable_natpmp, false);
        settings.set_str(lt::settings_pack::listen_interfaces, "127.0.0.1:0");
        session.m_impl = std::make_unique<TorrentSession::Impl>(settings);
        auto latch = std::make_shared<ShutdownLatch>();
        session.m_impl->session.add_extension(std::make_shared<SlowExtension>(latch));
        session.m_impl->session.get_settings();
        QTemporaryDir dir;
        QVERIFY(session.addJob(QStringLiteral("test"),
            QStringLiteral("magnet:?xt=urn:btih:aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"), dir.path()));
        QElapsedTimer elapsed; elapsed.start();
        session.shutdown();
        QVERIFY2(elapsed.elapsed() < 500, "Shutdown waited for the engine on the caller thread");
        QVERIFY(!session.m_impl);
        QVERIFY(!session.isAvailable());
        bool heartbeat = false;
        QTimer::singleShot(0, this, [&]() { heartbeat = true; });
        QTRY_VERIFY(heartbeat);
        QTRY_VERIFY(latch->started.load());
        QVERIFY(!latch->done.load());
        latch->release.release();
        QTRY_VERIFY(latch->done.load());
        session.shutdown();
        QVERIFY(!session.addJob(QStringLiteral("late"), {}, dir.path()));
    }
    void magnetProbeCancelKeepsEventLoopAlive() {
        // A tracker that answers "started" but never "stopped", so the probe's engine has to
        // wait for it while shutting down. Turning TorBox on cancels the probe from the UI.
        QTcpServer tracker;
        QVERIFY(tracker.listen(QHostAddress::LocalHost));
        int announces = 0;
        connect(&tracker, &QTcpServer::newConnection, this, [&]() {
            while (QTcpSocket* socket = tracker.nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, socket, [&announces, socket]() {
                    if (socket->readAll().contains("event=stopped"))
                        return;
                    ++announces;
                    socket->write("HTTP/1.0 200 OK\r\n\r\nd8:intervali1800e5:peers0:e");
                    socket->disconnectFromHost();
                });
            }
        });
        const QString magnet =
            QStringLiteral("magnet:?xt=urn:btih:bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"
                           "&tr=http://127.0.0.1:%1/announce").arg(tracker.serverPort());
        MagnetMetadataProbe probe;
        QSignalSpy finished(&probe, &MagnetMetadataProbe::finished);
        QVERIFY(probe.start(magnet, 60000));
        QTRY_VERIFY(announces > 0);
        QTest::qWait(300);
        QElapsedTimer elapsed; elapsed.start();
        probe.cancel();
        QVERIFY2(elapsed.elapsed() < 500, "cancel() waited for the engine on the caller thread");
        QVERIFY(!probe.busy());
        QVERIFY(probe.start(magnet, 60000));
        QVERIFY(probe.busy());
        probe.cancel();
        QTest::qWait(300);
        QCOMPARE(finished.size(), 0);
    }
    void magnetProbeCancelDropsQueuedResult() {
        // Cancel after a probe has queued its result but before it is delivered, as when
        // TorBox is turned on just as a probe ends.
        struct CancelOnDelivery : QObject {
            MagnetMetadataProbe* probe = nullptr;
            bool armed = true;
            bool eventFilter(QObject*, QEvent* event) override {
                if (armed && event->type() == QEvent::MetaCall) {
                    armed = false;
                    probe->cancel();
                }
                return false;
            }
        };
        MagnetMetadataProbe probe;
        QSignalSpy finished(&probe, &MagnetMetadataProbe::finished);
        CancelOnDelivery filter;
        filter.probe = &probe;
        probe.installEventFilter(&filter);
        // A zero timeout ends the probe with an empty result on its first poll.
        const QString first = QStringLiteral("magnet:?xt=urn:btih:cccccccccccccccccccccccccccccccccccccccc");
        QVERIFY(probe.start(first, 0));
        QTRY_VERIFY(!filter.armed);
        QTest::qWait(100);
        QCOMPARE(finished.size(), 0);
        QVERIFY(!probe.busy());
        const QString second = QStringLiteral("magnet:?xt=urn:btih:dddddddddddddddddddddddddddddddddddddddd");
        QVERIFY(probe.start(second, 0));
        QTRY_COMPARE(finished.size(), 1);
        QCOMPARE(finished.first().first().toString(), second);
        probe.cancel();
    }
    void cleanupTestCase() {
        QVERIFY(QThreadPool::globalInstance()->waitForDone(5000));
    }
    void downloadsFromLocalSeedAndFinishes() {
        LocalSeed seed;
        QVERIFY(seed.start());
        QTemporaryDir downloads;
        TorrentSession session;
        session.m_impl = std::make_unique<TorrentSession::Impl>(LocalSeed::localSettings());
        // A resume file left by an interrupted run would replace the magnet (and its seed peer).
        session.removeResumeFile(QStringLiteral("job"));
        QSignalSpy progress(&session, &TorrentSession::torrentProgress);
        QSignalSpy finished(&session, &TorrentSession::torrentFinished);
        QSignalSpy failed(&session, &TorrentSession::torrentFailed);
        QVERIFY(session.addJob(QStringLiteral("job"), seed.magnet(), downloads.path()));
        {
            // Stands in for a resume file saved mid-download; finishing must delete it.
            QFile resume(TorrentSession::resumeDirectory() + QStringLiteral("/job.resume"));
            QVERIFY(resume.open(QIODevice::WriteOnly));
            resume.write("stale");
        }
        QTRY_VERIFY_WITH_TIMEOUT(finished.size() == 1 || failed.size() > 0, 60000);
        QCOMPARE(failed.size(), 0);
        QCOMPARE(finished.first().at(0).toString(), QStringLiteral("job"));
        QCOMPARE(finished.first().at(1).toString(), downloads.path());
        QFile file(downloads.filePath(QStringLiteral("Game/data.bin")));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), seed.content);
        // Progress is polled, so a fast download may finish before any report; reports that
        // do arrive are only sent when something changed.
        for (int i = 1; i < progress.size(); ++i)
            QVERIFY(progress.at(i) != progress.at(i - 1));
        // The job is forgotten once finished: no resume file, nothing left to report.
        QVERIFY(!QFile::exists(TorrentSession::resumeDirectory() + QStringLiteral("/job.resume")));
        QVERIFY(!session.m_impl->handles.contains(QStringLiteral("job")));
        session.shutdown();
        waitForEngineShutdown();
    }
    void pausedDownloadReportsPausedAndResumes() {
        LocalSeed seed;
        QVERIFY(seed.start());
        QTemporaryDir downloads;
        TorrentSession session;
        session.m_impl = std::make_unique<TorrentSession::Impl>(LocalSeed::localSettings());
        // A resume file left by an interrupted run would replace the magnet (and its seed peer).
        session.removeResumeFile(QStringLiteral("job"));
        QSignalSpy progress(&session, &TorrentSession::torrentProgress);
        QSignalSpy finished(&session, &TorrentSession::torrentFinished);
        QVERIFY(session.addJob(QStringLiteral("job"), seed.magnet(), downloads.path()));
        session.setPaused(QStringLiteral("job"), true);
        QVERIFY(session.isPaused(QStringLiteral("job")));
        QTRY_VERIFY_WITH_TIMEOUT(!progress.isEmpty() && progress.last().at(6).toString() == QStringLiteral("paused"), 10000);
        QCOMPARE(progress.last().at(4).toInt(), 0); // no download rate while paused
        const qsizetype reports = progress.size();
        QTest::qWait(1500);
        QCOMPARE(finished.size(), 0);
        // Polls while paused change nothing, so nothing more is reported.
        QCOMPARE(progress.size(), reports);
        session.setPaused(QStringLiteral("job"), false);
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 60000);
        session.shutdown();
        waitForEngineShutdown();
    }
};
} // namespace arachnel::core

QTEST_GUILESS_MAIN(arachnel::core::TorrentSessionTests)
#include "torrent_shutdown_tests.moc"
