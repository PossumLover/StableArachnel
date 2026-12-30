// Pins what a restart does to every kind of saved download, and how settings.json is read back
// (every key, defaults, legacy keys and malformed values).
#include "http_download_session.h"
#include "job_model.h"
#include "job_orchestrator.h"
#include "job_store.h"
#include "settings_store.h"
#include "storage_library_model.h"
#include "torrent_session.h"
#include "transport_stubs.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

#include <algorithm>

using namespace arachnel::core;

namespace {

QString settingsPath()
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dir);
    return dir + QStringLiteral("/settings.json");
}

void writeSettings(const QByteArray& json)
{
    QFile::remove(settingsPath());
    if (json.isNull())
        return;
    QFile file(settingsPath());
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(json);
}

// Test folders by name; anything else is the machine's default location.
QString storageName(const QString& path)
{
    for (const auto& name : {QStringLiteral("lib-a"), QStringLiteral("lib-b")}) {
        if (path.endsWith(QLatin1Char('/') + name))
            return name;
    }
    return QStringLiteral("default");
}

QString describe(const SettingsStore& s)
{
    QStringList out;
    out << QStringLiteral("notify=%1 torbox=%2 max=%3 check=%4 install=%5 app=%6 adult=%7 pre=%8")
               .arg(s.achievementNotifications()).arg(s.torboxEnabled()).arg(s.maxConcurrentDownloads())
               .arg(s.autoCheckUpdates()).arg(s.autoInstallUpdates()).arg(s.autoCheckAppUpdates())
               .arg(s.hideAdultGames()).arg(s.includeAppPreReleases());
    out << QStringLiteral("lang=%1 onboarded=%2 args=%3 proton=%4 legacy=%5")
               .arg(s.uiLanguage()).arg(s.onboardingCompleted()).arg(s.globalLaunchArgs(), s.defaultProtonId(),
                                                                       s.legacyProtonPath());
    out << QStringLiteral("priority=") + s.protonPriority().join(QLatin1Char(','));
    QStringList bookmarks;
    for (const auto& value : s.bookmarks()) {
        const auto row = value.toMap();
        bookmarks << QStringLiteral("%1/%2/%3/%4").arg(row.value("entryId").toString(), row.value("title").toString(),
                                                      row.value("coverUrl").toString(), row.value("sourceName").toString());
    }
    out << QStringLiteral("bookmarks=") + bookmarks.join(QLatin1Char(','));
    QStringList libraries;
    for (const auto& library : s.storageLibraries()->libraries())
        // The default library's label is the machine's drive name, so only test labels are shown.
        libraries << QStringLiteral("%1/%2/%3/%4")
                         .arg(library.id, storageName(library.path) == QLatin1String("default") ? "-" : library.label,
                              storageName(library.path))
                         .arg(library.isDefault);
    out << QStringLiteral("libraries=") + libraries.join(QLatin1Char(','));
    out << QStringLiteral("roots=%1,%2").arg(storageName(s.libraryRoot()), storageName(s.downloadsRoot()));
    QStringList sources;
    for (const auto& source : s.sources())
        sources << QStringLiteral("%1/%2/%3/%4/%5/%6").arg(source.id, source.name, source.catalogUrl, source.iconName)
                       .arg(source.enabled).arg(source.capabilities.join(QLatin1Char('+')));
    out << QStringLiteral("sources=") + sources.join(QLatin1Char(','));
    QStringList states;
    const auto pluginStates = s.pluginEnabledStates();
    for (auto it = pluginStates.cbegin(); it != pluginStates.cend(); ++it)
        states << QStringLiteral("%1:%2").arg(it.key()).arg(it.value());
    std::sort(states.begin(), states.end());
    out << QStringLiteral("plugins=") + states.join(QLatin1Char(','));
    return out.join(QLatin1Char('\n'));
}

struct Restored {
    QString status;
    QString detail;
    int progress = -1;
    bool torbox = false;
    bool completedAtSet = false;
    bool kept = false;
};

} // namespace

