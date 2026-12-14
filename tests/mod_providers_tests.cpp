#include "../src/core/mods/mod_providers.h"
#include "fake_network.h"

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QTest>

using namespace arachnel::mods;

namespace {

const QVariantMap options{{"apiKey", "fixture-only"}};
const ModContext valheim{{}, "892970", {}, {}};
const QByteArray zip = QByteArray::fromHex(
    "504b0304140000000000000021000000000000000000000000000100000061"
    "504b010214001400000000000000210000000000000000000000000001000000000000000000000000000000000061"
    "504b050600000000010001002f0000001f0000000000");

QByteArray contents(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

} // namespace

class ModProvidersTests : public QObject {
    Q_OBJECT

private slots:
    void invalidConfiguration()
    {
        FakeNetwork network;
        network.handler = [](auto&, auto&) { return Response{"[]"}; };
        QString error;
        for (const auto& source : {"unknown", "nexus", "curseforge"}) {
            QVERIFY(detail::searchModsWithNetwork(network, valheim, source, {}, {}, &error).isEmpty());
            QVERIFY(!error.isEmpty());
        }
        auto invalid = options;
        invalid["gameSlug"] = "../other";
        for (const auto& source : {"nexus", "thunderstore", "curseforge"}) {
            detail::searchModsWithNetwork(network, valheim, source, {}, invalid, &error);
            QVERIFY(!error.isEmpty());
        }
        QVERIFY(network.requests.isEmpty());
    }

    void thunderstore()
    {
        FakeNetwork network;
        network.handler = [](const auto& request, const auto&) -> Response {
            if (request.url().path().startsWith("/package/download/"))
                return {zip, 200, {}, false, 8};
            return {"["
            "{\"full_name\":\"X-Old\",\"is_deprecated\":true,\"versions\":[{\"description\":\"map\"}]},"
            "{\"full_name\":\"A-Team_Map\",\"versions\":["
            "{\"is_active\":false,\"version_number\":\"3.0.0\"},"
            "{\"version_number\":\"2.0.0\",\"description\":\"A map\","
            "\"download_url\":\"https://thunderstore.io/package/download/A/Team_Map/2.0.0/\","
            "\"dependencies\":[\"Lib-Core-1.0.0\",\"Lib-Core-1.0.1\",\"denikson-BepInExPack_Valheim-5.4.2\"]}]},"
            "{\"full_name\":\"Lib-Core\",\"versions\":[{\"version_number\":\"1.0.1\"}]}"
            "]"};
        };
        const ModContext context{"Core Keeper", {}, {}, {}};
        QString error = "stale";
        const auto items = detail::searchModsWithNetwork(network, context, "thunderstore", "MAP", options, &error);
        QVERIFY(error.isEmpty());
        QCOMPARE(network.requests.first().url().path(), "/c/core-keeper/api/v1/package/");
        QCOMPARE(items.size(), 1);
        auto item = items.first().toMap();
        QCOMPARE(item.value("version").toString(), "2.0.0");
        QCOMPARE(item.value("dependencies").toStringList(), (QStringList{"thunderstore-Lib-Core", "bepinex"}));
        QCOMPARE(item.value("url").toString(), "https://thunderstore.io/c/core-keeper/p/A/Team_Map/");
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath("mod.zip");
        QVERIFY(detail::downloadModWithNetwork(network, context, item, options, path).ok);
        QCOMPARE(contents(path), zip);
        item["downloadUrl"] = "https://thunderstore.io.example.org/package/download/A/Team_Map/2.0.0/";
        QVERIFY(!detail::downloadModWithNetwork(network, context, item, options, path).ok);
        QCOMPARE(network.requests.size(), 2);
        for (const auto& request : network.requests) {
            QVERIFY(!request.hasRawHeader("apikey"));
            QVERIFY(!request.hasRawHeader("x-api-key"));
        }
    }

    void curseforge()
    {
        FakeNetwork network;
        network.handler = [](const auto& request, const auto&) -> Response {
            const auto path = request.url().path();
            if (path == "/v1/games")
                return {"{\"data\":[{\"id\":91,\"slug\":\"valheim\"}]}"};
            if (path == "/v1/mods/search")
                return {"{\"data\":["
            "{\"gameId\":91,\"id\":42,\"name\":\"Build\",\"mainFileId\":15,\"isAvailable\":true,"
            "\"links\":{\"websiteUrl\":\"https://www.curseforge.com/valheim/mods/build\"},"
            "\"allowModDistribution\":true,\"latestFiles\":["
            "{\"id\":12,\"modId\":42,\"displayName\":\"old\"},"
            "{\"id\":15,\"modId\":42,\"displayName\":\"v2\",\"isAvailable\":true,\"fileName\":\"build.ZIP\","
            "\"downloadUrl\":\"https://edge.forgecdn.net/fixture.zip\","
            "\"dependencies\":[{\"relationType\":2,\"modId\":7},{\"relationType\":3,\"modId\":9}]}]},"
            "{\"gameId\":91,\"id\":43,\"name\":\"Manual\",\"isAvailable\":true,\"mainFileId\":16,"
            "\"links\":{\"websiteUrl\":\"https://www.curseforge.com/valheim/mods/manual\"},"
            "\"allowModDistribution\":false,\"latestFiles\":["
            "{\"id\":16,\"modId\":43,\"isAvailable\":true,\"fileName\":\"manual.zip\"}]}]}"};
            if (path == "/v1/mods/42/files/15/download-url")
                return {"{\"data\":\"https://edge.forgecdn.net/fixture.zip\"}"};
            return {zip};
        };
        QString error;
        const auto items = detail::searchModsWithNetwork(network, valheim, "curseforge", "A&B+", options, &error);
        QVERIFY(error.isEmpty());
        QCOMPARE(items.size(), 2);
        QVERIFY(network.requests.at(1).url().toEncoded().contains("searchFilter=A%26B%2B"));
        const auto item = items.first().toMap();
        QCOMPARE(item.value("dependencies").toStringList(), QStringList{"curseforge-9"});
        QCOMPARE(item.value("version").toString(), "v2");
        QVERIFY(!items.last().toMap().value("downloadable").toBool());
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath("mod.zip");
        QVERIFY(!detail::downloadModWithNetwork(network, valheim, items.last().toMap(), options, path).ok);
        QCOMPARE(network.requests.size(), 2);
        QVERIFY(detail::downloadModWithNetwork(network, valheim, item, options, path).ok);
        QCOMPARE(contents(path), zip);
        QCOMPARE(network.requests.size(), 4);
        QCOMPARE(network.requests.at(2).rawHeader("x-api-key"), "fixture-only");
        QVERIFY(!network.requests.last().hasRawHeader("x-api-key"));
    }

