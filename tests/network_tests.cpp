#include <QtTest>

#include <algorithm>
#include <QLocale>
#include <QScopeGuard>

#include "catalog_parser.h"
#include "catalog_identity.h"
#include "catalog_merge.h"
#include "catalog_filter_service.h"
#include "catalog_genre_normalize.h"
#include "library_store.h"
#include "library_snapshot.h"
#include "achievement_service.h"
#include "game_metadata_service.h"
#include "library_view_model.h"
#include "torbox_cache_service.h"
#include "hydra_catalog_client.h"
#include "job_store.h"
#include "job_orchestrator.h"
#include "http_download_session.h"
#include "torrent_session.h"
#include "transport_stubs.h"
#include "proton_manager.h"
#include "settings_store.h"
#include "torbox_download_session.h"

#include <QFile>
#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrlQuery>

using namespace arachnel::core;

namespace {
const QString hash(40, QLatin1Char('a'));
const QString magnet = QStringLiteral("magnet:?xt=urn:btih:") + hash;

struct Response {
    QByteArray body;
    int status = 200;
    QByteArray range;
    bool split = false;
    int chunks = 0;
};

Response json(const QJsonValue& data)
{
    return {QJsonDocument(QJsonObject{{QStringLiteral("success"), true}, {QStringLiteral("data"), data}}).toJson()};
}

class FakeReply : public QNetworkReply
{
public:
    FakeReply(const QNetworkRequest& req, Response response, QObject* parent)
        : QNetworkReply(parent), m_response(std::move(response))
    {
        setRequest(req);
        setUrl(req.url());
        setAttribute(QNetworkRequest::HttpStatusCodeAttribute, m_response.status);
        if (!m_response.range.isEmpty())
            setRawHeader("Content-Range", m_response.range);
        open(QIODevice::ReadOnly | QIODevice::Unbuffered);
        QTimer::singleShot(0, this, [this]() {
            if (m_aborted)
                return;
            emit metaDataChanged();
            if (m_response.chunks > 0) {
                deliverChunk(0);
                return;
            }
            const int first = m_response.split ? m_response.body.size() / 2 : m_response.body.size();
            m_available = m_response.body.left(first);
            emit readyRead();
            QTimer::singleShot(20, this, [this, first]() {
                if (m_aborted)
                    return;
                m_available += m_response.body.mid(first);
                emit readyRead();
                setFinished(true);
                emit finished();
            });
        });
    }
    void abort() override
    {
        m_aborted = true;
        setError(OperationCanceledError, QStringLiteral("cancelled"));
        setFinished(true);
        emit finished();
    }
    qint64 bytesAvailable() const override { return m_available.size() + QNetworkReply::bytesAvailable(); }
    bool isSequential() const override { return true; }
protected:
    qint64 readData(char* data, qint64 size) override
    {
        const auto count = qMin<qint64>(size, m_available.size());
        if (count == 0)
            return isFinished() ? -1 : 0;
        memcpy(data, m_available.constData(), count);
        m_available.remove(0, count);
        return count;
    }
private:
    // One read per chunk, each on its own turn of the event loop, like a fast transfer.
    void deliverChunk(int index)
    {
        if (m_aborted)
            return;
        const qsizetype size = m_response.body.size() / m_response.chunks;
        const bool last = index == m_response.chunks - 1;
        m_available += last ? m_response.body.mid(index * size) : m_response.body.mid(index * size, size);
        emit readyRead();
        if (last) {
            setFinished(true);
            emit finished();
            return;
        }
        QTimer::singleShot(0, this, [this, index]() { deliverChunk(index + 1); });
    }

    Response m_response;
    QByteArray m_available;
    bool m_aborted = false;
};

class FakeNetwork : public QNetworkAccessManager
{
public:
    std::function<Response(const QNetworkRequest&, const QByteArray&)> handler;
    QList<QNetworkRequest> requests;
protected:
    QNetworkReply* createRequest(Operation, const QNetworkRequest& req, QIODevice* body) override
    {
        requests.append(req);
        return new FakeReply(req, handler(req, body ? body->readAll() : QByteArray()), this);
    }
};

void torboxFixture(FakeNetwork& network, const QByteArray& content, const QString& name,
                   bool ignoreRange = false, bool badRange = false, bool split = false)
{
    network.handler = [=](const QNetworkRequest& req, const QByteArray&) -> Response {
        const QString path = req.url().path();
        if (path.endsWith(QStringLiteral("createtorrent")))
            return json(QJsonObject{{QStringLiteral("torrent_id"), 7}});
        if (path.endsWith(QStringLiteral("mylist")))
            return json(QJsonObject{{QStringLiteral("id"), 7}, {QStringLiteral("download_finished"), true},
                {QStringLiteral("download_present"), true},
                {QStringLiteral("files"), QJsonArray{QJsonObject{{QStringLiteral("id"), 0},
                    {QStringLiteral("name"), name}, {QStringLiteral("size"), content.size()}}}}});
        if (path.endsWith(QStringLiteral("requestdl")))
            return json(QStringLiteral("https://cdn.example/file"));
        const auto range = req.rawHeader("Range");
        if (!range.isEmpty() && !ignoreRange) {
            const auto offset = range.mid(6).split('-').first().toLongLong();
            return {content.mid(offset), 206,
                    "bytes " + QByteArray::number(badRange ? offset + 1 : offset) + '-'
                        + QByteArray::number(content.size() - 1) + '/' + QByteArray::number(content.size()), split};
        }
        return {content, 200, {}, split};
    };
}

QString outputPath(const QTemporaryDir& dir, const QString& name)
{
    return dir.path() + QStringLiteral("/torbox-") + hash + QLatin1Char('/') + name;
}
}

