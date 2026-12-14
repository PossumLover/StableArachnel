#include "catalog_filter_service.h"
#include "catalog_genre_normalize.h"
#include "catalog_merge.h"
// Include the implementation to compare its private character predicate over the entire BMP.
#include "catalog_search_utils.cpp"

#include <memory>
#include <QSemaphore>
#include <QReadWriteLock>
#include <QDate>
#include <QTest>
#include <QSignalSpy>
#include <QThreadPool>

namespace arachnel {
void logDiagnostic(const QString&) {}
}

using namespace arachnel::core;

static bool originalPunctuation(QChar c)
{
    const ushort u = c.unicode();
    if (u == 0x2122 || u == 0x00AE || u == 0x00A9 || u == 0x2120 || u == 0x2117 || u == 0x2116
        || u == 0x00B0 || u == 0x00B7 || u == 0x2022 || u == 0x2605 || u == 0x2606 || u == 0x2665
        || u == 0x2666 || u == 0x2018 || u == 0x2019 || u == 0x201C || u == 0x201D
        || u == 0x00AB || u == 0x00BB || u == 0x2013 || u == 0x2014 || u == 0x2212)
        return true;
    return (u >= 33 && u <= 47) || (u >= 58 && u <= 64) || (u >= 91 && u <= 96)
        || (u >= 123 && u <= 126);
}

class CatalogSearchTests : public QObject {
    Q_OBJECT
private slots:
    void punctuation()
    {
        for (int i = 0; i <= 0xffff; ++i)
            QCOMPARE(isSymbolOrPunctuation(QChar(i)), originalPunctuation(QChar(i)));
    }

    void phonetics_data()
    {
        QTest::addColumn<QString>("word");
        QTest::addColumn<QString>("key");
        QTest::newRow("clusters") << "tchschshchzhphkhth" << "CSCJft";
        QTest::newRow("classes") << "aeiouyhckqszxwj123" << "kvJ123";
        QTest::newRow("cyrillic") << "Киберпанк" << "kbrpnk";
        QTest::newRow("accent") << "Café" << "";
        QTest::newRow("short") << "shh" << "";
        QTest::newRow("punctuation") << "abc!" << "";
        QTest::newRow("cjk") << "東京" << "";
        QTest::newRow("empty") << "" << "";
    }
    void phonetics()
    {
        QFETCH(QString, word);
        QFETCH(QString, key);
        QCOMPARE(phoneticSkeleton(word), key);
    }

    void scores_data()
    {
        QTest::addColumn<QString>("title");
        QTest::addColumn<QString>("query");
        QTest::addColumn<int>("level");
        QTest::addColumn<int>("score");
        QTest::newRow("empty") << "Game" << "" << 3 << 0;
        QTest::newRow("accent") << "Café™ Racer" << "cafe-racer" << 0 << 100150;
        QTest::newRow("app") << "Game" << "123" << 0 << 120000;
        QTest::newRow("id") << "Game" << "offer-456" << 0 << 110000;
        QTest::newRow("suffix") << "Game" << "456" << 0 << 110000;
        QTest::newRow("roman") << "Dark Souls III" << "souls 3" << 0 << 70060;
        QTest::newRow("edition") << "Dark Souls Deluxe Edition" << "dark souls" << 0 << 79955;
        QTest::newRow("prefix-off") << "Witcher" << "witch" << 0 << 0;
        QTest::newRow("prefix") << "Witcher" << "witch" << 1 << 76120;
        QTest::newRow("reordered") << "Dark Souls" << "souls dark" << 0 << 52550;
        QTest::newRow("kana") << "カタカナ" << "かたかな" << 0 << 100150;
        QTest::newRow("typo") << "The Witcher" << "the wicher" << 2 << 26635;
        QTest::newRow("typo-off") << "The Witcher" << "wicher" << 1 << 0;
        QTest::newRow("partial-typo") << "Witchers" << "wixche" << 2 << 20620;
        QTest::newRow("two-edits") << "Borderlands" << "bordxxlands" << 2 << 23150;
        QTest::newRow("digit-typo") << "Cyberpunk 2077" << "cyberpunk 2007" << 3 << 0;
        QTest::newRow("translated") << "Cyberpunk" << "киберпанк" << 3 << 62150;
        QTest::newRow("sound") << "Karbon" << "карбон" << 3 << 20650;
        QTest::newRow("layout") << "Witcher" << "цшесрук" << 1 << 95150;
        QTest::newRow("alias") << "The Witcher" << "ведьмак" << 0 << 62105;
        QTest::newRow("acronym-alias") << "Red Dead Redemption 2" << "rdr2" << 0 << 61940;
        QTest::newRow("acronym") << "Big Blue Moon" << "bbm" << 0 << 45030;
    }
    void scores()
    {
        QFETCH(QString, title);
        QFETCH(QString, query);
        QFETCH(int, level);
        QFETCH(int, score);
        CatalogEntry entry;
        entry.title = title;
        entry.id = "offer-456";
        entry.steamAppId = "123";
        QCOMPARE(scoreCatalogMatch(CatalogSearchEntry::fromEntry(entry), entry,
                                   ParsedSearchQuery::parse(query).withLevel(level)), score);
    }

