#include "mod_workshop.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>

using namespace arachnel::mods;

namespace {

const QByteArray details = "{\"response\":{\"publishedfiledetails\":["
            "{\"publishedfileid\":\"4294967300\",\"consumer_appid\":123,\"creator_appid\":456,"
            "\"result\":1,\"visibility\":0,\"title\":\"Forest\",\"description\":\"New trees\","
            "\"file_url\":\"http://cdn.steamusercontent.com/ugc/12/34/\",\"filename\":\"forest.zip\","
            "\"time_updated\":1700000000,\"file_size\":\"256\","
            "\"children\":[{\"publishedfileid\":\"88\"},{\"publishedfile_id\":88},"
            "{\"publishedfileid\":\"4294967300\"},{\"publishedfileid\":\"../bad\"}]},"
            "{\"publishedfileid\":\"24\",\"consumer_appid\":456,\"creator_appid\":123,\"result\":1},"
            "{\"publishedfileid\":\"25\",\"consumer_appid\":123,\"result\":9},"
            "{\"publishedfileid\":\"26\",\"consumer_appid\":123,\"result\":1,\"visibility\":2,"
            "\"file_url\":\"https://cdn.steamusercontent.com/ugc/1/\"},"
            "{\"publishedfileid\":\"27\",\"consumer_appid\":123,\"result\":1,\"visibility\":0,"
            "\"file_url\":\"https://cdn.steamusercontent.com.invalid/file.zip\"}"
            "]}}";

bool writeFixture(const QString& path, const QByteArray& bytes)
{
    QFile file(path);
    return QDir().mkpath(QFileInfo(path).absolutePath()) && file.open(QIODevice::WriteOnly)
        && file.write(bytes) == bytes.size() && file.flush();
}

} // namespace

class ModWorkshopTests : public QObject {
    Q_OBJECT

private slots:
    void publishedId()
    {
        using workshop_detail::itemId;
        QCOMPARE(itemId("4294967300"), QString("4294967300"));
        QCOMPARE(itemId("https://steamcommunity.com/sharedfiles/filedetails/?id=42&l=english"),
                 QString("42"));
        QCOMPARE(itemId("https://www.steamcommunity.com/workshop/filedetails?id=42#comments"),
                 QString("42"));
        for (const auto& value : {"0", "-1", "007", "18446744073709551616", "1/2",
                 "https://steamcommunity.com.invalid/sharedfiles/filedetails/?id=42",
                 "https://steamcommunity.com/sharedfiles/filedetails/?id=42&id=41",
                 "https://steamcommunity.com/profiles/?id=42"})
            QVERIFY2(itemId(value).isEmpty(), value);
    }