class NetworkTests : public QObject
{
    Q_OBJECT
private slots:
    void sharedLibrarySnapshot()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        LibraryGame local;
        local.id = "local-id";
        local.steamAppId = "123";
        local.title = "Shared title";
        local.sourceId = "steamidra";
        local.version = "200";
        local.installPath = dir.path();
        auto peer = local;
        peer.id = "different-provider-id";
        peer.version = "199";
        auto missing = peer;
        missing.steamAppId = "456";
        missing.installPath = dir.filePath("missing");
        const auto url = QUrl::fromLocalFile(dir.filePath("list.sprout-library"));
        QVERIFY(writeLibrarySnapshot(url, {peer, missing}));
        QFile file(url.toLocalFile());
        QVERIFY(file.open(QIODevice::ReadOnly));
        const auto object = QJsonDocument::fromJson(file.readAll()).object();
        file.close();
        QCOMPARE(object.value("games").toObject().keys(), QStringList{"123"});
        QCOMPARE(object.value("games").toObject().value("123").toObject().value("build").toString(), peer.version);
        auto matches = readSharedLibrary(url, {local, local}).value("games").toList();
        QCOMPARE(matches.size(), 1);
        QCOMPARE(matches.first().toMap().value("peerGameId").toString(), peer.id);
        QVERIFY(matches.first().toMap().value("detail").toString().contains("199"));
        local.sourceId = "other";
        matches = readSharedLibrary(url, {local}).value("games").toList();
        QVERIFY(matches.first().toMap().value("detail").toString().isEmpty());
        QVERIFY(!readSharedLibrary(url, {}).contains("error"));
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        file.write("{}");
        file.close();
        QVERIFY(readSharedLibrary(url, {local}).contains("error"));
    }

    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setApplicationName(QStringLiteral("SproutNetworkTests"));
        QCoreApplication::setOrganizationName(QStringLiteral("SproutTests"));
    }
    void catalogReleaseTitlesGroupTogether()
    {
        const QString expected = catalogTitleKey(QStringLiteral("How to Fish"));
        for (const auto& title : {QStringLiteral("How to Fish - V 1.0.8 / Build 24902533"),
                                 QStringLiteral("How to Fish [P] {RUS + ENG + 14]"),
                                 QStringLiteral("How to Fish Free Download [v1.0.9/Build-24911270]")})
            QCOMPARE(catalogTitleKey(title), expected);
        QVERIFY(catalogTitleKey(QStringLiteral("Game 2")) != catalogTitleKey(QStringLiteral("Game")));
        QVERIFY(catalogTitleKey(QStringLiteral("Game Remastered")) != catalogTitleKey(QStringLiteral("Game")));
        QCOMPARE(catalogTitleKey(QStringLiteral("V Rising")), QStringLiteral("vrising"));

        CatalogEntry original;
        original.title = QStringLiteral("How to Fish");
        original.steamAppId = QStringLiteral("1234");
        CatalogEntry release;
        release.title = QStringLiteral("How to Fish - V 1.0.8 / Build 24902533");
        QCOMPARE(catalogOfferGroupKey(release, catalogSteamTitleKeys({original})), QStringLiteral("steam:1234"));
        auto conflicting = original;
        conflicting.steamAppId = QStringLiteral("5678");
        const auto keys = catalogSteamTitleKeys({original, conflicting});
        QCOMPARE(catalogOfferGroupKey(release, keys), QStringLiteral("title:howtofish"));
        QCOMPARE(catalogOfferGroupKey(original, keys), QStringLiteral("steam:1234"));
        QCOMPARE(catalogOfferGroupKey(conflicting, keys), QStringLiteral("steam:5678"));
    }
    void catalogMergeMatchesCopyingMerge()
    {
        // The merge used to copy every row into per-group vectors; it now groups borrowed
        // rows. This is the old algorithm, kept as the reference the new one must match.
        const auto legacyMerge = [](const QHash<QString, QVector<CatalogEntry>>& bySource,
                                    const QStringList& active, const QSet<QString>& enabled) {
            CatalogMergeResult out;
            QHash<QString, QVector<CatalogEntry>> groups;
            QStringList groupOrder;
            QVector<CatalogEntry> steamEntries;
            for (const QString& sourceId : active) {
                if (!enabled.contains(sourceId) || !bySource.contains(sourceId))
                    continue;
                for (const CatalogEntry& entry : bySource.value(sourceId)) {
                    if (!entry.steamAppId.trimmed().isEmpty())
                        steamEntries.append(entry);
                }
            }
            const auto titleToSteamKey = catalogSteamTitleKeys(steamEntries);
            for (const QString& sourceId : active) {
                if (!enabled.contains(sourceId) || !bySource.contains(sourceId))
                    continue;
                for (const CatalogEntry& entry : bySource.value(sourceId)) {
                    CatalogEntry copy = entry;
                    copy.id = repairCatalogEntryId(copy.id);
                    const QString key = catalogOfferGroupKey(copy, titleToSteamKey);
                    if (!groups.contains(key))
                        groupOrder.append(key);
                    groups[key].append(std::move(copy));
                }
            }
            for (const QString& key : groupOrder) {
                QVector<CatalogEntry> offers = groups.take(key);
                QVector<CatalogEntry> unique;
                QHash<QString, int> sourceIndices;
                for (CatalogEntry& offer : offers) {
                    const auto existing = sourceIndices.constFind(offer.sourceId);
                    if (existing != sourceIndices.cend()) {
                        if (offer.uploadDate > unique.at(existing.value()).uploadDate)
                            unique[existing.value()] = std::move(offer);
                        continue;
                    }
                    sourceIndices.insert(offer.sourceId, unique.size());
                    unique.append(std::move(offer));
                }
                offers = std::move(unique);
                int bestIdx = 0;
                int bestScore = catalogShowcaseScore(offers.first());
                for (int i = 1; i < offers.size(); ++i) {
                    const int score = catalogShowcaseScore(offers.at(i));
                    if (score > bestScore) {
                        bestScore = score;
                        bestIdx = i;
                    }
                }
                CatalogEntry showcase = offers.at(bestIdx);
                const QString showcaseTitleKey = catalogTitleKey(showcase.title);
                for (const CatalogEntry& offer : offers) {
                    if (catalogTitleKey(offer.title) != showcaseTitleKey)
                        continue;
                    if (showcase.remoteCoverUrl.isEmpty() && !offer.remoteCoverUrl.isEmpty())
                        showcase.remoteCoverUrl = offer.remoteCoverUrl;
                    if (showcase.coverUrl.isEmpty() && !offer.coverUrl.isEmpty())
                        showcase.coverUrl = offer.coverUrl;
                    if (showcase.steamAppId.isEmpty() && !offer.steamAppId.isEmpty())
                        showcase.steamAppId = offer.steamAppId;
                }
                out.entryIdToOfferGroup.insert(showcase.id, key);
                for (const CatalogEntry& offer : offers)
                    out.entryIdToOfferGroup.insert(offer.id, key);
                if (offers.size() > 1)
                    out.installOffers.insert(key, std::move(offers));
                out.merged.append(std::move(showcase));
            }
            return out;
        };

        const auto row = [](const char* source, const char* id, const char* title, const char* appId,
                            const char* uploaded, const char* cover = "", const char* remote = "") {
            CatalogEntry e;
            e.sourceId = QString::fromLatin1(source);
            e.id = QString::fromLatin1(id);
            e.title = QString::fromUtf8(title);
            e.steamAppId = QString::fromLatin1(appId);
            e.uploadDate = QString::fromLatin1(uploaded);
            e.coverUrl = QString::fromLatin1(cover);
            e.remoteCoverUrl = QString::fromLatin1(remote);
            return e;
        };
        QHash<QString, QVector<CatalogEntry>> bySource;
        bySource.insert(QStringLiteral("steamidra"), {
            row("steamidra", "steam-1621690", "Core Keeper", "1621690", "2026-01-02", "c1"),
            row("steamidra", "steam-1621690-old", "Core Keeper", "1621690", "2025-01-01"),
            row("steamidra", "count:steam-42", "Repaired Id", "42", "2026-03-01"),
            row("steamidra", "steam-7", "How to Fish", "1234", "2026-02-02", "", "r7"),
            row("steamidra", "steam-8", "Lonely Game", "", "2026-02-03"),
            row("steamidra", "steam-9", "", "", "2026-02-04"),
        });
        bySource.insert(QStringLiteral("freetp"), {
            row("freetp", "freetp-core", "Core Keeper (Build 25625027)", "", "2026-04-01", "", "fr1"),
            row("freetp", "freetp-core-new", "Core Keeper [v10.2.1]", "", "2026-05-01"),
            row("freetp", "freetp-fish", "How to Fish - V 1.0.8 / Build 24902533", "", "2026-01-01", "fc"),
            row("freetp", "freetp-lonely", "Lonely Game", "", "2026-01-05", "lc"),
            row("freetp", "freetp-only", "Only Here", "", "2026-01-06"),
            row("freetp", "freetp-empty", "", "", "2026-01-07"),
        });
        bySource.insert(QStringLiteral("disabled"), {row("disabled", "x", "Core Keeper", "1621690", "2027-01-01")});
        const QStringList active{QStringLiteral("steamidra"), QStringLiteral("freetp"), QStringLiteral("disabled")};
        const QSet<QString> enabled{QStringLiteral("steamidra"), QStringLiteral("freetp")};

        const CatalogMergeResult expected = legacyMerge(bySource, active, enabled);
        const CatalogMergeResult actual = mergeCatalogSources(bySource, active, enabled);

        const auto describe = [](const CatalogEntry& e) {
            return QStringList{e.id, e.sourceId, e.title, e.steamAppId, e.uploadDate, e.coverUrl,
                               e.remoteCoverUrl}.join(QLatin1Char('|'));
        };
        const auto describeAll = [&](const QVector<CatalogEntry>& rows) {
            QStringList out;
            for (const CatalogEntry& e : rows)
                out.append(describe(e));
            return out;
        };
        QVERIFY(expected.merged.size() > 4);
        QVERIFY(!expected.installOffers.isEmpty());
        QCOMPARE(describeAll(actual.merged), describeAll(expected.merged));
        QCOMPARE(actual.entryIdToOfferGroup, expected.entryIdToOfferGroup);
        QCOMPARE(QSet<QString>(actual.installOffers.keyBegin(), actual.installOffers.keyEnd()),
                 QSet<QString>(expected.installOffers.keyBegin(), expected.installOffers.keyEnd()));
        for (auto it = expected.installOffers.cbegin(); it != expected.installOffers.cend(); ++it)
            QCOMPARE(describeAll(actual.installOffers.value(it.key())), describeAll(it.value()));
    }
    void catalogGroupsAdditionalReleaseFormats()
    {
        CatalogEntry original;
        original.title = QStringLiteral("Core Keeper");
        original.steamAppId = QStringLiteral("1621690");
        const auto keys = catalogSteamTitleKeys({original});
        const QStringList releases{
            QStringLiteral("Core Keeper (Build 25625027)"),
            QStringLiteral("Core Keeper [v10.2.1]"),
            QStringLiteral("Core Keeper- Free Download (GOG)"),
            QStringLiteral("Core Keeper- Free Download (P2P)"),
            QStringLiteral("Core Keeper .a156 Free Download (v1.1.0.2)"),
            QStringLiteral("Core Keeper d6 Free Download (v1.1.0.1.46)"),
            QStringLiteral("Core Keeper Blossom Event Free Download"),
            QStringLiteral("Core Keeper Deluxe Edition Free Download (v4.2.1)"),
            QStringLiteral("Core Keeper 1.0 Free Download [v1.2.1.5/Build-23543556+Online]"),
            QStringLiteral("Core Keeper [v 1.1.2.10] (2024) PC | RePack от Pioneer"),
            QStringLiteral("Core Keeper [L] [RUS + ENG +11] (2024, Arcade) (1.3.0.4) [GOG]"),
            QStringLiteral("Core Keeper [P] [RUS + ENG + 11] (2024, Arcade, RPG) (1.1.0.2) [Portable]")};
        for (const auto& title : releases) {
            CatalogEntry release; release.title = title;
            QCOMPARE(catalogOfferGroupKey(release, keys), QStringLiteral("steam:1621690"));
        }
        for (const auto& suffix : {"2", "Demo", "Playtest", "Dedicated Server", "Remastered", "Definitive Edition"}) {
            CatalogEntry distinct; distinct.title = original.title + QLatin1Char(' ') + QLatin1String(suffix) + QStringLiteral(" Free Download");
            QVERIFY(catalogOfferGroupKey(distinct, keys) != QStringLiteral("steam:1621690"));
        }
        CatalogEntry edition; edition.title = QStringLiteral("Core Keeper Deluxe Edition");
        edition.steamAppId = QStringLiteral("999");
        CatalogEntry release; release.title = QStringLiteral("Core Keeper Deluxe Edition Free Download");
        QCOMPARE(catalogOfferGroupKey(release, catalogSteamTitleKeys({original, edition})), QStringLiteral("steam:999"));
        release.itemKind = CatalogItemKind::Dlc;
        QVERIFY(catalogOfferGroupKey(release, keys) != QStringLiteral("steam:1621690"));
        release.itemKind = CatalogItemKind::Game;
        auto conflicting = original; conflicting.steamAppId = QStringLiteral("456");
        QVERIFY(catalogOfferGroupKey(release, catalogSteamTitleKeys({original, conflicting})) != QStringLiteral("steam:1621690"));
        CatalogEntry shorter; shorter.title = QStringLiteral("Core"); shorter.steamAppId = QStringLiteral("789");
        release.title = QStringLiteral("Core Keeper Blossom Event Free Download");
        QVERIFY(catalogOfferGroupKey(release, catalogSteamTitleKeys({shorter})) != QStringLiteral("steam:789"));
        release.steamAppId = QStringLiteral("456");
        QCOMPARE(catalogOfferGroupKey(release, keys), QStringLiteral("steam:456"));
    }
    void newestKeepsPreparedDayAndUsesTitleIndependentTies()
    {
        CatalogEntry a;
        a.id = QStringLiteral("offer-781");
        a.title = QStringLiteral("100 Cats");
        a.uploadDate = QStringLiteral("2026-05-01");
        a.genres = QStringLiteral("Action, Multiplayer");
        prepareCatalogEntry(a);
        const auto day = a.uploadDay;
        const auto modes = a.playModeMask;
        prepareCatalogEntry(a);
        QVERIFY(day > 0 && modes != 0);
        QCOMPARE(a.uploadDay, day);
        QCOMPARE(a.playModeMask, modes);
        QCOMPARE(a.genreBits, curatedGenreBit(QStringLiteral("Action")));

        CatalogEntry b = a;
        b.id = QStringLiteral("offer-015");
        b.titleLower = QStringLiteral("zebra");
        const auto newest = CatalogModel::SortNewest;
        QVERIFY(catalogEntryLess(a, b, CatalogModel::SortTitleAsc));
        const bool first = catalogEntryLess(a, b, newest);
        std::swap(a.titleLower, b.titleLower);
        QCOMPARE(catalogEntryLess(a, b, newest), first);
        QCOMPARE(catalogEntryLess(b, a, newest), !first);
        b.recommendationsTotal = 200;
        QVERIFY(catalogEntryLess(b, a, newest));
        b.uploadDay = 0;
        QVERIFY(catalogEntryLess(a, b, newest));
        QVector<CatalogEntry> rows{a, b};
        CatalogModel model;
        model.bindSource(&rows);
        model.setVisibleIndices({0, 1});
        QCOMPARE(model.scrubStops().size(), 2);

        b.uploadDay = day + 1;
        a.sourceId = b.sourceId = QStringLiteral("source");
        const auto merged = mergeCatalogSources({{a.sourceId, {a, b}}}, {a.sourceId}, {a.sourceId});
        QCOMPARE(merged.merged.size(), 1);
        QCOMPARE(merged.merged.first().id, b.id);
    }

    void genreCountsFollowMergedScopeNotSearchOrRefinements()
    {
        CatalogEntry game;
        game.id = game.title = QStringLiteral("game");
        game.sourceId = QStringLiteral("first");
        game.genres = QStringLiteral("Action, RPG, Free to Play, Early Access");
        prepareCatalogEntry(game);
        CatalogEntry otherOffer = game;
        otherOffer.sourceId = QStringLiteral("second");
        CatalogEntry untagged;
        untagged.id = untagged.title = QStringLiteral("untagged");
        untagged.sourceId = otherOffer.sourceId;
        auto cache = mergeCatalogSources({{game.sourceId, {game}}, {otherOffer.sourceId, {otherOffer, untagged}}},
                                         {game.sourceId, otherOffer.sourceId},
                                         {game.sourceId, otherOffer.sourceId}).merged;
        CatalogModel model;
        CatalogFilterService filters(&model);
        filters.setCache(&cache);
        QCOMPARE(browseGenreKey(QStringLiteral("JRPG")), QStringLiteral("RPG"));
        QCOMPARE(browseGenreKey(QStringLiteral("FPS")), QStringLiteral("Shooter"));
        QVERIFY(browseGenreKey(QStringLiteral("Free to Play")).isEmpty());
        QVERIFY(browseGenreKey(QStringLiteral("Platformer")).isEmpty());
        QCOMPARE(browseGenreKey(QStringLiteral("Puzzle")), QStringLiteral("Puzzle"));
        QCOMPARE(browseGenreKey(QStringLiteral("Open World")), QStringLiteral("Open World"));
        QCOMPARE(browseGenreKey(QStringLiteral("стелс")), QStringLiteral("Stealth"));
        for (const auto& alias : {"music", "rhythm game", "ритм", "музыкальные"})
            QCOMPARE(browseGenreKey(QString::fromUtf8(alias)), QStringLiteral("Rhythm"));
        QCOMPARE(curatedGenreBitIndex(QStringLiteral("Platformer")), 12);
        QCOMPARE(curatedGenreBitIndex(QStringLiteral("Stealth")), 23);
        QCOMPARE(curatedGenreBitIndex(QStringLiteral("Rhythm")), 24);
        QVERIFY(!genreLabelsFromBits(game.genreBits).contains(QStringLiteral("Free to Play")));
        filters.setFilters(-1, 2, 0, false, QStringLiteral("Early Access"));
        QVERIFY(filters.genreFilter().isEmpty());
        QCOMPARE(filters.sizeFilter(), 2);
        filters.applyFilter(QStringLiteral("nonexistent"));
        QTRY_COMPARE(filters.genreCounts().value(QString()).toInt(), 2);
        QCOMPARE(model.count(), 0);
        const QString action = QStringLiteral("Action");
        QCOMPARE(filters.availableGenres(), QStringList({action, QStringLiteral("RPG")}));
        QCOMPARE(filters.genreCounts().value(action).toInt(), 1);
        // Enrich the untagged row without rerunning the search or changing its scroll order.
        const auto untaggedRow = std::find_if(cache.begin(), cache.end(), [&](const auto& entry) {
            return entry.id == untagged.id;
        });
        QVERIFY(untaggedRow != cache.end());
        untaggedRow->genreBits = curatedGenreBit(action);
        filters.syncFilterRow(int(untaggedRow - cache.begin()));
        QCOMPARE(filters.genreCounts().value(action).toInt(), 2);
        QCOMPARE(model.count(), 0);
        filters.setSourceHidden(otherOffer.sourceId, true);
        QTRY_COMPARE(filters.genreCounts().value(QString()).toInt(), 1);
        QCOMPARE(filters.genreCounts().value(action).toInt(), 1);
        QThreadPool::globalInstance()->waitForDone();
    }
    void catalogSearchUsesSortOnlyForTiedScores()
    {
        QVector<CatalogEntry> cache;
        for (const auto* title : {"Cats Forever", "Cats", "Cats"}) {
            CatalogEntry row;
            row.id = QString::number(cache.size());
            row.title = QString::fromLatin1(title);
            row.uploadDay = 3000 - cache.size();
            prepareCatalogEntry(row);
            cache.append(row);
        }
        CatalogModel model;
        CatalogFilterService filters(&model);
        filters.setCache(&cache);
        filters.applyFilter(QStringLiteral("cats"));
        QTRY_COMPARE(model.count(), 3);
        QCOMPARE(model.data(model.index(0), CatalogModel::EntryIdRole).toString(), QStringLiteral("1"));
        QCOMPARE(model.data(model.index(1), CatalogModel::EntryIdRole).toString(), QStringLiteral("2"));
        QCOMPARE(model.data(model.index(2), CatalogModel::EntryIdRole).toString(), QStringLiteral("0"));
    }

    void catalogSearchKeepsLatestQueryDuringReload()
    {
        QVector<CatalogEntry> cache;
        for (int i = 0; i < 5000; ++i) {
            CatalogEntry entry;
            entry.id = QString::number(i);
            entry.title = i % 2 ? QStringLiteral("How to Fish") : QStringLiteral("V Rising");
            entry.sourceId = QStringLiteral("source");
            prepareCatalogEntry(entry);
            cache.append(entry);
        }
        QReadWriteLock lock;
        CatalogModel model;
        CatalogFilterService filters(&model);
        filters.setCache(&cache);
        filters.setCacheLock(&lock);
        filters.rebuildFilterTable();
        filters.applyFilter(QStringLiteral("fish"));
        filters.applyFilter(QStringLiteral("rising"));
        QTRY_COMPARE(model.count(), 2500);
        QCOMPARE(model.data(model.index(0), CatalogModel::TitleRole).toString(), QStringLiteral("V Rising"));
        {
            QWriteLocker locker(&lock);
            for (auto& entry : cache) {
                entry.title = QStringLiteral("Other game");
                prepareCatalogEntry(entry);
            }
        }
        filters.rebuildFilterTable();
        filters.applyFilter(filters.activeQuery());
        QTRY_COMPARE(model.count(), 0);
        filters.applyFilter(QStringLiteral("other"));
        QTRY_COMPARE(model.count(), 5000);
        QThreadPool::globalInstance()->waitForDone();
    }
    void catalogFilterBrowseSearchAndSourceMask()
    {
        QVector<CatalogEntry> cache;
        for (const auto* title : {"Orchid", "Orchid Garden", "Unrelated"}) {
            CatalogEntry entry;
            entry.id = QString::number(cache.size());
            entry.title = QString::fromLatin1(title);
            entry.sourceId = cache.isEmpty() ? QStringLiteral("first") : QStringLiteral("second");
            entry.uploadDay = 100 - cache.size();
            prepareCatalogEntry(entry);
            cache.append(entry);
        }
        QReadWriteLock lock;
        CatalogModel model;
        CatalogFilterService filters(&model);
        filters.setCache(&cache);
        filters.setCacheLock(&lock);
        filters.applyFilter({});
        QTRY_COMPARE(model.count(), 3);
        QCOMPARE(model.data(model.index(0), CatalogModel::EntryIdRole).toString(), QStringLiteral("0"));

        filters.setHiddenSourceIds({QStringLiteral("unknown")});
        filters.applyFilter(QStringLiteral("orchi"));
        QTRY_COMPARE(model.count(), 2);
        QCOMPARE(filters.genreCounts().value(QString()).toInt(), 3);

        filters.setSizeFilter(4);
        filters.applyFilter({});
        QTRY_COMPARE(model.count(), 0); // No entry has a known size, so none fits a size range.
        filters.setHiddenSourceIds({QStringLiteral("first"), QStringLiteral("second")});
        QTRY_COMPARE(filters.genreCounts().value(QString()).toInt(), 0);
        QCOMPARE(model.count(), 0);

        filters.clearFilters();
        QTRY_COMPARE(model.count(), 3);
        filters.setRecencyFilter(1);
        QTRY_COMPARE(model.count(), 0);
        QCOMPARE(filters.genreCounts().value(QString()).toInt(), 3);
        QThreadPool::globalInstance()->waitForDone();
    }

    void hydraDownloadRowsRetainSteamIdentity()
    {
        const auto entries = parseCatalogFeed(R"({"downloads":[{"title":"Example","steamAppId":123,"uris":[]}]})", QStringLiteral("source"));
        QCOMPARE(entries.size(), 1);
        QCOMPARE(entries.first().steamAppId, QStringLiteral("123"));
    }
    void playtimeCheckpointsSurviveRestart()
    {
        LibraryStore store;
        LibraryGame game;
        game.id = QStringLiteral("playtime-game");
        game.playtimeMs = 60000;
        store.setGames({game});
        store.recordPlaytime(game.id, 30000, 30000, false);
        store.recordPlaytime(game.id, 30000, 60000, false);
        store.recordPlaytime(game.id, 10000, 70000, true);
        LibraryStore restored;
        restored.load();
        QCOMPARE(restored.gameById(game.id)->playtimeMs, 130000);
        QCOMPARE(restored.gameById(game.id)->lastSessionMs, 70000);
        restored.recordPlaytime(game.id, 30000, 30000, false);
        restored.recordPlaytime(game.id, -30000, 0, true);
        QCOMPARE(restored.gameById(game.id)->playtimeMs, 130000);
        QCOMPARE(restored.gameById(game.id)->lastSessionMs, 70000);
        restored.removeGame(game.id);
    }
    void failedLibraryCommitRemainsDirty()
    {
        // Isolate the failure from other tests' stores.
        const auto oldName = QCoreApplication::applicationName();
        QCoreApplication::setApplicationName(QStringLiteral("SproutLibrarySaveRetryTests"));
        auto restore = qScopeGuard([&] { QCoreApplication::setApplicationName(oldName); });
        const QString path = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
                             + QStringLiteral("/library.json");
        if (QFileInfo(path).isFile()) QVERIFY(QFile::remove(path));
        QVERIFY(QDir().mkpath(path)); // an existing directory cannot be replaced by a file
        LibraryStore store;
        QSignalSpy failure(&store, &LibraryStore::saveFailed);
        LibraryGame game;
        game.id = QStringLiteral("offline-game");
        game.playtimeMs = 12345;
        game.installPath = QStringLiteral("/unmounted-library/game");
        store.setGames({game});
        store.flush();
        QCOMPARE(failure.size(), 1);
        QVERIFY(QDir().rmdir(path));
        store.flush(); // no intervening mutation
        LibraryStore restored;
        restored.load();
        QVERIFY(restored.gameById(game.id));
        QCOMPARE(restored.gameById(game.id)->playtimeMs, game.playtimeMs);
        QCOMPARE(restored.gameById(game.id)->installPath, game.installPath);
        QVERIFY(QFile::remove(path));
    }
    void achievementFilesAndProtonPaths()
    {
        QTemporaryDir dir;
        AchievementLocations locations;
        locations.prefixPath = dir.path() + QStringLiteral("/pfx");
        const QString roaming = locations.prefixPath + QStringLiteral("/drive_c/users/steamuser/AppData/Roaming");
        QVERIFY(QDir().mkpath(roaming));
        const auto paths = achievementFileCandidates(QStringLiteral("123"), locations);
        const QString goldberg = roaming + QStringLiteral("/GSE Saves/123/achievements.json");
        QVERIFY(paths.contains(goldberg));
        QVERIFY(achievementFileCandidates(QStringLiteral("../123"), locations).isEmpty());
        QVERIFY(QDir().mkpath(QFileInfo(goldberg).absolutePath()));
        QFile file(goldberg);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(R"({"FIRST":{"earned":true,"earned_time":1700000000},"LOCKED":{"earned":false}})");
        file.close();
        bool valid = false;
        auto unlocks = readAchievementUnlocks(goldberg, &valid);
        QVERIFY(valid);
        QCOMPARE(unlocks.size(), 1);
        QCOMPARE(unlocks.value(QStringLiteral("FIRST")), 1700000000000LL);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        file.write(R"([{"name":"FIRST","earned":true,"earned_time":1700000000}])");
        file.close();
        QCOMPARE(readAchievementUnlocks(goldberg, &valid).size(), 1);
        const QString ini = dir.path() + QStringLiteral("/Achievements.ini");
        QFile iniFile(ini);
        QVERIFY(iniFile.open(QIODevice::WriteOnly));
        iniFile.write("\xEF\xBB\xBF[FIRST]\r\nAchieved=true\r\nTimeUnlocked=1700000000\r\n[SECOND]\nAchieved=1\nUnlockTime=1700000001\n[LOCKED]\nAchieved=false\n");
        iniFile.close();
        unlocks = readAchievementUnlocks(ini, &valid);
        QVERIFY(valid);
        QCOMPARE(unlocks.size(), 2);
        QCOMPARE(unlocks.value(QStringLiteral("FIRST")), 1700000000000LL);
        QCOMPARE(unlocks.value(QStringLiteral("SECOND")), 1700000001000LL);
    }
    void achievementGameLocalGoldbergSave_data()
    {
        QTest::addColumn<QByteArray>("save");
        QTest::newRow("object") << QByteArray(R"({"FirstUnlock":{"earned":true,"earned_time":1700000000}})");
        QTest::newRow("array") << QByteArray(R"([{"name":"FirstUnlock","earned":true,"earned_time":1700000000}])");
    }
    void achievementGameLocalGoldbergSave()
    {
        QFETCH(QByteArray, save);
        QTemporaryDir dir;
        FakeNetwork network;
        network.handler = [](const auto&, const auto&) {
            const QJsonObject achievement{{"name", "FirstUnlock"}, {"displayName", "First step"}, {"hidden", true},
                {"icon", "https://icons.example/color"}, {"icongray", "https://icons.example/gray"}};
            return Response{QJsonDocument(QJsonArray{achievement}).toJson()};
        };
        AchievementLocations locations;
        locations.installPath = dir.path() + QStringLiteral("/game");
        auto write = [&](const QString& relativePath) {
            const QString path = locations.installPath + relativePath;
            QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write(save), save.size());
        };
        write(QStringLiteral("/steam_settings/999/achievements.json"));
        write(QStringLiteral("/steam_settings/achievements.json"));
        AchievementService service(nullptr, &network, dir.path() + QStringLiteral("/cache"));
        QSignalSpy notifications(&service, &AchievementService::unlocked);
        service.refresh(QStringLiteral("game"), QStringLiteral("123"), QStringLiteral("en"), locations);
        QTRY_VERIFY(!service.info(QStringLiteral("game")).value(QStringLiteral("loading")).toBool());
        QCOMPARE(service.info(QStringLiteral("game")).value(QStringLiteral("unlocked")).toInt(), 0);
        QVERIFY(!service.info(QStringLiteral("game")).value(QStringLiteral("localFileFound")).toBool());
        const auto locked = service.info(QStringLiteral("game")).value(QStringLiteral("rows")).toList().first().toMap();
        QCOMPARE(locked.value(QStringLiteral("icon")).toString(), QStringLiteral("https://icons.example/color"));
        QCOMPARE(locked.value(QStringLiteral("hidden")), QVariant(true));
        write(QStringLiteral("/steam_settings/123/achievements.json"));
        service.refresh(QStringLiteral("game"), QStringLiteral("123"), QStringLiteral("en"), locations, false, true);
        const auto info = service.info(QStringLiteral("game"));
        QVERIFY(info.value(QStringLiteral("localFileFound")).toBool());
        QCOMPARE(info.value(QStringLiteral("unlocked")).toInt(), 1);
        const auto unlocked = info.value(QStringLiteral("rows")).toList().first().toMap();
        QCOMPARE(unlocked.value(QStringLiteral("hidden")), QVariant(false));
        QCOMPARE(unlocked.value(QStringLiteral("unlockedAt")).toLongLong(), 1700000000000LL);
        QCOMPARE(notifications.count(), 1);
        QCOMPARE(notifications.first().last().toString(), QStringLiteral("First step"));
        QCOMPARE(network.requests.size(), 1);
    }
    void achievementNamesIgnoreCaseAcrossSavesAndNotifications()
    {
        QTemporaryDir dir;
        FakeNetwork network;
        network.handler = [](const auto&, const auto&) {
            return Response{"[{\"name\":\"FirstUnlock\",\"displayName\":\"First step\",\"hidden\":true,"
                "\"description\":\"Revealed\",\"icon\":\"https://icons.example/unlocked\","
                "\"icongray\":\"https://icons.example/locked\"},"
                "{\"name\":\"NextUnlock\",\"displayName\":\"Next step\"}]"};
        };
        AchievementLocations locations;
        locations.installPath = dir.path();
        auto write = [&](const QString& name, const QByteArray& bytes) {
            QFile file(dir.path() + QLatin1Char('/') + name);
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write(bytes), bytes.size());
        };
        write(QStringLiteral("achievements.json"), R"({"firstunlock":{"earned":true,"earned_time":1700000000}})");
        AchievementService service(nullptr, &network, dir.path() + QStringLiteral("/cache"));
        QSignalSpy notifications(&service, &AchievementService::unlocked);
        service.refresh(QStringLiteral("game"), QStringLiteral("123"), QStringLiteral("en"), locations, false, true);
        QTRY_VERIFY(!service.info(QStringLiteral("game")).value(QStringLiteral("loading")).toBool());
        const auto first = service.info(QStringLiteral("game")).value(QStringLiteral("rows")).toList().first().toMap();
        QVERIFY(first.value(QStringLiteral("unlocked")).toBool());
        QCOMPARE(first.value(QStringLiteral("name")).toString(), QStringLiteral("FirstUnlock"));
        QCOMPARE(first.value(QStringLiteral("title")).toString(), QStringLiteral("First step"));
        QCOMPARE(first.value(QStringLiteral("description")).toString(), QStringLiteral("Revealed"));
        QCOMPARE(first.value(QStringLiteral("icon")).toString(), QStringLiteral("https://icons.example/unlocked"));
        QCOMPARE(first.value(QStringLiteral("unlockedAt")).toLongLong(), 1700000000000LL);
        QCOMPARE(notifications.count(), 0);
        write(QStringLiteral("achievements.json"), R"({"FIRSTUNLOCK":{"earned":true,"earned_time":1700000000},"nextunlock":{"earned":true,"earned_time":1800000000}})");
        write(QStringLiteral("achievements.ini"), "[FirstUnlock]\nAchieved=1\nUnlockTime=1700000000\n[NextUnlock]\nAchieved=1\nUnlockTime=1800000000\n");
        service.refresh(QStringLiteral("game"), QStringLiteral("123"), QStringLiteral("en"), locations, false, true);
        QCOMPARE(notifications.count(), 1);
        QCOMPARE(notifications.first().at(1).toString(), QStringLiteral("NEXTUNLOCK"));
        QCOMPARE(notifications.first().last().toString(), QStringLiteral("Next step"));
        QCOMPARE(service.info(QStringLiteral("game")).value(QStringLiteral("unlocked")).toInt(), 2);
        service.refresh(QStringLiteral("game"), QStringLiteral("123"), QStringLiteral("en"), locations, false, true);
        QCOMPARE(notifications.count(), 1);
        QVERIFY(QFile::remove(dir.path() + QStringLiteral("/achievements.json")));
        QVERIFY(QFile::remove(dir.path() + QStringLiteral("/achievements.ini")));
        AchievementService restored(nullptr, &network, dir.path() + QStringLiteral("/cache"));
        QSignalSpy restarted(&restored, &AchievementService::unlocked);
        restored.refresh(QStringLiteral("game"), QStringLiteral("123"), QStringLiteral("en"), locations, false, true);
        QCOMPARE(restored.info(QStringLiteral("game")).value(QStringLiteral("unlocked")).toInt(), 2);
        QCOMPARE(restarted.count(), 0);
        QCOMPARE(network.requests.size(), 1);
    }
    void achievementLegacyCacheNamesIgnoreCase()
    {
        QTemporaryDir dir;
        FakeNetwork network;
        const QString cacheDirectory = dir.path() + QStringLiteral("/cache");
        QVERIFY(QDir().mkpath(cacheDirectory));
        const QString cachePath = cacheDirectory + QLatin1Char('/')
            + QString::fromLatin1(QCryptographicHash::hash("game", QCryptographicHash::Sha256).toHex())
            + QStringLiteral(".json");
        QFile file(cachePath);
        QVERIFY(file.open(QIODevice::WriteOnly));
        const QJsonObject cache{{QStringLiteral("appId"), QStringLiteral("123")},
            {QStringLiteral("language"), QStringLiteral("en")},
            {QStringLiteral("fetchedAt"), QDateTime::currentMSecsSinceEpoch()},
            {QStringLiteral("metadata"), QJsonArray{QJsonObject{{QStringLiteral("name"), QStringLiteral("FirstUnlock")}}}},
            {QStringLiteral("unlocks"), QJsonObject{{QStringLiteral("FIRSTUNLOCK"), 1700000000000LL},
                {QStringLiteral("FirstUnlock"), 0}}}};
        file.write(QJsonDocument(cache).toJson());
        file.close();
        AchievementService service(nullptr, &network, cacheDirectory);
        QSignalSpy notifications(&service, &AchievementService::unlocked);
        service.refresh(QStringLiteral("game"), QStringLiteral("123"), QStringLiteral("en"), {}, false, true);
        const auto info = service.info(QStringLiteral("game"));
        QCOMPARE(info.value(QStringLiteral("unlocked")).toInt(), 1);
        QCOMPARE(info.value(QStringLiteral("rows")).toList().first().toMap()
            .value(QStringLiteral("unlockedAt")).toLongLong(), 1700000000000LL);
        QCOMPARE(notifications.count(), 0);
        QVERIFY(network.requests.isEmpty());
    }
    void metadataQueueFetch_data()
    {
        // cache: comma-separated fields of the cached entry for "Game":
        //   cover, desc=<lang>, shots, trailer, thumb, size, app
        QTest::addColumn<QString>("cache");
        QTest::addColumn<bool>("full");
        QTest::addColumn<QString>("language");
        QTest::addColumn<QString>("knownApp");
        QTest::addColumn<QString>("expected"); // signals emitted at once | first request
        const QString all = QStringLiteral("cover,desc=en,shots,trailer,thumb,size,app");
        const QString items = QStringLiteral("api.steampowered.com/IStoreBrowseService/GetItems/v1/");
        QTest::newRow("cover only, cover cached") << "cover" << false << "en" << "" << "cover|";
        QTest::newRow("full, everything cached") << all << true << "en" << "" << "metadata|";
        QTest::newRow("full, size missing") << "cover,desc=en,shots,trailer,thumb,app" << true << "en" << ""
                                            << "metadata|api.steamcmd.net/v1/info/42";
        QTest::newRow("full, no trailer yet") << "cover,desc=en,shots,size,app" << true << "en" << ""
                                              << "metadata|store.steampowered.com/api/appdetails";
        QTest::newRow("full, no trailer, no app id") << "cover,desc=en,shots,size" << true << "en" << ""
                                                     << "metadata|";
        QTest::newRow("full, shots only, size missing") << "cover,desc=en,shots,trailer,app" << true << "en" << ""
                                                        << "metadata|api.steamcmd.net/v1/info/42";
        QTest::newRow("full, trailer without shots") << "cover,desc=en,trailer,thumb,app" << true << "en" << ""
                                                     << "|store.steampowered.com/api/appdetails";
        QTest::newRow("full, trailer without shots, no app") << "cover,desc=en,trailer,thumb" << true << "en" << ""
                                                             << "metadata|";
        QTest::newRow("full, trailer only, size missing, no app") << "cover,desc=en,trailer,thumb" << true << "en"
                                                                  << "" << "metadata|";
        QTest::newRow("full, description in another language") << all << true << "ru" << "" << "|store.steampowered.com/api/storesearch/";
        QTest::newRow("full, nothing cached") << "" << true << "en" << "" << "|store.steampowered.com/api/storesearch/";
        QTest::newRow("full, empty language means English") << all << true << "  " << "" << "metadata|";
        QTest::newRow("full, catalog knows the app") << "" << true << "en" << "77" << "|" + items;
        QTest::newRow("cover only, catalog knows the app") << "" << false << "en" << "77" << "|" + items;
        QTest::newRow("cover only, cached app id") << "app" << false << "en" << "" << "|" + items;
        QTest::newRow("cover only, nothing cached") << "" << false << "en" << "" << "|store.steampowered.com/api/storesearch/";
        QTest::newRow("cover only, catalog app id with cover cached") << "cover" << false << "en" << "77" << "cover|";
    }
    void metadataQueueFetch()
    {
        QFETCH(QString, cache);
        QFETCH(bool, full);
        QFETCH(QString, language);
        QFETCH(QString, knownApp);
        QFETCH(QString, expected);
        QJsonObject entry;
        const QStringList fields = cache.split(QLatin1Char(','), Qt::SkipEmptyParts);
        for (const QString& field : fields) {
            if (field == QStringLiteral("cover"))
                entry.insert(QStringLiteral("coverUrl"), QStringLiteral("https://cdn.example/42/library_600x900.jpg"));
            else if (field.startsWith(QStringLiteral("desc="))) {
                entry.insert(QStringLiteral("description"), QStringLiteral("About"));
                entry.insert(QStringLiteral("descriptionLanguage"), field.mid(5));
            } else if (field == QStringLiteral("shots"))
                entry.insert(QStringLiteral("screenshotUrls"), QJsonArray{QStringLiteral("https://cdn.example/s.jpg")});
            else if (field == QStringLiteral("trailer"))
                entry.insert(QStringLiteral("trailerUrl"), QStringLiteral("https://video.example/movie_max.mp4"));
            else if (field == QStringLiteral("thumb"))
                entry.insert(QStringLiteral("trailerThumbnailUrl"), QStringLiteral("https://cdn.example/t.jpg"));
            else if (field == QStringLiteral("size"))
                entry.insert(QStringLiteral("sizeLabel"), QStringLiteral("12 GB"));
            else if (field == QStringLiteral("app"))
                entry.insert(QStringLiteral("steamAppId"), QStringLiteral("42"));
        }
        const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
        QVERIFY(QDir().mkpath(dir));
        {
            QFile file(dir + QStringLiteral("/metadata-cache.json"));
            QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
            file.write(QJsonDocument(QJsonObject{{QStringLiteral("_version"), 2}, {QStringLiteral("Game"), entry}}).toJson());
        }
        FakeNetwork network;
        network.handler = [](const auto&, const auto&) { return Response{"", 404}; };
        GameMetadataService service(nullptr, &network);
        service.loadCache();
        QStringList emitted;
        connect(&service, &GameMetadataService::coverReady, this, [&](auto&&...) { emitted << QStringLiteral("cover"); });
        connect(&service, &GameMetadataService::metadataReady, this, [&](auto&&...) { emitted << QStringLiteral("metadata"); });
        service.queueFetch(QStringLiteral("e1"), QStringLiteral("Game"),
                           full ? MetadataFetchMode::Full : MetadataFetchMode::CoverOnly, language, knownApp);
        const QString atOnce = emitted.join(QLatin1Char(','));
        QTest::qWait(30);
        const QString first = network.requests.isEmpty()
            ? QString()
            : network.requests.first().url().host() + network.requests.first().url().path();
        const QString actual = atOnce + QLatin1Char('|') + first;
        QCOMPARE(actual, expected);
        if (!knownApp.isEmpty())
            QCOMPARE(service.metadataForTitle(QStringLiteral("Game")).steamAppId, knownApp);
        QFile::remove(dir + QStringLiteral("/metadata-cache.json"));
    }
    void achievementRefreshRules()
    {
        QTemporaryDir dir;
        FakeNetwork network;
        // Russian replies finish at once, English ones 20 ms later, so a stale English reply can
        // arrive after the Russian one that replaced it.
        network.handler = [](const QNetworkRequest& req, const QByteArray&) {
            const bool ru = req.url().query().contains(QStringLiteral("language=ru"));
            const QByteArray body = "[{\"name\":\"A\",\"displayName\":\"" + QByteArray(ru ? "Russian" : "English") + "\"}]";
            Response response{body};
            response.chunks = ru ? 1 : 0;
            return response;
        };
        AchievementLocations locations;
        locations.installPath = dir.path();
        auto writeSave = [&](qint64 earnedTime) {
            QFile file(dir.path() + QStringLiteral("/achievements.json"));
            QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
            file.write("{\"A\":{\"earned\":true,\"earned_time\":" + QByteArray::number(earnedTime) + "}}");
        };
        AchievementService service(nullptr, &network, dir.path() + QStringLiteral("/cache"));
        const auto first = [&]() { return service.info(QStringLiteral("g")).value(QStringLiteral("rows")).toList().first().toMap(); };
        writeSave(0);
        service.refresh(QStringLiteral("g"), QStringLiteral("7"), QStringLiteral("en"), locations);
        QTRY_VERIFY(!service.info(QStringLiteral("g")).value(QStringLiteral("loading")).toBool());
        QCOMPARE(first().value(QStringLiteral("unlockedAt")).toLongLong(), 0);
        // A later save that knows the unlock time fills it in.
        writeSave(1700000000);
        service.refresh(QStringLiteral("g"), QStringLiteral("7"), QStringLiteral("en"), locations);
        QCOMPARE(first().value(QStringLiteral("unlockedAt")).toLongLong(), 1700000000000LL);
        QCOMPARE(network.requests.size(), 1); // metadata is fresh for a day
        service.refresh(QStringLiteral("g"), QStringLiteral("7"), QStringLiteral("en"), locations, true);
        QCOMPARE(network.requests.size(), 2); // force always fetches
        QTRY_VERIFY(!service.info(QStringLiteral("g")).value(QStringLiteral("loading")).toBool());
        // Switching language fetches again even though English is fresh, and an English reply
        // still in flight must not overwrite the Russian names.
        service.refresh(QStringLiteral("g"), QStringLiteral("7"), QStringLiteral("en"), locations, true);
        service.refresh(QStringLiteral("g"), QStringLiteral("7"), QStringLiteral("ru"), locations);
        QCOMPARE(network.requests.size(), 4);
        QTRY_VERIFY(!service.info(QStringLiteral("g")).value(QStringLiteral("loading")).toBool());
        QTest::qWait(60);
        QCOMPARE(first().value(QStringLiteral("title")).toString(), QStringLiteral("Russian"));
    }
    void achievementMetadataCachingAndFailures()
    {
        QTemporaryDir dir;
        FakeNetwork network;
        network.handler = [](const auto&, const auto&) -> Response {
            return {QJsonDocument(QJsonArray{
                QJsonObject{{QStringLiteral("name"), QStringLiteral("FIRST")},
                    {QStringLiteral("displayName"), QStringLiteral("First step")},
                    {QStringLiteral("description"), QStringLiteral("Visible")},
                    {QStringLiteral("icon"), QStringLiteral("https://icons.example/1")},
                    {QStringLiteral("hidden"), true}},
                QJsonObject{{QStringLiteral("name"), QStringLiteral("SECRET")},
                    {QStringLiteral("displayName"), QStringLiteral("Spoiler")},
                    {QStringLiteral("description"), QStringLiteral("Spoiler")},
                    {QStringLiteral("hidden"), true}}}).toJson()};
        };
        AchievementLocations locations;
        locations.installPath = dir.path();
        QFile file(dir.path() + QStringLiteral("/achievements.json"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(R"({"FIRST":{"earned":true,"earned_time":1700000000}})");
        file.close();
        AchievementService service(nullptr, &network, dir.path() + QStringLiteral("/cache"));
        service.refresh(QStringLiteral("game"), QStringLiteral("123"), QStringLiteral("en"), locations);
        QTRY_VERIFY(!service.info(QStringLiteral("game")).value(QStringLiteral("loading")).toBool());
        auto info = service.info(QStringLiteral("game"));
        QCOMPARE(info.value(QStringLiteral("unlocked")).toInt(), 1);
        QCOMPARE(info.value(QStringLiteral("total")).toInt(), 2);
        QVERIFY(info.value(QStringLiteral("localFileFound")).toBool());
        const auto rows = info.value(QStringLiteral("rows")).toList();
        QCOMPARE(rows.first().toMap().value(QStringLiteral("title")).toString(), QStringLiteral("First step"));
        QVERIFY(rows.last().toMap().value(QStringLiteral("description")).toString().isEmpty());
        service.refresh(QStringLiteral("game"), QStringLiteral("123"), QStringLiteral("en"), locations);
        QCOMPARE(network.requests.size(), 1);
        QVERIFY(file.remove());
        AchievementService restored(nullptr, &network, dir.path() + QStringLiteral("/cache"));
        restored.refresh(QStringLiteral("game"), QStringLiteral("123"), QStringLiteral("en"), locations);
        QCOMPARE(network.requests.size(), 1);
        QCOMPARE(restored.info(QStringLiteral("game")).value(QStringLiteral("unlocked")).toInt(), 1);
        QVERIFY(!restored.info(QStringLiteral("game")).value(QStringLiteral("localFileFound")).toBool());
        network.handler = [](const auto&, const auto&) { return Response{R"({"error":"offline"})", 503}; };
        restored.refresh(QStringLiteral("game"), QStringLiteral("123"), QStringLiteral("ru"), locations);
        QTRY_VERIFY(!restored.info(QStringLiteral("game")).value(QStringLiteral("loading")).toBool());
        QCOMPARE(network.requests.size(), 2);
        QCOMPARE(restored.info(QStringLiteral("game")).value(QStringLiteral("total")).toInt(), 2);
        QCOMPARE(restored.info(QStringLiteral("game")).value(QStringLiteral("error")).toString(),
                 QStringLiteral("Couldn't refresh achievement details. Showing the saved list."));
        restored.refresh(QStringLiteral("game"), QStringLiteral("123"), QStringLiteral("ru"), locations);
        QCOMPARE(network.requests.size(), 2);
    }
    void libraryTitleSortingInCLocale()
    {
        const auto previous = QLocale();
        const auto restore = qScopeGuard([previous]() { QLocale::setDefault(previous); });
        QLocale::setDefault(QLocale::c());
        LibraryGame a; a.id = QStringLiteral("10"); a.title = QStringLiteral("Game 10");
        LibraryGame b; b.id = QStringLiteral("2"); b.title = QStringLiteral("game 2");
        LibraryModel model; model.setGames({a, b});
        LibraryViewModel view(&model);
        QCOMPARE(view.index(0, 0).data(LibraryModel::GameIdRole).toString(), b.id);
    }
    void libraryListsPersistAndFilterLive()
    {
        LibraryStore store;
        LibraryGame a; a.id = QStringLiteral("list-a"); a.title = QStringLiteral("Game 10");
        a.lastPlayedAt = QStringLiteral("2026-10-01T23:00:00-07:00"); a.playtimeMs = 90000;
        LibraryGame b; b.id = QStringLiteral("list-b"); b.title = QStringLiteral("Game 2");
        b.lastPlayedAt = QStringLiteral("2026-10-02T05:00:00Z"); b.playtimeMs = 120000;
        store.setGames({a, b});
        store.setPlayStatus(a.id, QStringLiteral("backlog"));
        store.setPlayStatus(b.id, QStringLiteral("completed"));
        store.setPlayStatus(a.id, QStringLiteral("invalid"));
        store.flush(); // library.json writes are coalesced
        LibraryStore restored; restored.load();
        QCOMPARE(restored.gameById(a.id)->playStatus, QStringLiteral("backlog"));
        QCOMPARE(restored.gameById(b.id)->playStatus, QStringLiteral("completed"));
        LibraryModel model; model.setGames(restored.games());
        LibraryViewModel view(&model);
        QCOMPARE(view.index(0, 0).data(LibraryModel::GameIdRole).toString(), b.id);
        view.setSortMode(1);
        QCOMPARE(view.index(0, 0).data(LibraryModel::GameIdRole).toString(), a.id);
        view.setSortMode(2);
        QCOMPARE(view.index(0, 0).data(LibraryModel::GameIdRole).toString(), b.id);
        view.setPlayStatus(QStringLiteral("backlog"));
        QCOMPARE(view.count(), 1);
        view.setSearch(QStringLiteral("GAME 10"));
        QCOMPARE(view.count(), 1);
        view.setSearch(QStringLiteral("Game 2"));
        QCOMPARE(view.count(), 0);
        view.setSearch({});
        QSignalSpy counts(&view, &LibraryViewModel::countChanged);
        restored.setPlayStatus(a.id, QStringLiteral("playing"));
        model.replaceGame(*restored.gameById(a.id));
        QCOMPARE(view.count(), 0);
        QVERIFY(counts.count() > 0);
        QCOMPARE(model.count(), 2);
        view.setPlayStatus(QStringLiteral("playing"));
        QCOMPARE(view.count(), 1);
        restored.setPlayStatus(a.id, {});
        model.replaceGame(*restored.gameById(a.id));
        view.setPlayStatus(QStringLiteral("unorganized"));
        QCOMPARE(view.count(), 1);
        model.setGames({});
        QCOMPARE(view.count(), 0);
        restored.setGames({});
    }
    void torboxCacheBatchesAndCredentialReset()
    {
        SettingsStore settings;
        FakeNetwork network;
        network.handler = [](const auto& request, const auto&) {
            const QString first = QUrlQuery(request.url()).queryItemValue(QStringLiteral("hash")).split(',').first();
            return json(QJsonObject{{first.toUpper(), QJsonObject{{QStringLiteral("hash"), first}, {QStringLiteral("name"), QStringLiteral("Cached game")}}}});
        };
        TorBoxCacheService cache(&settings, nullptr, &network, QUrl(QStringLiteral("https://torbox.example")));
        QCOMPARE(TorBoxCacheService::magnetHash(magnet), hash);
        QCOMPARE(TorBoxCacheService::magnetHash(QStringLiteral("magnet:?xt=urn:btih:AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA")), QString(40, QLatin1Char('0')));
        QVERIFY(TorBoxCacheService::magnetHash(QStringLiteral("https://example.com/file.zip")).isEmpty());
        QVERIFY(TorBoxCacheService::magnetHash(QStringLiteral("magnet:?xt=urn:btih:bad" )).isEmpty());
        settings.setTorboxEnabled(false);
        cache.check({hash});
        QCOMPARE(network.requests.size(), 0);
        settings.setTorboxApiKey(QStringLiteral("cache-test-key")); settings.setTorboxEnabled(true);
        QStringList hashes;
        for (int i = 1; i <= 101; ++i)
            hashes.append(QString::number(i, 16).rightJustified(40, QLatin1Char('0')));
        cache.check(hashes); cache.check(hashes);
        QCOMPARE(cache.status(hashes.first()), QStringLiteral("checking"));
        QTRY_COMPARE(network.requests.size(), 2);
        QTRY_VERIFY(std::all_of(hashes.begin(), hashes.end(), [&](const QString& hash) {
            return cache.status(hash) != QStringLiteral("checking");
        }));
        int hits = 0, misses = 0;
        for (const auto& hash : hashes) {
            hits += cache.status(hash) == QStringLiteral("cached");
            misses += cache.status(hash) == QStringLiteral("uncached");
        }
        QCOMPARE(hits, 2); QCOMPARE(misses, 99);
        for (const auto& request : network.requests) {
            QCOMPARE(request.url().path(), QStringLiteral("/torrents/checkcached"));
            QVERIFY(!request.url().toString().contains(QStringLiteral("cache-test-key")));
            QCOMPARE(request.rawHeader("Authorization"), QByteArray("Bearer cache-test-key"));
            QVERIFY(QUrlQuery(request.url()).queryItemValue(QStringLiteral("hash")).split(',').size() <= 100);
        }
        cache.check(hashes); QTest::qWait(150); QCOMPARE(network.requests.size(), 2);
        settings.setTorboxApiKey(QStringLiteral("changed-test-key"));
        QCOMPARE(cache.status(hashes.first()), QStringLiteral("unknown"));
        cache.check({hash});
        QTRY_COMPARE(network.requests.size(), 3);
        settings.setTorboxEnabled(false);
        QTest::qWait(100);
        QCOMPARE(cache.status(hash), QString());
        settings.setTorboxEnabled(true);
        QCOMPARE(cache.status(hash), QStringLiteral("unknown"));
        settings.setTorboxApiKey({}); settings.setTorboxEnabled(false);
    }
    void torboxCacheErrorsAreNotMisses()
    {
        for (const auto& response : {Response{R"({"success":true,"data":"bad"})"},
             Response{R"({"success":false,"data":{}})"}, Response{R"({"success":true,"data":{}})", 429}}) {
            SettingsStore settings; settings.setTorboxApiKey(QStringLiteral("test")); settings.setTorboxEnabled(true);
            FakeNetwork network; network.handler = [response](const auto&, const auto&) { return response; };
            TorBoxCacheService cache(&settings, nullptr, &network, QUrl(QStringLiteral("https://torbox.example")));
            cache.check({hash});
            QTRY_COMPARE(cache.status(hash), QStringLiteral("unavailable"));
            cache.check({QString(40, QLatin1Char('b'))});
            QCOMPARE(cache.status(QString(40, QLatin1Char('b'))), QStringLiteral("unavailable"));
            QTest::qWait(150); QCOMPARE(network.requests.size(), 1);
            settings.setTorboxApiKey({}); settings.setTorboxEnabled(false);
        }
    }
    void achievementNotificationsBaselineAndDeduplication()
    {
        QTemporaryDir dir; FakeNetwork network;
        network.handler = [](const auto&, const auto&) { return Response{R"([{"name":"OLD","displayName":"Old"},{"name":"NEW","displayName":"New"},{"name":"QUIET","displayName":"Quiet"}])"}; };
        AchievementLocations locations; locations.installPath = dir.path();
        auto write = [&](const QByteArray& data) { QFile file(dir.path() + QStringLiteral("/achievements.json"));
            QVERIFY(file.open(QIODevice::WriteOnly)); file.write(data); };
        write(R"({"OLD":{"earned":true,"earned_time":1700000000}})");
        AchievementService service(nullptr, &network, dir.path() + QStringLiteral("/cache"));
        QSignalSpy unlocks(&service, &AchievementService::unlocked);
        service.refresh(QStringLiteral("game"), QStringLiteral("123"), QStringLiteral("en"), locations, false, true);
        QTRY_VERIFY(!service.info(QStringLiteral("game")).value(QStringLiteral("loading")).toBool());
        QCOMPARE(unlocks.count(), 0);
        write(R"({"OLD":{"earned":true,"earned_time":1700000000},"NEW":{"earned":true,"earned_time":1800000000}})");
        service.refresh(QStringLiteral("game"), QStringLiteral("123"), QStringLiteral("en"), locations, false, true);
        QCOMPARE(unlocks.count(), 1); QCOMPARE(unlocks.first().last().toString(), QStringLiteral("New"));
        QCOMPARE(service.info(QStringLiteral("game")).value(QStringLiteral("rows")).toList().first().toMap().value(QStringLiteral("name")).toString(), QStringLiteral("NEW"));
        service.refresh(QStringLiteral("game"), QStringLiteral("123"), QStringLiteral("en"), locations, false, true);
        QCOMPARE(unlocks.count(), 1);
        write(R"({"QUIET":{"earned":true}})");
        service.refresh(QStringLiteral("game"), QStringLiteral("123"), QStringLiteral("en"), locations);
        service.refresh(QStringLiteral("game"), QStringLiteral("123"), QStringLiteral("en"), locations, false, true);
        QCOMPARE(unlocks.count(), 1);
        AchievementService restored(nullptr, &network, dir.path() + QStringLiteral("/cache"));
        QSignalSpy restarted(&restored, &AchievementService::unlocked);
        restored.refresh(QStringLiteral("game"), QStringLiteral("123"), QStringLiteral("en"), locations, false, true);
        QCOMPARE(restarted.count(), 0);
        QCOMPARE(restored.info(QStringLiteral("game")).value(QStringLiteral("unlocked")).toInt(), 3);
    }
    void hydraPaginationAndLazyLinks()
    {
        FakeNetwork network;
        network.handler = [](const QNetworkRequest& req, const QByteArray& body) -> Response {
            if (req.url().path() == QStringLiteral("/download-sources"))
                return {R"({"id":"source","fingerprint":"fp"})"};
            if (req.url().path() == QStringLiteral("/catalogue/search")) {
                const int skip = QJsonDocument::fromJson(body).object().value(QStringLiteral("skip")).toInt();
                QJsonArray edges;
                for (int i = skip; i < qMin(skip + 100, 101); ++i)
                    edges.append(QJsonObject{{QStringLiteral("shop"), QStringLiteral("steam")},
                        {QStringLiteral("objectId"), QString::number(i + 1)},
                        {QStringLiteral("title"), QStringLiteral("Example %1").arg(i)}});
                return {QJsonDocument(QJsonObject{{QStringLiteral("count"), 101}, {QStringLiteral("edges"), edges}}).toJson()};
            }
            return {QJsonDocument(QJsonArray{
                QJsonObject{{QStringLiteral("downloadSourceId"), QStringLiteral("other")}, {QStringLiteral("uris"), QJsonArray{QStringLiteral("magnet:wrong-source")}}},
                QJsonObject{{QStringLiteral("downloadSourceId"), QStringLiteral("source")}, {QStringLiteral("uploadDate"), QStringLiteral("2026-01-02")}, {QStringLiteral("uris"), QJsonArray{QStringLiteral("magnet:unavailable")}}, {QStringLiteral("unavailableUris"), QJsonArray{QStringLiteral("magnet:unavailable")}}},
                QJsonObject{{QStringLiteral("downloadSourceId"), QStringLiteral("source")}, {QStringLiteral("uploadDate"), QStringLiteral("2026-01-01")}, {QStringLiteral("uris"), QJsonArray{magnet}}}}).toJson()};
        };
        HydraCatalogClient client(nullptr, QUrl(QStringLiteral("https://hydra.example")), &network);
        QSignalSpy loaded(&client, &HydraCatalogClient::loaded);
        client.load(QUrl(QStringLiteral("https://hydralinks.cloud/sources/example.json")));
        QTRY_COMPARE(loaded.size(), 1);
        QCOMPARE(network.requests.size(), 3);
        auto entries = parseCatalogFeed(loaded.first().first().toByteArray(), QStringLiteral("test"));
        QCOMPARE(entries.size(), 101);
        prepareCatalogEntry(entries[0]);
        QVERIFY(entries[0].magnetUris.first().startsWith(QStringLiteral("hydra:")));
        QSignalSpy resolved(&client, &HydraCatalogClient::resolved);
        client.resolve(entries[0].magnetUris.first());
        QTRY_COMPARE(resolved.size(), 1);
        QCOMPARE(resolved.first().first().toString(), magnet);
        QCOMPARE(QUrlQuery(network.requests.last().url()).queryItemValue(QStringLiteral("downloadSourceIds[]")), QStringLiteral("source"));
    }
    void hydraCancelSuppressesCompletion()
    {
        FakeNetwork network;
        network.handler = [](const auto&, const auto&) { return Response{R"({"id":"source","fingerprint":"fp"})"}; };
        HydraCatalogClient client(nullptr, QUrl(QStringLiteral("https://hydra.example")), &network);
        QSignalSpy loaded(&client, &HydraCatalogClient::loaded);
        QSignalSpy failed(&client, &HydraCatalogClient::failed);
        client.load(QUrl(QStringLiteral("https://hydralinks.cloud/sources/example.json")));
        client.cancel();
        QTest::qWait(50);
        QCOMPARE(loaded.size(), 0);
        QCOMPARE(failed.size(), 0);
        QCOMPARE(network.requests.size(), 1);
    }
    void hydraResolvesDirectDownload()
    {
        FakeNetwork network;
        network.handler = [](const auto&, const auto&) {
            return Response{QJsonDocument(QJsonArray{QJsonObject{
                {QStringLiteral("downloadSourceId"), QStringLiteral("source")},
                {QStringLiteral("uris"), QJsonArray{QStringLiteral("https://cdn.example/game.zip")}}}}).toJson()};
        };
        HydraCatalogClient client(nullptr, QUrl(QStringLiteral("https://hydra.example")), &network);
        QSignalSpy resolved(&client, &HydraCatalogClient::resolved);
        client.resolve(QStringLiteral("hydra://steam/1?source=source"));
        QTRY_COMPARE(resolved.size(), 1);
        QCOMPARE(resolved.first().first().toString(), QStringLiteral("https://cdn.example/game.zip"));
    }
    void torboxRoutingNeverFallsBackToPeers()
    {
        transport_test::reset();
        SettingsStore settings;
        settings.setTorboxApiKey({});
        settings.setTorboxEnabled(true);
        JobStore store;
        store.setJobs({});
        JobModel jobs;
        TorrentSession torrent;
        HttpDownloadSession http;
        JobOrchestrator orchestrator(&settings, &store, &torrent, &http, &jobs);
        QSignalSpy failed(&orchestrator, &JobOrchestrator::downloadFailed);
        CatalogEntry entry;
        entry.id = QStringLiteral("torrent");
        entry.title = QStringLiteral("Torrent");
        entry.magnetUris = {magnet};
        const QString id = orchestrator.startCatalogDownload(entry, JobKind::Download);
        QTRY_COMPARE(failed.size(), 1);
        QVERIFY(store.jobById(id)->torboxDownload);
        orchestrator.retryJob(id);
        QTRY_COMPARE(failed.size(), 2);
        QVERIFY(transport_test::torrentStarts.isEmpty());
        entry.id = QStringLiteral("direct");
        entry.magnetUris = {QStringLiteral("https://cdn.example/game.zip")};
        const QString direct = orchestrator.startCatalogDownload(entry, JobKind::Download);
        QCOMPARE(transport_test::httpStarts, QStringList{direct});
        QVERIFY(!store.jobById(direct)->torboxDownload);
        orchestrator.shutdownDownloads();
    }
    void externalDownloadPinsCatalogMarkers()
    {
        transport_test::reset();
        SettingsStore settings;
        JobStore store;
        store.setJobs({});
        JobModel jobs;
        TorrentSession torrent;
        HttpDownloadSession http;
        JobOrchestrator orchestrator(&settings, &store, &torrent, &http, &jobs);
        CatalogEntry entry;
        entry.id = QStringLiteral("version-race");
        entry.title = QStringLiteral("Version race");
        entry.magnetUris = {QStringLiteral("https://cdn.example/v2.zip")};
        entry.version = QStringLiteral("2");
        entry.uploadDate = QStringLiteral("2026-01-02");
        const QString id = orchestrator.startCatalogDownload(entry, JobKind::Update);
        QCOMPARE(transport_test::httpStarts, QStringList{id});
        const JobEntry* job = store.jobById(id);
        QVERIFY(job);
        QCOMPARE(job->expectedVersion, entry.version);
        QCOMPARE(job->expectedUploadDate, entry.uploadDate);
        orchestrator.shutdownDownloads();
    }

    void downloadSpeedShowsWithFrequentProgress()
    {
        transport_test::reset();
        SettingsStore settings;
        settings.setTorboxEnabled(false);
        JobStore store;
        store.setJobs({});
        JobModel jobs;
        TorrentSession torrent;
        HttpDownloadSession http;
        JobOrchestrator orchestrator(&settings, &store, &torrent, &http, &jobs);
        CatalogEntry entry;
        entry.id = QStringLiteral("direct-speed");
        entry.title = QStringLiteral("Direct");
        entry.magnetUris = {QStringLiteral("https://cdn.example/game.zip")};
        const QString id = orchestrator.startCatalogDownload(entry, JobKind::Download);
        QCOMPARE(transport_test::httpStarts, QStringList{id});
        // Qt reports HTTP progress about every 100 ms. TorBox progress takes the same path.
        const qint64 total = 1024LL * 1024 * 1024;
        qint64 downloaded = 0;
        for (int tick = 0; tick < 15; ++tick) {
            downloaded += 1024 * 1024;
            emit http.httpProgress(id, static_cast<int>(downloaded * 100 / total), downloaded, total);
            QTest::qWait(100);
        }
        const QString detail = store.jobById(id)->detail;
        QVERIFY2(detail.contains(QStringLiteral("/s")) && detail.contains(QStringLiteral("ETA")),
                 qPrintable(detail));
        orchestrator.shutdownDownloads();
    }
    void torboxProgressIsThrottled()
    {
        QTemporaryDir dir;
        SettingsStore settings;
        settings.setTorboxApiKey(QStringLiteral("test-key"));
        const QByteArray content(3 * 1024 * 1024, 'x');
        FakeNetwork network;
        torboxFixture(network, content, QStringLiteral("Example/data.bin"));
        const auto api = network.handler;
        network.handler = [api](const QNetworkRequest& req, const QByteArray& body) {
            Response response = api(req, body);
            if (req.url().host() == QStringLiteral("cdn.example"))
                response.chunks = 300;
            return response;
        };
        TorBoxDownloadSession session(&settings, nullptr, QUrl(QStringLiteral("https://torbox.example")), &network);
        QSignalSpy progress(&session, &TorBoxDownloadSession::progress);
        QSignalSpy done(&session, &TorBoxDownloadSession::finished);
        session.addJob(QStringLiteral("job"), magnet, dir.path());
        QTRY_COMPARE(done.size(), 1);
        // 300 reads; every progress signal redraws the job list, so only a few may go out.
        QVERIFY2(progress.size() < 30, qPrintable(QString::number(progress.size())));
        QCOMPARE(progress.last().at(1).toInt(), 100);
        QFile output(outputPath(dir, QStringLiteral("Example/data.bin")));
        QVERIFY(output.open(QIODevice::ReadOnly));
        QCOMPARE(output.readAll(), content);
    }
    void torboxMigratesRestoredAndActiveTorrents()
    {
        transport_test::reset();
        SettingsStore settings;
        settings.setTorboxApiKey({});
        settings.setTorboxEnabled(true);
        JobStore store;
        JobEntry old;
        old.id = QStringLiteral("paused-native");
        old.status = QStringLiteral("paused");
        old.magnetUri = magnet;
        store.setJobs({old});
        JobModel jobs;
        TorrentSession torrent;
        HttpDownloadSession http;
        JobOrchestrator orchestrator(&settings, &store, &torrent, &http, &jobs);
        orchestrator.restoreJobs();
        QVERIFY(store.jobById(old.id)->torboxDownload);
        QCOMPARE(store.jobById(old.id)->status, QStringLiteral("paused"));
        QVERIFY(transport_test::torrentStarts.isEmpty());
        QSignalSpy failed(&orchestrator, &JobOrchestrator::downloadFailed);
        orchestrator.toggleJobPause(old.id);
        QTRY_COMPARE(failed.size(), 1);
        QVERIFY(transport_test::torrentStarts.isEmpty());
        settings.setTorboxEnabled(false);
        CatalogEntry entry;
        entry.id = QStringLiteral("active-native");
        entry.magnetUris = {magnet};
        const QString active = orchestrator.startCatalogDownload(entry, JobKind::Download);
        QCOMPARE(transport_test::torrentStarts, QStringList{active});
        settings.setTorboxEnabled(true);
        QVERIFY(transport_test::torrentStops.contains(active));
        QVERIFY(store.jobById(active)->torboxDownload);
        QTRY_COMPARE(failed.size(), 2);
        QCOMPARE(transport_test::torrentStarts, QStringList{active});
        orchestrator.shutdownDownloads();
    }
    void torboxResume_data()
    {
        QTest::addColumn<bool>("ignoreRange");
        QTest::addColumn<bool>("badRange");
        QTest::newRow("range-supported") << false << false;
        QTest::newRow("range-ignored") << true << false;
        QTest::newRow("invalid-range") << false << true;
    }
    void torboxResume()
    {
        QFETCH(bool, ignoreRange);
        QFETCH(bool, badRange);
        QTemporaryDir dir;
        SettingsStore settings;
        settings.setTorboxApiKey(QStringLiteral("test-key"));
        const QByteArray content(512 * 1024, 'x');
        FakeNetwork network;
        torboxFixture(network, content, QStringLiteral("Example/data.bin"), ignoreRange, badRange);
        const QString path = outputPath(dir, QStringLiteral("Example/data.bin"));
        QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
        QFile part(path + QStringLiteral(".sprout-part"));
        QVERIFY(part.open(QIODevice::WriteOnly));
        part.write(content.left(12345));
        part.close();
        TorBoxDownloadSession session(&settings, nullptr, QUrl(QStringLiteral("https://torbox.example")), &network);
        QSignalSpy done(&session, &TorBoxDownloadSession::finished);
        QSignalSpy failed(&session, &TorBoxDownloadSession::failed);
        session.addJob(QStringLiteral("job"), magnet, dir.path());
        if (badRange) {
            QTRY_COMPARE(failed.size(), 1);
            QCOMPARE(done.size(), 0);
            QVERIFY(!QFileInfo::exists(path));
        } else {
            QTRY_COMPARE(done.size(), 1);
            QCOMPARE(failed.size(), 0);
            QFile output(path);
            QVERIFY(output.open(QIODevice::ReadOnly));
            QCOMPARE(output.readAll(), content);
            QCOMPARE(network.requests.last().rawHeader("Range"), QByteArray("bytes=12345-"));
            QVERIFY(!network.requests.last().hasRawHeader("Authorization"));
        }
    }
    void torboxFileEdges_data()
    {
        QTest::addColumn<QByteArray>("part");
        QTest::addColumn<int>("cdnStatus");
        QTest::addColumn<QByteArray>("cdnBody");
        QTest::addColumn<QByteArray>("cdnRange");
        QTest::addColumn<QString>("error");
        QTest::addColumn<int>("cdnRequests");
        QTest::addColumn<QByteArray>("rangeAsked");
        QTest::addColumn<qint64>("partAfter");
        const QByteArray content(64 * 1024, 'y');
        const QString interrupted = QStringLiteral("TorBox download was interrupted. Retry to resume.");
        const QString unwritable = QStringLiteral("Could not write the TorBox download file");
        QTest::newRow("part already complete") << content << 200 << QByteArray() << QByteArray() << QString() << 0
                                               << QByteArray() << qint64(-1);
        QTest::newRow("part longer than the file restarts") << content + "extra" << 200 << content << QByteArray()
                                                            << QString() << 1 << QByteArray() << qint64(-1);
        QTest::newRow("server error page is not saved") << QByteArray() << 404 << QByteArray("nope") << QByteArray()
                                                        << interrupted << 1 << QByteArray() << qint64(0);
        QTest::newRow("body longer than the file") << QByteArray() << 200 << content + "z" << QByteArray() << unwritable
                                                   << 1 << QByteArray() << qint64(0);
        QTest::newRow("body cut short keeps what arrived") << QByteArray() << 200 << content.left(1000) << QByteArray()
                                                           << interrupted << 1 << QByteArray() << qint64(1000);
        QTest::newRow("resume range for another size")
            << content.left(100) << 206 << content.mid(100) << QByteArray("bytes 100-65535/99999")
            << QStringLiteral("The server returned an invalid download range") << 1 << QByteArray("bytes=100-") << qint64(100);
    }
    void torboxFileEdges()
    {
        QFETCH(QByteArray, part);
        QFETCH(int, cdnStatus);
        QFETCH(QByteArray, cdnBody);
        QFETCH(QByteArray, cdnRange);
        QFETCH(QString, error);
        QFETCH(int, cdnRequests);
        QFETCH(QByteArray, rangeAsked);
        QFETCH(qint64, partAfter);
        const QByteArray content(64 * 1024, 'y');
        QTemporaryDir dir;
        SettingsStore settings;
        settings.setTorboxApiKey(QStringLiteral("test-key"));
        FakeNetwork network;
        torboxFixture(network, content, QStringLiteral("Example/data.bin"));
        const auto api = network.handler;
        network.handler = [=](const QNetworkRequest& req, const QByteArray& body) -> Response {
            if (req.url().host() == QStringLiteral("cdn.example"))
                return {cdnBody, cdnStatus, cdnRange};
            return api(req, body);
        };
        const QString path = outputPath(dir, QStringLiteral("Example/data.bin"));
        QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
        if (!part.isEmpty()) {
            QFile partFile(path + QStringLiteral(".sprout-part"));
            QVERIFY(partFile.open(QIODevice::WriteOnly));
            partFile.write(part);
        }
        TorBoxDownloadSession session(&settings, nullptr, QUrl(QStringLiteral("https://torbox.example")), &network);
        QSignalSpy done(&session, &TorBoxDownloadSession::finished);
        QSignalSpy failed(&session, &TorBoxDownloadSession::failed);
        session.addJob(QStringLiteral("job"), magnet, dir.path());
        QTRY_COMPARE(done.size() + failed.size(), 1);
        QList<QNetworkRequest> cdn;
        for (const auto& req : network.requests) {
            if (req.url().host() == QStringLiteral("cdn.example"))
                cdn << req;
        }
        QCOMPARE(cdn.size(), cdnRequests);
        if (!cdn.isEmpty())
            QCOMPARE(cdn.first().rawHeader("Range"), rangeAsked);
        if (!error.isEmpty()) {
            QCOMPARE(failed.first().at(1).toString(), error);
            QVERIFY(!QFileInfo::exists(path));
            // The part file stays for a later resume, holding only bytes of the real file.
            QCOMPARE(QFileInfo(path + QStringLiteral(".sprout-part")).size(), partAfter);
            return;
        }
        QFile output(path);
        QVERIFY(output.open(QIODevice::ReadOnly));
        QCOMPARE(output.readAll(), content);
        QVERIFY(!QFileInfo::exists(path + QStringLiteral(".sprout-part")));
    }
    void torboxPauseAndResume()
    {
        QTemporaryDir dir;
        SettingsStore settings;
        settings.setTorboxApiKey(QStringLiteral("test-key"));
        FakeNetwork network;
        const QByteArray content(512 * 1024, 'p');
        torboxFixture(network, content, QStringLiteral("data.bin"), false, false, true);
        TorBoxDownloadSession session(&settings, nullptr, QUrl(QStringLiteral("https://torbox.example")), &network);
        QSignalSpy done(&session, &TorBoxDownloadSession::finished);
        bool paused = false;
        connect(&session, &TorBoxDownloadSession::progress, &session, [&](const QString& id, int, qint64 bytes, qint64) {
            if (!paused && bytes > 0) {
                paused = true;
                session.setPaused(id, true);
            }
        });
        session.addJob(QStringLiteral("job"), magnet, dir.path());
        QTRY_VERIFY(paused);
        QTest::qWait(50);
        QCOMPARE(done.size(), 0);
        session.setPaused(QStringLiteral("job"), false);
        QTRY_COMPARE(done.size(), 1);
        QCOMPARE(network.requests.last().rawHeader("Range"), QByteArray("bytes=262144-"));
    }
    void torboxRejectsTraversal()
    {
        QTemporaryDir dir;
        SettingsStore settings;
        settings.setTorboxApiKey(QStringLiteral("test-key"));
        FakeNetwork network;
        torboxFixture(network, "content", QStringLiteral("../escape.bin"));
        TorBoxDownloadSession session(&settings, nullptr, QUrl(QStringLiteral("https://torbox.example")), &network);
        QSignalSpy failed(&session, &TorBoxDownloadSession::failed);
        session.addJob(QStringLiteral("job"), magnet, dir.path());
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(network.requests.size(), 2);
        QVERIFY(!QFileInfo::exists(dir.path() + QStringLiteral("/escape.bin")));
    }
    void torboxPreservesMultipleFileLayout()
    {
        QTemporaryDir dir;
        SettingsStore settings;
        settings.setTorboxApiKey(QStringLiteral("test-key"));
        FakeNetwork network;
        network.handler = [](const QNetworkRequest& req, const QByteArray&) -> Response {
            const QString path = req.url().path();
            if (path.endsWith(QStringLiteral("mylist"))) {
                QJsonArray files;
                for (int i = 0; i < 3; ++i)
                    files.append(QJsonObject{{QStringLiteral("id"), i},
                        {QStringLiteral("name"), QStringLiteral("Game/folder%1/data.bin").arg(i)},
                        {QStringLiteral("size"), 4}});
                return json(QJsonArray{QJsonObject{{QStringLiteral("id"), 7},
                    {QStringLiteral("download_finished"), true}, {QStringLiteral("download_present"), true},
                    {QStringLiteral("files"), files}}});
            }
            if (path.endsWith(QStringLiteral("requestdl")))
                return json(QStringLiteral("https://cdn.example/") + QUrlQuery(req.url()).queryItemValue(QStringLiteral("file_id")));
            return {QByteArray("data")};
        };
        const QString existing = outputPath(dir, QStringLiteral("Game/folder0/data.bin"));
        const QString completePart = outputPath(dir, QStringLiteral("Game/folder1/data.bin.sprout-part"));
        for (const QString& path : {existing, completePart}) {
            QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write("data"), qint64(4));
        }
        TorBoxDownloadSession session(&settings, nullptr, QUrl(QStringLiteral("https://torbox.example")), &network);
        QSignalSpy done(&session, &TorBoxDownloadSession::finished);
        session.addJob(QStringLiteral("job"), magnet, dir.path(), 7);
        QTRY_COMPARE(done.size(), 1);
        for (int i = 0; i < 3; ++i) {
            QFile file(outputPath(dir, QStringLiteral("Game/folder%1/data.bin").arg(i)));
            QVERIFY(file.open(QIODevice::ReadOnly));
            QCOMPARE(file.readAll(), QByteArray("data"));
        }
        QCOMPARE(network.requests.size(), 4);
        QCOMPARE(network.requests.last().url(), QUrl(QStringLiteral("https://cdn.example/2")));
    }
    void pausedPluginDownloadStaysPausedAfterRestart()
    {
        transport_test::reset();
        SettingsStore settings;
        JobStore store;
        JobEntry paused;
        paused.id = QStringLiteral("plugin-paused");
        paused.entryId = QStringLiteral("steam-1");
        paused.pluginDownload = true;
        paused.status = QStringLiteral("paused");
        JobEntry active = paused;
        active.id = QStringLiteral("plugin-active");
        active.entryId = QStringLiteral("steam-2");
        active.status = QStringLiteral("downloading");
        store.setJobs({paused, active});
        JobModel jobs;
        TorrentSession torrent;
        HttpDownloadSession http;
        JobOrchestrator orchestrator(&settings, &store, &torrent, &http, &jobs);
        orchestrator.restoreJobs();
        // A restart used to rewrite every unfinished plugin job to "starting" and resume it.
        QCOMPARE(store.jobById(paused.id)->status, QStringLiteral("paused"));
        QCOMPARE(store.jobById(active.id)->status, QStringLiteral("starting"));
        QCOMPARE(orchestrator.pluginJobsNeedingResume(), QVector<QString>{active.id});
    }
    void ownedDownloadAddonSelectionSurvivesRestart()
    {
        SettingsStore settings;
        JobStore store;
        JobEntry withDlc;
        withDlc.id = QStringLiteral("owned-dlc");
        withDlc.entryId = QStringLiteral("steam-1203620");
        withDlc.pluginDownload = true;
        withDlc.status = QStringLiteral("downloading");
        JobEntry noDlc = withDlc;
        noDlc.id = QStringLiteral("owned-none");
        noDlc.entryId = QStringLiteral("steam-892970");
        JobEntry legacy = withDlc;
        legacy.id = QStringLiteral("owned-legacy");
        legacy.entryId = QStringLiteral("steam-1621690");
        store.setJobs({withDlc, noDlc, legacy});
        JobModel jobs;
        TorrentSession torrent;
        HttpDownloadSession http;
        JobOrchestrator orchestrator(&settings, &store, &torrent, &http, &jobs);
        orchestrator.restoreJobs();
        orchestrator.setJobAddonIds(withDlc.id, {QStringLiteral("steam-2815510")});
        orchestrator.setJobAddonIds(noDlc.id, {});
        // A progress tick rebuilds the job from the model; the selection must survive it.
        orchestrator.setPluginDownloadPaused(withDlc.id, true);
        store.save();

        JobStore loaded;
        loaded.load();
        QCOMPARE(loaded.jobById(withDlc.id)->addonIds, QStringList{QStringLiteral("steam-2815510")});
        QVERIFY(loaded.jobById(withDlc.id)->addonIdsRecorded);
        QVERIFY(loaded.jobById(noDlc.id)->addonIds.isEmpty());
        QVERIFY(loaded.jobById(noDlc.id)->addonIdsRecorded); // empty on purpose, not unknown
        QVERIFY(!loaded.jobById(legacy.id)->addonIdsRecorded);
    }
    void unreadableJobsFileIsKept()
    {
        JobStore store;
        store.setJobs({});
        const QString path = QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation))
                                 .filePath(QStringLiteral("jobs.json"));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        file.write("[{\"id\": \"half-writ");
        file.close();
        const QDir dir = QFileInfo(path).dir();
        for (const QString& old : dir.entryList({QStringLiteral("jobs.json.corrupt-*")}))
            QFile::remove(dir.filePath(old));
        JobStore loaded;
        loaded.load();
        QVERIFY(loaded.jobs().isEmpty());
        QCOMPARE(dir.entryList({QStringLiteral("jobs.json.corrupt-*")}).size(), 1);
    }
    void unreadableLibraryFileIsKept()
    {
        const QString path = QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation))
                                 .filePath(QStringLiteral("library.json"));
        QDir().mkpath(QFileInfo(path).path());
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        file.write("[{\"id\": \"steam-1203620\", \"title\": \"Ensh");
        file.close();
        const QDir dir = QFileInfo(path).dir();
        for (const QString& old : dir.entryList({QStringLiteral("library.json.corrupt-*")}))
            QFile::remove(dir.filePath(old));
        LibraryStore loaded;
        loaded.load();
        QVERIFY(loaded.games().isEmpty());
        // The next save replaces library.json with an empty list; the original survives.
        QCOMPARE(dir.entryList({QStringLiteral("library.json.corrupt-*")}).size(), 1);
        for (const QString& old : dir.entryList({QStringLiteral("library.json.corrupt-*")}))
            QFile::remove(dir.filePath(old));
        QFile::remove(path);
    }
    void downloadedAddonIsNotFetchedAgainAfterRestart()
    {
        transport_test::reset();
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString artifact = dir.filePath(QStringLiteral("fix-installer.exe"));
        QFile installer(artifact);
        QVERIFY(installer.open(QIODevice::WriteOnly));
        installer.write("MZ");
        installer.close();

        SettingsStore settings;
        JobStore store;
        JobEntry installing;
        installing.id = QStringLiteral("addon-installing");
        installing.entryId = QStringLiteral("addon-1");
        installing.parentEntryId = QStringLiteral("game-1");
        installing.httpDownload = true;
        installing.magnetUri = QStringLiteral("https://example.invalid/fix.exe");
        installing.status = QStringLiteral("installing");
        installing.artifactPath = artifact;
        JobEntry gone = installing;
        gone.id = QStringLiteral("addon-file-gone");
        gone.entryId = QStringLiteral("addon-2");
        gone.artifactPath = dir.filePath(QStringLiteral("missing.exe"));
        store.setJobs({installing, gone});
        JobModel jobs;
        TorrentSession torrent;
        HttpDownloadSession http;
        JobOrchestrator orchestrator(&settings, &store, &torrent, &http, &jobs);
        orchestrator.restoreJobs();
        // The installer was already on disk: Retry Install uses it, nothing is downloaded.
        QVERIFY(store.jobById(installing.id));
        QCOMPARE(store.jobById(installing.id)->status, QStringLiteral("completed"));
        // Without the file, the download has to run again.
        QVERIFY(store.jobById(gone.id));
        QCOMPARE(store.jobById(gone.id)->status, QStringLiteral("starting"));
        QCOMPARE(transport_test::httpStarts.size(), 1);
    }
    void torboxKeepsTransportAndRemoteId()
    {
        JobStore store;
        JobEntry job;
        job.id = QStringLiteral("persisted");
        job.torboxDownload = true;
        job.torboxTorrentId = 123456789;
        job.magnetUri = magnet;
        job.status = QStringLiteral("paused");
        store.setJobs({job});
        JobStore loaded;
        loaded.load();
        QCOMPARE(loaded.jobs().size(), 1);
        QVERIFY(loaded.jobs().first().torboxDownload);
        QCOMPARE(loaded.jobs().first().torboxTorrentId, job.torboxTorrentId);
        QCOMPARE(loaded.jobs().first().status, QStringLiteral("paused"));
    }
    void keyStoredOutsideSettings()
    {
        SettingsStore settings;
        settings.setTorboxApiKey(QStringLiteral("unique-test-secret"));
        settings.setTorboxEnabled(true);
        SettingsStore loaded;
        loaded.load();
        QCOMPARE(loaded.torboxApiKey(), QStringLiteral("unique-test-secret"));
        QVERIFY(loaded.torboxEnabled());
        QFile file(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/settings.json"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(!file.readAll().contains("unique-test-secret"));
#ifndef Q_OS_WIN
        const QFileInfo keyFile(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/torbox.key"));
        const auto publicPermissions = QFileDevice::ReadGroup | QFileDevice::WriteGroup | QFileDevice::ExeGroup
            | QFileDevice::ReadOther | QFileDevice::WriteOther | QFileDevice::ExeOther;
        QVERIFY(!(keyFile.permissions() & publicPermissions));
#endif
    }
    void torboxRejectsSymlinks()
    {
#ifdef Q_OS_WIN
        QSKIP("Unix symlink test");
#else
        QTemporaryDir dir;
        QTemporaryDir outside;
        const QString root = outputPath(dir, {});
        QVERIFY(QDir().mkpath(root));
        QVERIFY(QFile::link(outside.path(), root + QStringLiteral("linked")));
        SettingsStore settings;
        settings.setTorboxApiKey(QStringLiteral("test-key"));
        FakeNetwork network;
        torboxFixture(network, "content", QStringLiteral("linked/escape.bin"));
        TorBoxDownloadSession session(&settings, nullptr, QUrl(QStringLiteral("https://torbox.example")), &network);
        QSignalSpy failed(&session, &TorBoxDownloadSession::failed);
        session.addJob(QStringLiteral("job"), magnet, dir.path());
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(network.requests.size(), 2);
        QVERIFY(!QFileInfo::exists(outside.path() + QStringLiteral("/escape.bin")));
#endif
    }
};

QTEST_GUILESS_MAIN(NetworkTests)
#include "network_tests.moc"