    void qualityBonus()
    {
        CatalogEntry e;
        e.title = "Game";
        e.currentPlayers = 20000;
        e.hypeScore = 100;
        e.metacriticScore = 90;
        e.recommendationsTotal = 1000000;
        e.remoteCoverUrl = "remote";
        QCOMPARE(scoreCatalogMatch(CatalogSearchEntry::fromEntry(e), e, ParsedSearchQuery::parse("game")),
                 102270);
    }

    void thinnedScrubStops_data()
    {
        QTest::addColumn<int>("mode");
        QTest::newRow("months") << int(CatalogModel::SortNewest);
        QTest::newRow("sizes") << int(CatalogModel::SortSizeSmallest);
    }
    void thinnedScrubStops()
    {
        QFETCH(int, mode);
        QVector<CatalogEntry> entries(35);
        QVector<int> indices{-1};
        for (int i = 0; i < entries.size(); ++i) {
            entries[i].uploadDay = QDate(1970 + i, 1, 1).toJulianDay();
            entries[i].sizeBytes = i % 2 ? 100LL << 20 : 500LL << 20;
            indices << i << i;
        }
        CatalogModel model;
        model.setSortModeQuiet(mode);
        model.bindSource(&entries);
        model.setVisibleIndicesPresorted(indices);
        const auto stops = model.scrubStops();
        QCOMPARE(stops.size(), 18);
        for (int i = 0; i < stops.size(); ++i) {
            QCOMPARE(stops[i].toMap().value("row").toInt(), 1 + 4 * i);
            QCOMPARE(stops[i].toMap().value("label").toString(),
                     mode == CatalogModel::SortNewest ? QString::number(1970 + 2 * i) : QString("500M"));
        }
    }

    void sortAndScrub_data()
    {
        QTest::addColumn<int>("mode");
        QTest::addColumn<QString>("order");
        QTest::addColumn<QString>("stops");
        QTest::newRow("newest") << 0 << "baz" << "2001:0 2000:1 Unknown:2";
        QTest::newRow("oldest") << 1 << "abz" << "2000:0 2001:1 Unknown:2";
        QTest::newRow("az") << 2 << "zab" << "#:0 A:1 B:2";
        // ODD: descending titles still display the scrub letters in ascending order.
        QTest::newRow("za") << 3 << "baz" << "#:2 A:1 B:0";
        QTest::newRow("portable") << 4 << "azb" << "Portable:0 Installer:2";
        QTest::newRow("installer") << 5 << "baz" << "Installer:0 Portable:1";
        QTest::newRow("large") << 6 << "baz" << "5G:0 1G:1 <100M:2";
        QTest::newRow("small") << 7 << "abz" << "1G:0 5G:1 <100M:2";
    }
    void sortAndScrub()
    {
        QFETCH(int, mode);
        QFETCH(QString, order);
        QFETCH(QString, stops);
        QVector<CatalogEntry> entries(3);
        for (int i = 0; i < 3; ++i) {
            auto& e = entries[i];
            e.id = QString("abz").mid(i, 1);
            e.titleLower = i == 2 ? QStringLiteral("42") : e.id;
            if (i < 2) {
                QDate day(2000 + i, 1, 1);
                e.uploadDay = day.toJulianDay();
                e.uploadDate = day.toString(Qt::ISODate);
                e.sizeBytes = (1LL + 4 * i) << 30;
            }
        }
        entries[1].installKind = InstallKind::Installer;
        CatalogModel model;
        QVERIFY(model.scrubStops().isEmpty());
        model.bindSource(&entries);
        model.setSortModeQuiet(mode);
        QSignalSpy changed(&model, &CatalogModel::scrubStopsChanged);
        model.setVisibleIndices({0, 1, 2});
        QCOMPARE(changed.count(), 1);
        QString ids;
        for (int i = 0; i < model.count(); ++i)
            ids += model.data(model.index(i), CatalogModel::EntryIdRole).toString();
        QCOMPARE(ids, order);
        QStringList labels;
        for (const auto& stop : model.scrubStops()) {
            const auto map = stop.toMap();
            labels << map.value("label").toString() + ":" + map.value("row").toString();
        }
        QCOMPARE(labels.join(' '), stops);
    }