    void metadata()
    {
        QString error = "old";
        const auto rows = workshop_detail::parseDetails(details, "123", "4294967300", false, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(rows.size(), 1);
        const auto item = rows.first().toMap();
        QCOMPARE(item.value("name").toString(), QString("Forest"));
        QCOMPARE(item.value("id").toString(), QString("workshop-4294967300"));
        QCOMPARE(item.value("source").toString(), QString("workshop"));
        QCOMPARE(item.value("sourceId").toString(), QString("4294967300"));
        QCOMPARE(item.value("version").toString(), QString("1700000000"));
        QCOMPARE(item.value("dependencies").toStringList(), QStringList{"workshop-88"});
        QCOMPARE(item.value("summary").toString(), QString("New trees"));
        QCOMPARE(item.value("fileUrl").toUrl().scheme(), QString("https"));
        QVERIFY(item.value("downloadable").toBool());
        QCOMPARE(workshop_detail::itemId(item.value("url").toString()), QString("4294967300"));
    }

    void publishedDetailsFieldNames()
    {
        const QByteArray response = "{\"response\":{\"publishedfiledetails\":[{"
            "\"publishedfileid\":\"2713320687\",\"consumer_app_id\":1167630,"
            "\"preview_url\":\"https://images.steamusercontent.com/ugc/12/34/\","
            "\"visibility\":0,\"result\":1,\"time_updated\":1641703053}]}}";
        QString error;
        const auto parsed = workshop_detail::parseDetails(response, "1167630", "2713320687", false, &error);
        QCOMPARE(parsed.size(), 1);
        QCOMPARE(parsed.front().toMap()["version"].toString(), "1641703053");
        QVERIFY(!parsed.front().toMap()["thumbnail"].toString().isEmpty());
        QVERIFY(workshop_detail::parseDetails(response, "123", "2713320687", false, &error).isEmpty());
    }

    void liveAutomaticSteamCmd()
    {
        if (!qEnvironmentVariableIsSet("SPROUT_LIVE_STEAMCMD_TEST"))
            QSKIP("Downloads SteamCMD and a public Workshop item to the test app's data and temporary folders.");
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QCoreApplication::setApplicationName("SproutSteamCmdIntegration");
        ModContext ctx{"steam-294100", "294100", temp.filePath("game"), temp.filePath("state")};
        const auto dest = temp.filePath("review");
        QVERIFY(QDir().mkpath(ctx.gameRoot) && QDir().mkpath(dest));
        QString error;
        const QVariantMap opts{{"steamLibrary", temp.path()}};
        const auto rows = searchWorkshop(ctx, "2009463077", opts, &error);
        QVERIFY2(!rows.isEmpty(), qPrintable(error));
        const auto item = rows.first().toMap();
        QVERIFY(item.value("fileUrl").toUrl().isEmpty());
        QVERIFY(item.value("downloadable").toBool());
        auto invalid = opts;
        invalid["steamCmd"] = "bad-path";
        QVERIFY(downloadWorkshop(ctx, item, invalid, dest).error.contains("Invalid SteamCMD"));
        const auto result = downloadWorkshop(ctx, item, opts, dest);
        QVERIFY2(result.ok, qPrintable(result.error));
        QVERIFY(!QDir(dest).isEmpty());
        QVERIFY(QDir(ctx.gameRoot).isEmpty());
    }

    void livePublishedDetails()
    {
        if (!qEnvironmentVariableIsSet("SPROUT_LIVE_WORKSHOP_TEST"))
            QSKIP("Public Steam metadata check is opt-in.");
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        ModContext ctx{"steam-1167630", "1167630", temp.filePath("game"), temp.filePath("state")};
        QString error;
        const auto rows = searchWorkshop(ctx, "2713320687", {{"steamLibrary", temp.path()}}, &error);
        QVERIFY2(!rows.isEmpty(), qPrintable(error));
        QCOMPARE(rows.first().toMap()["sourceId"].toString(), "2713320687");
        QVERIFY(!rows.first().toMap()["name"].toString().isEmpty());
    }

    void publicItemsOnly()
    {
        QString error;
        const auto results = workshop_detail::parseDetails(details, "123", {}, false, &error);
        QCOMPARE(results.size(), 3);
        QVERIFY(!results.at(1).toMap().value("downloadable").toBool());
        QVERIFY(!results.at(2).toMap().value("downloadable").toBool());
        const auto withCmd = workshop_detail::parseDetails(details, "123", {}, true, &error);
        QCOMPARE(withCmd.size(), 3);
        QVERIFY(!withCmd.at(1).toMap().value("downloadable").toBool());
        QVERIFY(withCmd.at(2).toMap().value("downloadable").toBool());
        QVERIFY(withCmd.at(2).toMap().value("fileUrl").toUrl().isEmpty());
        for (const auto& id : {"24", "25", "999"}) {
            QVERIFY(workshop_detail::parseDetails(details, "123", id, true, &error).isEmpty());
            QVERIFY(!error.isEmpty());
        }
        QVERIFY(workshop_detail::parseDetails("{", "123", {}, false, &error).isEmpty());
        QVERIFY(!error.isEmpty());
        QVERIFY(workshop_detail::parseDetails("{\"response\":{\"total\":0}}", "123", {}, false, &error).isEmpty());
        QVERIFY(error.isEmpty());
    }

    void cachedPreviewSelection()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const ModContext context{{}, {}, {}, root.path()};
        QCOMPARE(cachedWorkshopPreview(context, "42"), QString());
        const auto jpeg = root.filePath("workshop-cache/42/preview.jpg");
        QVERIFY(writeFixture(jpeg, "not an image"));
        QCOMPARE(cachedWorkshopPreview(context, "42"), QString());
        QVERIFY(writeFixture(jpeg, QByteArray::fromHex("ffd8ffe000104a46494600")));
        QCOMPARE(cachedWorkshopPreview(context, "42"), QFileInfo(jpeg).absoluteFilePath());
        const auto png = root.filePath("workshop-cache/42/preview.png");
        QVERIFY(writeFixture(png, QByteArray::fromHex("89504e470d0a1a0a")));
        QCOMPARE(cachedWorkshopPreview(context, "42"), QFileInfo(png).absoluteFilePath());
    }