class JobsSettingsTests : public QObject {
    Q_OBJECT

private slots:
    void resetSuppressesLateJobWrites()
    {
        JobStore store;
        store.save();
        const QString path = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
            + QStringLiteral("/jobs.json");
        store.stopForDataClear();
        QVERIFY(QFile::remove(path));
        store.setJobs({JobEntry{}});
        QVERIFY(!QFile::exists(path));
    }

    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setApplicationName(QStringLiteral("sprout-jobs-settings-tests"));
    }

    void restoreJobs_data()
    {
        QTest::addColumn<QString>("kind");
        QTest::addColumn<QString>("status");
        QTest::addColumn<QString>("detail");
        QTest::addColumn<QString>("transport");
        QTest::addColumn<bool>("artifact");
        QTest::addColumn<bool>("torboxOn");
        QTest::addColumn<QString>("completedAt");
        QTest::addColumn<QString>("expectStatus");
        QTest::addColumn<QString>("expectDetail");
        QTest::addColumn<int>("expectProgress");
        QTest::addColumn<bool>("expectTorbox");
        QTest::addColumn<bool>("expectCompletedAt");
        QTest::addColumn<QString>("started");
        QTest::addColumn<bool>("needsPluginResume");
        const QString recent = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
        const QString old = QStringLiteral("2000-01-01T00:00:00Z");

        QTest::newRow("move in flight fails") << "move" << "downloading" << "Moving" << "torrent" << false << false << ""
            << "failed" << "Move interrupted" << 40 << false << true << "" << false;
        QTest::newRow("finished move stays") << "move" << "completed" << "Moved" << "torrent" << false << false << recent
            << "completed" << "Moved" << 40 << false << true << "" << false;
        QTest::newRow("plugin downloading resumes later") << "download" << "downloading" << "x" << "plugin" << false << true << ""
            << "starting" << "Resuming…" << 40 << false << false << "" << true;
        QTest::newRow("plugin paused stays paused") << "download" << "paused" << "x" << "plugin" << false << false << ""
            << "paused" << "x" << 40 << false << false << "" << false;
        QTest::newRow("plugin completed stays") << "download" << "completed" << "done" << "plugin" << false << false << recent
            << "completed" << "done" << 40 << false << true << "" << false;
        QTest::newRow("plugin false torrent failure is retried") << "download" << "failed" << "Failed to start TORRENT: x"
            << "plugin" << false << false << recent << "starting" << "Resuming…" << 40 << false << false << "" << true;
        QTest::newRow("plugin real failure stays") << "download" << "failed" << "Disk full" << "plugin" << false << false
            << recent << "failed" << "Disk full" << 40 << false << true << "" << false;
        QTest::newRow("http installing with file is a finished download") << "download" << "installing" << "Installing"
            << "http" << true << false << "" << "completed" << "Download complete" << 100 << false << true << "" << false;
        QTest::newRow("http installing without file downloads again") << "download" << "installing" << "Installing"
            << "http" << false << true << "" << "starting" << "Installing" << 40 << false << false << "http" << false;
        QTest::newRow("http queued starts") << "download" << "queued" << "" << "http" << false << false << ""
            << "starting" << "" << 40 << false << false << "http" << false;
        QTest::newRow("http paused restarts paused") << "download" << "paused" << "" << "http" << false << false << ""
            << "paused" << "" << 40 << false << false << "http" << false;
        QTest::newRow("torrent downloading starts") << "download" << "downloading" << "" << "torrent" << false << false << ""
            << "starting" << "" << 40 << false << false << "torrent" << false;
        QTest::newRow("torrent seeding is active") << "download" << "seeding" << "" << "torrent" << false << false << ""
            << "starting" << "" << 40 << false << false << "torrent" << false;
        QTest::newRow("torrent paused starts paused") << "download" << "paused" << "" << "torrent" << false << false << ""
            << "paused" << "" << 40 << false << false << "torrent" << false;
        QTest::newRow("torrent moves to torbox") << "download" << "downloading" << "" << "torrent" << false << true << ""
            << "starting" << "" << 40 << true << false << "" << false;
        QTest::newRow("paused torrent moves to torbox, not started") << "download" << "paused" << "" << "torrent" << false
            << true << "" << "paused" << "" << 40 << true << false << "" << false;
        QTest::newRow("paused hydra link waits") << "download" << "paused" << "" << "hydra" << false << false << ""
            << "paused" << "" << 40 << false << false << "" << false;
        QTest::newRow("recent failure kept") << "download" << "failed" << "Tracker error" << "torrent" << false << true
            << recent << "failed" << "Tracker error" << 40 << false << true << "" << false;
        QTest::newRow("old finished job pruned") << "download" << "completed" << "" << "torrent" << false << false << old
            << "" << "" << -1 << false << false << "" << false;
        QTest::newRow("finished job without time pruned") << "download" << "completed" << "" << "torrent" << false << false
            << "" << "" << "" << -1 << false << false << "" << false;
        QTest::newRow("cancelled kept while recent") << "download" << "cancelled" << "" << "torrent" << false << false << recent
            << "cancelled" << "" << 40 << false << true << "" << false;
    }

    void restoreJobs()
    {
        QFETCH(QString, kind);
        QFETCH(QString, status);
        QFETCH(QString, detail);
        QFETCH(QString, transport);
        QFETCH(bool, artifact);
        QFETCH(bool, torboxOn);
        QFETCH(QString, completedAt);
        QFETCH(QString, expectStatus);
        QFETCH(QString, expectDetail);
        QFETCH(int, expectProgress);
        QFETCH(bool, expectTorbox);
        QFETCH(bool, expectCompletedAt);
        QFETCH(QString, started);
        QFETCH(bool, needsPluginResume);

        transport_test::reset();
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        SettingsStore settings;
        settings.setTorboxApiKey({});
        settings.setTorboxEnabled(torboxOn);
        JobEntry job;
        job.id = QStringLiteral("job");
        job.entryId = QStringLiteral("steam-1");
        job.kind = kind == QLatin1String("move") ? JobKind::Move : JobKind::Download;
        job.status = status;
        job.detail = detail;
        job.progress = 40;
        job.completedAt = completedAt;
        job.savePath = dir.path();
        job.pluginDownload = transport == QLatin1String("plugin");
        job.httpDownload = transport == QLatin1String("http");
        job.magnetUri = transport == QLatin1String("hydra") ? QStringLiteral("hydra:abc")
                      : job.httpDownload                  ? QStringLiteral("https://example.invalid/a.zip")
                                                          : QStringLiteral("magnet:?xt=urn:btih:abc");
        if (artifact) {
            job.artifactPath = dir.filePath("a.zip");
            QFile file(job.artifactPath);
            QVERIFY(file.open(QIODevice::WriteOnly));
        } else if (job.httpDownload) {
            job.artifactPath = dir.filePath("missing.zip");
        }
        JobStore store;
        store.setJobs({job});
        JobModel jobs;
        TorrentSession torrent;
        HttpDownloadSession http;
        JobOrchestrator orchestrator(&settings, &store, &torrent, &http, &jobs);
        orchestrator.restoreJobs();

        const JobEntry* after = store.jobById(job.id);
        QCOMPARE(after != nullptr, expectProgress >= 0);
        QCOMPARE(jobs.rowCount(), expectProgress >= 0 ? 1 : 0);
        if (after) {
            QCOMPARE(after->status, expectStatus);
            QCOMPARE(after->detail, expectDetail);
            QCOMPARE(after->progress, expectProgress);
            QCOMPARE(after->torboxDownload, expectTorbox);
            QCOMPARE(!after->completedAt.isEmpty(), expectCompletedAt);
            if (expectCompletedAt && completedAt.isEmpty())
                QVERIFY(QDateTime::fromString(after->completedAt, Qt::ISODate).isValid());
        }
        QCOMPARE(transport_test::torrentStarts, started == QLatin1String("torrent") ? QStringList{job.id} : QStringList{});
        QCOMPARE(transport_test::httpStarts, started == QLatin1String("http") ? QStringList{job.id} : QStringList{});
        if (expectStatus == QLatin1String("paused")) {
            // A paused job must not be started behind the user's back (TorBox would fail it here).
            QTest::qWait(300);
            QCOMPARE(store.jobById(job.id)->status, QStringLiteral("paused"));
        }
        QCOMPARE(orchestrator.pluginJobsNeedingResume(),
                 needsPluginResume ? QVector<QString>{job.id} : QVector<QString>{});
    }

    void settingsLoad_data()
    {
        QTest::addColumn<QByteArray>("json");
        QTest::addColumn<QString>("expected");
        QTest::addColumn<bool>("rewritten");

        QTest::newRow("every key")
            << QByteArray("{'achievementNotifications':false,'torboxEnabled':true,'maxConcurrentDownloads':5,"
                          "'autoCheckUpdates':false,'autoInstallUpdates':true,'autoCheckAppUpdates':false,"
                          "'hideAdultGames':false,'includeAppPreReleases':true,'uiLanguage':'RU',"
                          "'onboardingCompleted':false,'globalLaunchArgs':'-x','defaultProtonId':'ge-9',"
                          "'protonPath':'/opt/proton','lastLaunchedAppVersion':'0.3.1',"
                          "'protonPriority':[' ge-9 ','',5,'ge-9','valve'],"
                          "'bookmarks':[{'id':' a ','title':' A ','coverUrl':' c ','sourceName':' s '},'b',"
                          "{'id':''},'a',' '],'bookmarkedEntryIds':['ignored'],"
                          "'storageLibraries':[{'id':'one','label':'One','path':'LIBA','isDefault':true},"
                          "{'id':'','path':'LIBB'},{'id':'two','path':''},{'id':'three','label':'Three','path':'LIBB'}],"
                          "'libraryRoot':'ignored','sources':[{'id':'freetp','name':'FreeTP','catalogUrl':'u',"
                          "'iconName':'i','enabled':false,'capabilities':['search']},{'id':'x','name':''},{'id':'','name':'N'},"
                          "{'id':'y','name':'Y','repository':'r'}],'freetpCatalogUrl':'legacy',"
                          "'pluginStates':{'p1':false,'p2':{'enabled':false},'p3':{},'p4':'yes'}}")
            << QStringLiteral(
                   "notify=0 torbox=1 max=5 check=0 install=1 app=0 adult=0 pre=1\n"
                   "lang=ru onboarded=0 args=-x proton=ge-9 legacy=/opt/proton\n"
                   "priority=ge-9,valve\n"
                   "bookmarks=a/A/c/s,b///\n"
                   "libraries=one/One/lib-a/1,three/Three/lib-b/0\n"
                   "roots=lib-a,default\n"
                   "sources=freetp/FreeTP/u/i/0/search,y/Y//storefront/1/search+install+update\n"
                   "plugins=p1:0,p2:0,p3:1,p4:1")
            << false;
        QTest::newRow("empty object uses defaults")
            << QByteArray("{}")
            << QStringLiteral("notify=1 torbox=0 max=2 check=1 install=0 app=1 adult=1 pre=0\n"
                              "lang=en onboarded=1 args= proton= legacy=\n"
                              "priority=\nbookmarks=\nlibraries=default/-/default/1\nroots=default,default\nsources=\nplugins=")
            << false;
        QTest::newRow("max downloads is clamped")
            << QByteArray("{'maxConcurrentDownloads':99}")
            << QStringLiteral("notify=1 torbox=0 max=8 check=1 install=0 app=1 adult=1 pre=0\n"
                              "lang=en onboarded=1 args= proton= legacy=\n"
                              "priority=\nbookmarks=\nlibraries=default/-/default/1\nroots=default,default\nsources=\nplugins=")
            << false;
        QTest::newRow("max downloads not a number")
            << QByteArray("{'maxConcurrentDownloads':'x'}")
            << QStringLiteral("notify=1 torbox=0 max=2 check=1 install=0 app=1 adult=1 pre=0\n"
                              "lang=en onboarded=1 args= proton= legacy=\n"
                              "priority=\nbookmarks=\nlibraries=default/-/default/1\nroots=default,default\nsources=\nplugins=")
            << false;
        QTest::newRow("legacy bookmark ids and roots")
            << QByteArray("{'bookmarkedEntryIds':['a','a','b'],'libraryRoot':'LIBA','downloadsRoot':'LIBB',"
                          "'storageLibraries_unused':1}")
            << QStringLiteral("notify=1 torbox=0 max=2 check=1 install=0 app=1 adult=1 pre=0\n"
                              "lang=en onboarded=1 args= proton= legacy=\n"
                              "priority=\nbookmarks=a///,b///\nlibraries=default/-/default/1\nroots=lib-a,lib-b\nsources=\nplugins=")
            << false;
        QTest::newRow("storage libraries all invalid fall back to default")
            << QByteArray("{'storageLibraries':[{'id':'x'}],'libraryRoot':'LIBB'}")
            << QStringLiteral("notify=1 torbox=0 max=2 check=1 install=0 app=1 adult=1 pre=0\n"
                              "lang=en onboarded=1 args= proton= legacy=\n"
                              "priority=\nbookmarks=\nlibraries=default/-/default/1\nroots=default,default\nsources=\nplugins=")
            << false;
        // Saved straight away. On Windows this used to fail while load() still held the file open,
        // and only the retry 5 s later wrote it.
        QTest::newRow("legacy freetp url becomes a source and is saved")
            << QByteArray("{'freetpCatalogUrl':'  https://freetp.example/c.json  '}")
            << QStringLiteral("notify=1 torbox=0 max=2 check=1 install=0 app=1 adult=1 pre=0\n"
                              "lang=en onboarded=1 args= proton= legacy=\n"
                              "priority=\nbookmarks=\nlibraries=default/-/default/1\nroots=default,default\n"
                              "sources=freetp/FreeTP/https://freetp.example/c.json/storefront/1/search+install+update\nplugins=")
            << true;
        QTest::newRow("not json reads as empty")
            << QByteArray("not json")
            << QStringLiteral("notify=1 torbox=0 max=2 check=1 install=0 app=1 adult=1 pre=0\n"
                              "lang=en onboarded=1 args= proton= legacy=\n"
                              "priority=\nbookmarks=\nlibraries=default/-/default/1\nroots=default,default\nsources=\nplugins=")
            << false;
    }

    void settingsLoad()
    {
        QFETCH(QByteArray, json);
        QFETCH(QString, expected);
        QFETCH(bool, rewritten);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        // Rows are written with ' for " so the table stays readable without raw strings.
        json.replace('\'', '"');
        json.replace("LIBA", dir.filePath("lib-a").toUtf8()).replace("LIBB", dir.filePath("lib-b").toUtf8());
        writeSettings(json);
        SettingsStore settings;
        QSignalSpy sources(&settings, &SettingsStore::sourcesChanged);
        QSignalSpy bookmarks(&settings, &SettingsStore::bookmarkedEntryIdsChanged);
        QSignalSpy achievements(&settings, &SettingsStore::achievementNotificationsChanged);
        settings.load();
        QCOMPARE(describe(settings), expected);
        QCOMPARE(sources.size(), 1);
        QCOMPARE(bookmarks.size(), 1);
        QCOMPARE(achievements.size(), 1);
        QFile saved(settingsPath());
        QVERIFY(saved.open(QIODevice::ReadOnly));
        const QByteArray now = saved.readAll();
        QCOMPARE(now != json, rewritten);
        QFile::remove(settingsPath());
    }

    void settingsLoadWithoutFile()
    {
        writeSettings(QByteArray());
        SettingsStore settings;
        settings.setSources({SourcePluginInfo{}});
        QFile::remove(settingsPath());
        QSignalSpy sources(&settings, &SettingsStore::sourcesChanged);
        QSignalSpy bookmarks(&settings, &SettingsStore::bookmarkedEntryIdsChanged);
        QSignalSpy onboarding(&settings, &SettingsStore::onboardingCompletedChanged);
        QSignalSpy achievements(&settings, &SettingsStore::achievementNotificationsChanged);
        settings.load();
        QVERIFY(settings.sources().isEmpty());
        QVERIFY(!settings.onboardingCompleted());
        QCOMPARE(sources.size(), 1);
        QCOMPARE(onboarding.size(), 1);
        QCOMPARE(bookmarks.size(), 0);
        QCOMPARE(achievements.size(), 0);
        QVERIFY(!QFileInfo::exists(settingsPath()));
    }
};

QTEST_GUILESS_MAIN(JobsSettingsTests)
#include "jobs_settings_tests.moc"