    void filters_data()
    {
        QTest::addColumn<int>("type");
        QTest::addColumn<int>("size");
        QTest::addColumn<int>("recent");
        QTest::addColumn<bool>("addons");
        QTest::addColumn<QString>("genre");
        QTest::addColumn<int>("play");
        QTest::addColumn<QString>("ids");
        QTest::newRow("all") << -1 << 0 << 0 << false << "" << 0 << "01234";
        QTest::newRow("portable") << 0 << 0 << 0 << false << "" << 0 << "04";
        QTest::newRow("installer") << 1 << 0 << 0 << false << "" << 0 << "1";
        QTest::newRow("fixes") << 2 << 0 << 0 << false << "" << 0 << "23";
        QTest::newRow("under-1") << -1 << 1 << 0 << false << "" << 0 << "1";
        QTest::newRow("1-5") << -1 << 2 << 0 << false << "" << 0 << "2";
        QTest::newRow("5-20") << -1 << 3 << 0 << false << "" << 0 << "3";
        QTest::newRow("20+") << -1 << 4 << 0 << false << "" << 0 << "4";
        QTest::newRow("week") << -1 << 0 << 1 << false << "" << 0 << "1";
        QTest::newRow("addons") << -1 << 0 << 0 << true << "" << 0 << "2";
        QTest::newRow("genre") << -1 << 0 << 0 << false << "Action" << 0 << "3";
        QTest::newRow("single-or-unknown") << -1 << 0 << 0 << false << "" << 1 << "0134";
        QTest::newRow("together") << -1 << 0 << 0 << false << "" << 2 << "2";
    }
    void filters()
    {
        QFETCH(int, type);
        QFETCH(int, size);
        QFETCH(int, recent);
        QFETCH(bool, addons);
        QFETCH(QString, genre);
        QFETCH(int, play);
        QFETCH(QString, ids);
        QVector<CatalogEntry> entries(5);
        const qint64 sizes[] = {0, 1, 1LL << 30, 5LL << 30, 20LL << 30};
        for (int i = 0; i < entries.size(); ++i) {
            entries[i].id = entries[i].titleLower = QString::number(i);
            entries[i].sizeBytes = sizes[i];
            entries[i].installKind = InstallKind(i % 4);
        }
        entries[1].uploadDay = QDate::currentDate().addDays(-7).toJulianDay();
        entries[2].uploadDay = entries[1].uploadDay - 1;
        entries[1].playModeMask = kPlayModeSingle;
        entries[2].playModeMask = kPlayModeCoop;
        entries[2].dlcCount = 1;
        entries[3].genreBits = curatedGenreBit("Action");
        CatalogModel model;
        CatalogFilterService filter(&model);
        filter.setCache(&entries);
        filter.applyPresentation(CatalogModel::SortTitleAsc, type, size, recent, addons, genre, play);
        QThreadPool::globalInstance()->waitForDone();
        QCoreApplication::processEvents();
        QString visible;
        for (int i = 0; i < model.count(); ++i)
            visible += model.data(model.index(i), CatalogModel::EntryIdRole).toString();
        QCOMPARE(visible, ids);
    }

    void excludedGenres()
    {
        QVector<CatalogEntry> entries(5);
        for (int i = 0; i < entries.size(); ++i)
            entries[i].id = entries[i].titleLower = QString::number(i);
        entries[1].genreBits = curatedGenreBit("Action");
        entries[2].genreBits = curatedGenreBit("Horror");
        entries[3].genreBits = entries[1].genreBits | entries[2].genreBits;
        entries[4].genreBits = curatedGenreBit("Puzzle");

        CatalogModel model;
        model.setSortModeQuiet(CatalogModel::SortTitleAsc);
        CatalogFilterService filter(&model);
        filter.setCache(&entries);
        const auto visibleIds = [&model]() {
            QThreadPool::globalInstance()->waitForDone();
            QCoreApplication::processEvents();
            QString ids;
            for (int i = 0; i < model.count(); ++i)
                ids += model.data(model.index(i), CatalogModel::EntryIdRole).toString();
            return ids;
        };

        model.setExcludedGenres({"terror", "Horror", "Early Access", "unknown"});
        QCOMPARE(model.excludedGenres(), QStringList{"Horror"});
        QCOMPARE(visibleIds(), "014"); // Untagged games still match.
        QCOMPARE(filter.genreCounts().value("Horror").toInt(), 2);
        filter.setGenreFilter("Action");
        QCOMPARE(visibleIds(), "1");
        QCOMPARE(filter.activeFilterCount(), 2);

        filter.applyPresentation(CatalogModel::SortTitleAsc, -1, 0, 0, false, {});
        QCOMPARE(visibleIds(), "014");
        model.setExcludedGenres({"Horror", "Puzzle"});
        QCOMPARE(visibleIds(), "01");
        model.setExcludedGenres({"Puzzle"});
        QCOMPARE(visibleIds(), "0123");

        QSignalSpy changed(&filter, &CatalogFilterService::filtersChanged);
        filter.clearFilters();
        QCOMPARE(changed.count(), 1);
        QCOMPARE(filter.activeFilterCount(), 0);
        QVERIFY(model.excludedGenres().isEmpty());
        QCOMPARE(visibleIds(), "01234");
    }