    void installedImport()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const ModContext context{"game", "123", {}, {}};
        const QVariantMap options{{"steamLibrary", temp.path()}};
        const auto root = temp.filePath("steamapps/workshop/content/");
        const QByteArray payload(300000, '\x12');
        QVERIFY(writeFixture(root + "123/99/maps/new.dat", payload));
        QVERIFY(writeFixture(root + "123/99/.info", "hidden"));
        QVERIFY(writeFixture(root + "123/not-id/map", "invalid"));
        QVERIFY(writeFixture(root + "456/99/maps/new.dat", "other app"));
        QVERIFY(QDir().mkpath(root + "123/100"));
        QString error;
        const auto rows = searchWorkshop(context, {}, options, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(rows.size(), 1);
        auto item = rows.first().toMap();
        QCOMPARE(item.value("sourceId").toString(), QString("99"));
        QVERIFY(item.value("installed").toBool());
        item.insert("folder", root + "456/99");
        const auto destination = temp.filePath("output");
        QVERIFY(QDir().mkpath(destination));
        auto stale = item;
        stale.insert("version", "outdated");
        QVERIFY(!downloadWorkshop(context, stale, options, destination).ok);
        QVERIFY(QDir(destination).isEmpty());
        const auto result = downloadWorkshop(context, item, options, destination);
        QVERIFY2(result.ok, qPrintable(result.error));
        QFile file(destination + "/maps/new.dat");
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), payload);
        QVERIFY(QFileInfo::exists(destination + "/.info"));
        QVERIFY(!downloadWorkshop(context, item, options, destination).ok);
        QVERIFY(QDir(root + "123/99").removeRecursively());
        QVERIFY(searchWorkshop(context, {}, options, &error).isEmpty());
        QVERIFY(QDir().mkpath(temp.filePath("another")));
        const auto missing = downloadWorkshop(context, item, options, temp.filePath("another"));
        QVERIFY(!missing.ok);
        QVERIFY(missing.error.contains("Steam"));
    }

    void offlineCache()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const ModContext context{"game", "123", temp.filePath("game"), temp.filePath("data")};
        const QVariantMap options{{"steamLibrary", temp.path()}, {"offline", true}};
        const auto source = temp.filePath("steamapps/workshop/content/123/42");
        const auto cache = temp.filePath("data/workshop-cache/42");
        QVERIFY(QDir().mkpath(context.gameRoot));
        QVERIFY(writeFixture(source + "/maps/forest", "trees"));
        QString error;
        auto rows = searchWorkshop(context, {}, options, &error);
        QCOMPARE(rows.size(), 1);
        QVERIFY(!QFileInfo::exists(context.dataRoot));
        const auto original = rows.first().toMap();
        QVERIFY(!original.value("cached").toBool());
        QTemporaryDir first(temp.filePath("first-XXXXXX"));
        QVERIFY(first.isValid());
        const auto result = downloadWorkshop(context, original, options, first.path());
        QVERIFY2(result.ok, qPrintable(result.error));
        QVERIFY(QFileInfo::exists(cache + "/manifest.json"));
        rows = searchWorkshop(context, {}, options, &error);
        QCOMPARE(rows.size(), 1);
        QVERIFY(rows.first().toMap().value("installed").toBool());
        QCOMPARE(rows.first().toMap().value("cacheStatus").toString(), QString("current"));
        QVERIFY(QDir(source).removeRecursively());
        QVERIFY(writeFixture(temp.filePath("steamapps/workshop/content/123/43/other"), "other"));
        QCOMPARE(searchWorkshop(context, {}, options, &error).size(), 2);
        for (const auto& query : {"42", "https://steamcommunity.com/sharedfiles/filedetails/?id=42"}) {
            rows = searchWorkshop(context, query, options, &error);
            QVERIFY2(error.isEmpty(), qPrintable(error));
            QCOMPARE(rows.size(), 1);
            const auto item = rows.first().toMap();
            QCOMPARE(item.value("version"), original.value("version"));
            QCOMPARE(item.value("cacheStatus").toString(), QString("offline"));
            QVERIFY(item.value("cached").toBool());
            QVERIFY(item.value("downloadable").toBool());
            QTemporaryDir dest(temp.filePath("dest-XXXXXX"));
            QVERIFY(dest.isValid());
            QVERIFY(downloadWorkshop(context, item, options, dest.path()).ok);
            QFile copy(dest.filePath("maps/forest"));
            QVERIFY(copy.open(QIODevice::ReadOnly));
            QCOMPARE(copy.readAll(), QByteArray("trees"));
            QVERIFY(!QFileInfo::exists(dest.filePath("manifest.json")));
        }
        auto other = context;
        other.appId = "456";
        QVERIFY(searchWorkshop(other, "42", options, &error).isEmpty());
        QVERIFY(!error.isEmpty());
        other = context;
        other.gameId = "another";
        QVERIFY(searchWorkshop(other, "42", options, &error).isEmpty());
        QVERIFY(QDir(context.gameRoot).isEmpty());
    }

    void changedAndCorruptCache()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const ModContext context{"game", "123", temp.filePath("game"), temp.filePath("data")};
        const QVariantMap options{{"steamLibrary", temp.path()}, {"offline", true}};
        const auto source = temp.filePath("steamapps/workshop/content/123/42");
        const auto cache = temp.filePath("data/workshop-cache/42");
        QVERIFY(writeFixture(source + "/nested/file", "one"));
        auto rows = searchWorkshop(context, {}, options, nullptr);
        QCOMPARE(rows.size(), 1);
        const auto first = rows.first().toMap();
        QTemporaryDir initial(temp.filePath("initial-XXXXXX"));
        QVERIFY(initial.isValid());
        QVERIFY(downloadWorkshop(context, first, options, initial.path()).ok);

        // In-place edit: the item directory timestamp need not change.
        QVERIFY(writeFixture(source + "/nested/file", "two"));
        QTemporaryDir second(temp.filePath("second-XXXXXX"));
        QVERIFY(second.isValid());
        QVERIFY(!downloadWorkshop(context, first, options, second.path()).ok);
        QVERIFY(QDir(second.path()).isEmpty());
        rows = searchWorkshop(context, {}, options, nullptr);
        QCOMPARE(rows.size(), 1);
        const auto updated = rows.first().toMap();
        QVERIFY(first.value("version") != updated.value("version"));
        QCOMPARE(updated.value("cacheStatus").toString(), QString("stale"));
        QVERIFY(downloadWorkshop(context, updated, options, second.path()).ok);
        QVERIFY(QDir(source).removeRecursively());
        rows = searchWorkshop(context, "42", options, nullptr);
        QCOMPARE(rows.size(), 1);
        const auto cached = rows.first().toMap();
        QCOMPARE(cached.value("version"), updated.value("version"));
        QTemporaryDir output(temp.filePath("output-XXXXXX"));
        QVERIFY(output.isValid());
        QVERIFY(!downloadWorkshop(context, first, options, output.path()).ok);
        QFile manifest(cache + "/manifest.json");
        QVERIFY(manifest.open(QIODevice::ReadOnly));
        const auto json = QJsonDocument::fromJson(manifest.readAll()).object();
        manifest.close();
        const auto payload = cache + "/" + json.value("folder").toString() + "/nested/file";
        QVERIFY(QFileInfo::exists(payload));
        QVERIFY(writeFixture(payload, "bad"));
        QVERIFY(!downloadWorkshop(context, cached, options, output.path()).ok);
        QVERIFY(QDir(output.path()).isEmpty());
        QVERIFY(searchWorkshop(context, "42", options, nullptr).isEmpty());
        QVERIFY(writeFixture(payload, "two"));
        QCOMPARE(searchWorkshop(context, {}, options, nullptr).size(), 1);