    void nexus()
    {
        FakeNetwork network;
        QJsonObject variables;
        network.handler = [&](const auto& request, const QByteArray& body) -> Response {
            const auto path = request.url().path();
            if (path == "/v1/users/validate.json")
                return {"{\"is_premium\":false}"};
            if (body.contains("query Browse")) {
                variables = QJsonDocument::fromJson(body).object()["variables"].toObject();
                return {"{\"data\":{\"mods\":{\"nodes\":["
            "{\"gameId\":12,\"modId\":3,\"name\":\"Tools\",\"version\":\"1\",\"directDownloadEnabled\":true,"
            "\"modRequirements\":{\"nexusRequirements\":{\"nodes\":["
            "{\"gameId\":\"12\",\"modId\":\"4\"},{\"gameId\":\"13\",\"modId\":\"5\"},"
            "{\"gameId\":\"12\",\"modId\":\"6\",\"externalRequirement\":true}]}}},"
            "{\"gameId\":12,\"modId\":7,\"name\":\"Other\",\"directDownloadEnabled\":false}]}}}"};
            }
            if (body.contains("query Files"))
                return {"{\"data\":{\"modFiles\":["
            "{\"category\":\"OPTIONAL\",\"fileId\":4,\"detectedFileExtension\":\"zip\",\"version\":\"1\"},"
            "{\"category\":\"MAIN\",\"fileId\":5,\"detectedFileExtension\":\"zip\",\"version\":\"1\",\"primary\":1}]}}"};
            if (path == "/v3/games/teardown/mod-file-versions/5/download-link")
                return {"{\"data\":{\"links\":[{\"url\":\"https://files.nexusmods.com/mod.zip?token=test\"}]}}"};
            return {zip};
        };
        const ModContext context{{}, "1167630", {}, {}};
        QString error;
        const auto items = detail::searchModsWithNetwork(network, context, "nexus", "x\"y", options, &error);
        QVERIFY(error.isEmpty());
        QCOMPARE(items.size(), 2);
        const QJsonValue filter = variables.value("filter");
        QCOMPARE(filter["gameDomainName"][0]["value"].toString(), "teardown");
        QCOMPARE(filter["nameStemmed"][0]["value"].toString(), "x\"y");
        const auto item = items.first().toMap();
        QCOMPARE(item.value("dependencies").toStringList(), QStringList{"nexus-4"});
        QVERIFY(!items.last().toMap().value("downloadable").toBool());
        QVERIFY(!QJsonDocument::fromVariant(items).toJson().contains("fixture-only"));
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath("mod.zip");
        QVERIFY(detail::downloadModWithNetwork(network, context, item, options, path).ok);
        QCOMPARE(contents(path), zip);
        QCOMPARE(network.requests.size(), 5);
        QCOMPARE(network.requests.at(3).rawHeader("apikey"), "fixture-only");
        QVERIFY(!network.requests.last().hasRawHeader("apikey"));
    }

    void failureDoesNotReplaceOutput()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath("mod.zip");
        QFile original(path);
        QVERIFY(original.open(QIODevice::WriteOnly));
        original.write("previous");
        original.close();
        FakeNetwork network;
        network.handler = [](const auto& request, const auto&) -> Response {
            if (request.url().path().endsWith("/download-url"))
                return {"{\"data\":\"https://edge.forgecdn.net/file.zip\"}"};
            return {"<html>fixture-only</html>"};
        };
        const QVariantMap item{{"source", "curseforge"}, {"id", "curseforge-8"}, {"sourceId", "8"},
                               {"fileId", 9}, {"downloadable", true}, {"gameSlug", "123"}};
        auto overrideOptions = options;
        overrideOptions["gameSlug"] = 123;
        const auto result = detail::downloadModWithNetwork(network, {}, item, overrideOptions, path);
        QVERIFY(!result.ok);
        QCOMPARE(network.requests.size(), 2);
        QCOMPARE(contents(path), "previous");
        network.handler = [](const auto&, const auto&) { return Response{"fixture-only", 403}; };
        QString error;
        detail::searchModsWithNetwork(network, {}, "curseforge", {}, overrideOptions, &error);
        QVERIFY(!error.isEmpty());
        QVERIFY(!error.contains("fixture-only"));
    }
};

QTEST_GUILESS_MAIN(ModProvidersTests)
#include "mod_providers_tests.moc"
