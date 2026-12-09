// Pins how a catalog card gets its cover: which URLs are fetched and in what order, what the
// card ends up showing, and when nothing is fetched at all.
#include "catalog_cover_coordinator.h"
#include "catalog_model.h"
#include "cover_image_cache.h"
#include "fake_network.h"
#include "game_metadata_service.h"
#include "settings_store.h"

#include <QCoreApplication>
#include <QDir>
#include <QStandardPaths>
#include <QtTest>

#include <functional>
#include <memory>

using namespace arachnel::core;

namespace {

const QString kFeed = QStringLiteral("https://feed.example/cover.jpg");
const QString kThumb = QStringLiteral("https://cdn.akamai.steamstatic.com/steam/apps/10/library_600x900.jpg");
const QString kHq = QStringLiteral("https://cdn.akamai.steamstatic.com/steam/apps/10/library_600x900_2x.jpg");
const QString kHeader = QStringLiteral("https://cdn.akamai.steamstatic.com/steam/apps/10/header.jpg");

QString shortName(const QUrl& url)
{
    const QString s = url.toString(QUrl::RemoveQuery);
    if (s == kFeed)
        return QStringLiteral("feed");
    if (s == kThumb)
        return QStringLiteral("thumb");
    if (s == kHq)
        return QStringLiteral("hq");
    if (s == kHeader)
        return QStringLiteral("header");
    if (url.path().contains(QStringLiteral("storesearch")))
        return QStringLiteral("search");
    return url.host() + url.path();
}

// Everything a coordinator needs, with one catalog entry ("e1") and a scripted network.
struct Fixture {
    FakeNetwork network;
    QSet<QString> okUrls;
    QVector<CatalogEntry> entries;
    SettingsStore settings;
    CatalogModel model;
    std::unique_ptr<CoverImageCache> cache;
    std::unique_ptr<GameMetadataService> metadata;
    std::unique_ptr<CatalogCoverCoordinator> coordinator;
    QStringList applied;

    Fixture()
    {
        network.handler = [this](const QNetworkRequest& req, const QByteArray&) {
            return okUrls.contains(req.url().toString()) ? Response{"image-bytes"} : Response{"", 404};
        };
        CatalogEntry entry;
        entry.id = QStringLiteral("e1");
        entry.title = QStringLiteral("Game");
        entries << entry;
    }
    CatalogEntry& entry() { return entries.first(); }
    void start()
    {
        cache = std::make_unique<CoverImageCache>(nullptr, &network);
        metadata = std::make_unique<GameMetadataService>(nullptr, &network);
        coordinator = std::make_unique<CatalogCoverCoordinator>(
            cache.get(), metadata.get(), &settings, &model,
            [this](const QString& id) -> CatalogEntry* {
                for (auto& e : entries) {
                    if (e.id == id)
                        return &e;
                }
                return nullptr;
            },
            [this]() -> QVector<CatalogEntry>& { return entries; });
        QObject::connect(coordinator.get(), &CatalogCoverCoordinator::coverApplied, coordinator.get(),
                         [this](const QString&, const QString& url) { applied << describeCover(url); });
    }
    void request(CoverFetchPriority priority = CoverFetchPriority::Visible)
    {
        coordinator->requestCatalogCover(QStringLiteral("e1"), priority);
        QTest::qWait(250);
    }
    // A cover already on disk from an earlier run.
    void cacheOnDisk(const QString& url)
    {
        okUrls << url;
        CoverImageCache warm(nullptr, &network);
        QSignalSpy ready(&warm, &CoverImageCache::ready);
        warm.ensure(url);
        QVERIFY(ready.wait(1000));
        network.requests.clear();
        okUrls.remove(url);
    }
    QString describeCover(const QString& url) const
    {
        if (url.isEmpty())
            return QStringLiteral("none");
        if (!url.startsWith(QStringLiteral("file:")))
            return QStringLiteral("remote");
        for (const QString& remote : {kFeed, kThumb, kHq, kHeader}) {
            if (cache && cache->localUrlFor(remote) == url)
                return shortName(QUrl(remote));
        }
        return QStringLiteral("other-file");
    }
    QString outcome()
    {
        QStringList requested;
        for (const auto& req : network.requests)
            requested << shortName(req.url());
        return QStringLiteral("fetched %1 | shows %2 | applied %3%4")
            .arg(requested.join(QLatin1Char(',')), describeCover(entry().coverUrl),
                 applied.join(QLatin1Char(',')), entry().metadataPending ? QStringLiteral(" | pending") : QString());
    }
};

using Scenario = std::function<void(Fixture&)>;

} // namespace

Q_DECLARE_METATYPE(Scenario)

class CoverCoordinatorTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setApplicationName(QStringLiteral("sprout-cover-coordinator-tests"));
    }
    void init()
    {
        QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)).removeRecursively();
    }

    void coverLadder_data()
    {
        QTest::addColumn<Scenario>("scenario");
        QTest::addColumn<QString>("expected");
        QTest::newRow("feed cover") << Scenario([](Fixture& f) {
            f.entry().remoteCoverUrl = kFeed;
            f.okUrls << kFeed;
            f.start();
            f.request();
        }) << "fetched feed | shows feed | applied feed";
        QTest::newRow("feed cover missing, no steam app") << Scenario([](Fixture& f) {
            f.entry().remoteCoverUrl = kFeed;
            f.start();
            f.request();
        }) << "fetched feed,search | shows none | applied none";
        QTest::newRow("feed cover, steam app") << Scenario([](Fixture& f) {
            f.entry().remoteCoverUrl = kFeed;
            f.entry().steamAppId = QStringLiteral("10");
            f.okUrls << kFeed << kThumb << kHq;
            f.start();
            f.request();
        }) << "fetched feed,thumb | shows thumb | applied feed,thumb";
        QTest::newRow("feed cover missing, steam thumb") << Scenario([](Fixture& f) {
            f.entry().remoteCoverUrl = kFeed;
            f.entry().steamAppId = QStringLiteral("10");
            f.okUrls << kThumb;
            f.start();
            f.request();
        }) << "fetched feed,thumb | shows thumb | applied thumb";
        QTest::newRow("only the landscape header exists") << Scenario([](Fixture& f) {
            f.entry().steamAppId = QStringLiteral("10");
            f.okUrls << kHeader;
            f.start();
            f.request();
        }) << "fetched thumb,hq,header | shows header | applied header";
        QTest::newRow("web cover url moves to the remote") << Scenario([](Fixture& f) {
            f.entry().coverUrl = kFeed;
            f.okUrls << kFeed;
            f.start();
            f.request();
        }) << "fetched feed | shows feed | applied feed";
        QTest::newRow("stale file cover is refetched") << Scenario([](Fixture& f) {
            f.entry().coverUrl = QStringLiteral("file:///no/such/cover.jpg");
            f.entry().remoteCoverUrl = kFeed;
            f.okUrls << kFeed;
            f.start();
            f.request();
        }) << "fetched feed | shows feed | applied feed";
        QTest::newRow("cover on disk from an earlier run") << Scenario([](Fixture& f) {
            f.cacheOnDisk(kFeed);
            f.entry().remoteCoverUrl = kFeed;
            f.start();
            f.request();
        }) << "fetched  | shows feed | applied feed";
        QTest::newRow("thumb on disk, visible fetches hq") << Scenario([](Fixture& f) {
            f.cacheOnDisk(kThumb);
            f.entry().steamAppId = QStringLiteral("10");
            f.okUrls << kHq;
            f.start();
            f.request();
        }) << "fetched hq | shows hq | applied thumb,hq";
        QTest::newRow("thumb on disk, warm still fetches hq") << Scenario([](Fixture& f) {
            f.cacheOnDisk(kThumb);
            f.entry().steamAppId = QStringLiteral("10");
            f.okUrls << kHq;
            f.start();
            f.request(CoverFetchPriority::Warm);
        }) << "fetched hq | shows hq | applied thumb,hq";
        QTest::newRow("shown file cover, visible fetches hq") << Scenario([](Fixture& f) {
            f.cacheOnDisk(kThumb);
            f.entry().steamAppId = QStringLiteral("10");
            f.okUrls << kHq;
            f.start();
            f.entry().coverUrl = f.cache->localUrlFor(kThumb);
            f.request();
        }) << "fetched hq | shows hq | applied hq";
        QTest::newRow("shown file cover, warm does nothing") << Scenario([](Fixture& f) {
            f.cacheOnDisk(kThumb);
            f.entry().steamAppId = QStringLiteral("10");
            f.okUrls << kHq;
            f.start();
            f.entry().coverUrl = f.cache->localUrlFor(kThumb);
            f.request(CoverFetchPriority::Warm);
        }) << "fetched  | shows thumb | applied ";
        QTest::newRow("asked twice while fetching") << Scenario([](Fixture& f) {
            f.entry().remoteCoverUrl = kFeed;
            f.okUrls << kFeed;
            f.start();
            f.coordinator->requestCatalogCover(QStringLiteral("e1"), CoverFetchPriority::Visible);
            f.request();
        }) << "fetched feed | shows feed | applied feed";
        QTest::newRow("failed card, warm request stays quiet") << Scenario([](Fixture& f) {
            f.entry().remoteCoverUrl = kFeed;
            f.start();
            f.request();
            f.network.requests.clear();
            f.okUrls << kFeed;
            f.request(CoverFetchPriority::Warm);
        }) << "fetched  | shows none | applied none";
        QTest::newRow("failed card, visible request retries") << Scenario([](Fixture& f) {
            f.entry().remoteCoverUrl = kFeed;
            f.start();
            f.request();
            f.network.requests.clear();
            f.cache->clearAllFailed();
            f.okUrls << kFeed;
            f.request();
        }) << "fetched feed | shows feed | applied none,feed";
        QTest::newRow("unknown entry") << Scenario([](Fixture& f) {
            f.okUrls << kFeed;
            f.start();
            f.coordinator->requestCatalogCover(QStringLiteral("nope"));
            QTest::qWait(100);
        }) << "fetched  | shows none | applied ";
    }

    void coverLadder()
    {
        QFETCH(Scenario, scenario);
        QFETCH(QString, expected);
        Fixture f;
        scenario(f);
        const QString actual = f.outcome();
        QCOMPARE(actual, expected);
    }
};

QTEST_MAIN(CoverCoordinatorTests)
#include "cover_coordinator_tests.moc"