#ifndef Q_OS_WIN
        // Even a link to identical bytes must invalidate the generation.
        QVERIFY(QFile::remove(payload));
        QVERIFY(QFile::link(second.filePath("nested/file"), payload));
        QVERIFY(searchWorkshop(context, {}, options, nullptr).isEmpty());
        QVERIFY(!downloadWorkshop(context, cached, options, output.path()).ok);
        QVERIFY(QFile::remove(payload));
        QVERIFY(writeFixture(payload, "two"));
#endif
        auto changed = json;
        changed.insert("version", first.value("version").toString());
        QVERIFY(writeFixture(manifest.fileName(), QJsonDocument(changed).toJson()));
        QVERIFY(searchWorkshop(context, {}, options, nullptr).isEmpty());
        QVERIFY(!downloadWorkshop(context, first, options, output.path()).ok);
        QVERIFY(QDir(output.path()).isEmpty());
    }

    void protectsGameAndCachePaths()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        ModContext context{"game", "123", temp.filePath("game"), temp.filePath("game/data")};
        const QVariantMap options{{"steamLibrary", temp.path()}, {"offline", true}};
        QVERIFY(writeFixture(temp.filePath("steamapps/workshop/content/123/42/mod"), "mod"));
        QVERIFY(QDir().mkpath(context.gameRoot));
        QTemporaryDir dest(temp.filePath("dest-XXXXXX"));
        QVERIFY(dest.isValid());
        const auto rows = searchWorkshop(context, {}, options, nullptr);
        QCOMPARE(rows.size(), 1);
        const auto item = rows.first().toMap();
        QVERIFY(!downloadWorkshop(context, item, options, dest.path()).ok);
        context.dataRoot = temp.filePath("data");
        QVERIFY(!downloadWorkshop(context, item, options, context.gameRoot).ok);