    void latestGenreSelectionWins()
    {
        CatalogModel model;
        CatalogFilterService filter(&model);
        filter.setGenreFilter("Action");
        model.setExcludedGenres({"Action", "Puzzle"});
        QVERIFY(filter.genreFilter().isEmpty());
        QSignalSpy changed(&filter, &CatalogFilterService::filtersChanged);
        filter.setGenreFilter("Action");
        QCOMPARE(changed.count(), 1);
        QCOMPARE(filter.genreFilter(), "Action");
        QCOMPARE(model.excludedGenres(), QStringList{"Puzzle"});
        filter.clearFilters();
        QCOMPARE(changed.count(), 2);
        QCOMPARE(filter.activeFilterCount(), 0);
    }

    void queuedFilterJobSkipsDestroyedService()
    {
        QThreadPool* pool = QThreadPool::globalInstance();
        const int threads = pool->maxThreadCount();
        pool->setMaxThreadCount(1);
        QSemaphore busy;
        pool->start([&busy]() { busy.acquire(); });

        QVector<CatalogEntry> entries(1);
        QReadWriteLock lock;
        CatalogModel model;
        auto filter = std::make_unique<CatalogFilterService>(&model);
        filter->setCache(&entries);
        filter->setCacheLock(&lock);
        filter->applyFilter({});
        filter.reset();

        // The job reads the catalog under this lock, so it can only finish now by not touching it.
        lock.lockForWrite();
        busy.release();
        const bool skipped = pool->waitForDone(2000);
        lock.unlock();
        pool->waitForDone();
        pool->setMaxThreadCount(threads);
        QVERIFY(skipped);
    }

    void merge_data()
    {
        QTest::addColumn<QString>("active");
        QTest::addColumn<QString>("enabled");
        QTest::addColumn<QString>("cards");
        QTest::addColumn<QString>("offers");
        QTest::newRow("ab") << "ab" << "ab" << "aAb" << "ab";
        QTest::newRow("ba") << "ba" << "ab" << "bBa" << "ba";
        QTest::newRow("disabled") << "ab" << "b" << "bB" << "";
        QTest::newRow("missing") << "x" << "x" << "" << "";
    }
    void merge()
    {
        QFETCH(QString, active);
        QFETCH(QString, enabled);
        QFETCH(QString, cards);
        QFETCH(QString, offers);
        QHash<QString, QVector<CatalogEntry>> sources;
        QStringList order;
        QSet<QString> allowed;
        for (QChar c : active)
            order << QString(c);
        for (QChar c : enabled)
            allowed.insert(QString(c));
        for (QChar c : QString("ab")) {
            CatalogEntry unique, shared;
            unique.sourceId = shared.sourceId = c;
            unique.title = unique.id = c;
            shared.title = shared.id = "shared";
            shared.uploadDate = "2020-01-01";
            CatalogEntry old = shared;
            old.uploadDate = "2019-01-01";
            sources[c] = {unique, old, shared};
        }
        const auto result = mergeCatalogSources(sources, order, allowed);
        QString actual;
        for (const auto& entry : result.merged) {
            actual += entry.id == "shared" ? entry.sourceId.toUpper() : entry.sourceId;
            QCOMPARE(result.entryIdToOfferGroup.value(entry.id), "title:" + entry.id);
            if (entry.id == "shared")
                QCOMPARE(entry.uploadDate, QString("2020-01-01"));
        }
        QCOMPARE(actual, cards);
        QString orderedOffers;
        for (const auto& entry : result.installOffers.value("title:shared"))
            orderedOffers += entry.sourceId;
        QCOMPARE(orderedOffers, offers);
        QCOMPARE(result.installOffers.size(), offers.isEmpty() ? 0 : 1);
    }
};

QTEST_GUILESS_MAIN(CatalogSearchTests)
#include "catalog_search_tests.moc"