#ifndef Q_OS_WIN
        QVERIFY(QDir().mkpath(context.dataRoot));
        QVERIFY(QFile::link(context.gameRoot, context.dataRoot + "/workshop-cache"));
        QVERIFY(!downloadWorkshop(context, item, options, dest.path()).ok);
#endif
        QVERIFY(QDir(context.gameRoot).isEmpty());
        QVERIFY(QDir(dest.path()).isEmpty());
    }

    void invalidInput()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const ModContext context{"game", "123", {}, {}};
        const QVariantMap options{{"steamLibrary", temp.path()}};
        QString error;
        for (const auto& query : {"trees", "https://example.invalid/?id=24", "0"}) {
            QVERIFY(searchWorkshop(context, query, options, &error).isEmpty());
            QVERIFY(!error.isEmpty());
        }
        QVERIFY(searchWorkshop({"game", "../123", {}, {}}, {}, options, &error).isEmpty());
        QVERIFY(!error.isEmpty());
        const auto source = temp.filePath("steamapps/workshop/content/123/42");
        QVERIFY(writeFixture(source + "/data", "test"));
        const auto rows = searchWorkshop(context, {}, options, &error);
        QCOMPARE(rows.size(), 1);
        auto item = rows.first().toMap();
        const auto target = source + "/inside";
        QVERIFY(QDir().mkpath(target));
        QVERIFY(!downloadWorkshop(context, item, options, target).ok);
        QVERIFY(!downloadWorkshop({"game", "456", {}, {}}, item, options, target).ok);
        item.insert("sourceId", "../42");
        QVERIFY(!downloadWorkshop(context, item, options, target).ok);
        QVERIFY(QDir(target).isEmpty());
    }

#ifndef Q_OS_WIN
    void rejectsLinkedContent()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const ModContext context{"game", "123", {}, {}};
        const QVariantMap options{{"steamLibrary", temp.path()}};
        const auto source = temp.filePath("steamapps/workshop/content/123/42");
        QVERIFY(writeFixture(source + "/allowed", "test"));
        QVERIFY(writeFixture(temp.filePath("outside"), "not part of the mod"));
        QVERIFY(QFile::link(temp.filePath("outside"), source + "/linked"));
        const auto rows = searchWorkshop(context, {}, options, nullptr);
        QCOMPARE(rows.size(), 1);
        const auto target = temp.filePath("output");
        QVERIFY(QDir().mkpath(target));
        QVERIFY(!downloadWorkshop(context, rows.first().toMap(), options, target).ok);
        QVERIFY(QDir(target).isEmpty());
    }
#endif
};

QTEST_GUILESS_MAIN(ModWorkshopTests)
#include "mod_workshop_tests.moc"
