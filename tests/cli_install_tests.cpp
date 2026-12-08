// `--install` CLI verb: catalog lookup, the outcomes a caller (a person or a local
// model driving Sprout from a shell) gets back, and the single-instance round trip.

#include "cli_install.h"
#include "deep_link.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtConcurrent>
#include <QtTest>

#include <optional>

using namespace arachnel::core;

namespace {

struct FakeSprout
{
    QVector<cli_install::CatalogRow> rows;
    QHash<QString, cli_install::CatalogRow> deepRows;
    QSet<QString> installed;
    QHash<QString, QStringList> installedDlc;
    QHash<QString, QString> activeJobs;
    QHash<QString, QVector<cli_install::Offer>> offers;
    QHash<QString, std::optional<QVector<cli_install::Addon>>> addonLists;
    QString blockingChoice;
    bool catalogLoading = false;

    QStringList openedPages;
    QList<QPair<QString, QString>> started;
    QList<QStringList> startedDlc;
    QList<QPair<QString, QStringList>> addedDlc;
    QString nextJobId = QStringLiteral("job-1");

    cli_install::Hooks hooks()
    {
        cli_install::Hooks h;
        h.catalogRows = [this]() { return rows; };
        h.findEntry = [this](const QString& id) -> std::optional<cli_install::CatalogRow> {
            for (const auto& row : rows)
                if (row.id == id)
                    return row;
            if (deepRows.contains(id))
                return deepRows.value(id);
            return std::nullopt;
        };
        h.catalogLoading = [this]() { return catalogLoading; };
        h.isInstalled = [this](const QString& id) { return installed.contains(id); };
        h.activeJobId = [this](const QString& id) { return activeJobs.value(id); };
        h.offers = [this](const QString& id) { return offers.value(id); };
        h.addons = [this](const QString& id) -> std::optional<QVector<cli_install::Addon>> {
            return addonLists.contains(id) ? addonLists.value(id)
                                           : std::optional<QVector<cli_install::Addon>>(
                                                 QVector<cli_install::Addon>{});
        };
        h.installedDlc = [this](const QString& id) { return installedDlc.value(id); };
        h.addDlc = [this](const QString& id, const QStringList& dlc) {
            addedDlc.append({id, dlc});
            return nextJobId;
        };
        h.blockingChoice = [this]() { return blockingChoice; };
        h.openGamePage = [this](const QString& id) { openedPages.append(id); };
        h.startInstall = [this](const QString& id, const QString& source,
                                const QStringList& dlc) {
            started.append({id, source});
            startedDlc.append(dlc);
            return nextJobId;
        };
        return h;
    }
};

QVector<cli_install::Addon> twoDlc()
{
    return {{QStringLiteral("steam-11"), QStringLiteral("Soundtrack")},
            {QStringLiteral("steam-12"), QStringLiteral("Art Book")}};
}

cli_install::Offer offer(const QString& entryId, const QString& sourceId, const QString& name)
{
    return {entryId, sourceId, name, QStringLiteral("10 GB")};
}

} // namespace

class CliInstallTests : public QObject
{
    Q_OBJECT

private slots:
    void parsesArguments();
    void payloadRoundTrips();
    void startsInstallById();
    void startsInstallByExactTitle();
    void listsMatchesForPartialTitle();
    void listsMatchesForDuplicateTitles();
    void reportsNoMatch();
    void reportsBusyWhileCatalogLoads();
    void reportsAlreadyInstalled();
    void installedGameListsItsDlc();
    void installedGameSaysDlcListIsLoading();
    void addsDlcToInstalledGame_data();
    void addsDlcToInstalledGame();
    void installedGameAlreadyHasDlc();
    void installedGameRejectsUnknownDlc();
    void installedGameWaitsForDlcList();
    void reportsRunningDownload();
    void asksForSourceWhenSeveralOffers();
    void installsFromChosenSource();
    void rejectsUnknownSource();
    void singleOfferUsesItsSource();
    void opensGamePageWhenUiWouldAsk_data();
    void opensGamePageWhenUiWouldAsk();
    void reportsBusyWhileAddonsLoad();
    void listsDlcInsteadOfOpeningThePage();
    void installsChosenDlc_data();
    void installsChosenDlc();
    void rejectsUnknownDlc();
    void installsGameWithoutDlc_data();
    void installsGameWithoutDlc();
    void reportsStartFailure();
    void usageForEmptyQuery();
    void exitCodes_data();
    void exitCodes();
    void interpretsPrimaryReply();
    void singleInstanceRoundTrip();
};

void CliInstallTests::parsesArguments()
{
    QVERIFY(!cli_install::parseArguments({QStringLiteral("sprout"), QStringLiteral("--launch"),
                                          QStringLiteral("x")}));

    const auto plain = cli_install::parseArguments(
        {QStringLiteral("sprout"), QStringLiteral("--install"), QStringLiteral("Hollow Knight")});
    QVERIFY(plain);
    QCOMPARE(plain->query, QStringLiteral("Hollow Knight"));
    QVERIFY(plain->sourceId.isEmpty());

    const auto withSource = cli_install::parseArguments(
        {QStringLiteral("sprout"), QStringLiteral("--install"), QStringLiteral("game-1"),
         QStringLiteral("--source"), QStringLiteral("fitgirl")});
    QVERIFY(withSource);
    QCOMPARE(withSource->query, QStringLiteral("game-1"));
    QCOMPARE(withSource->sourceId, QStringLiteral("fitgirl"));

    const auto withDlc = cli_install::parseArguments(
        {QStringLiteral("sprout"), QStringLiteral("--install"), QStringLiteral("game-1"),
         QStringLiteral("--dlc"), QStringLiteral("steam-11,steam-12")});
    QVERIFY(withDlc);
    QCOMPARE(withDlc->dlc, QStringLiteral("steam-11,steam-12"));
    QVERIFY(withDlc->sourceId.isEmpty());

    const auto missing = cli_install::parseArguments(
        {QStringLiteral("sprout"), QStringLiteral("--install")});
    QVERIFY(missing);
    QVERIFY(missing->query.isEmpty());
}

void CliInstallTests::payloadRoundTrips()
{
    const cli_install::Request request{QStringLiteral("Tom & Jerry: \"Special\"\nEdition"),
                                       QStringLiteral("src/1"), QStringLiteral("all")};
    const QString payload = cli_install::encodePayload(request);
    QVERIFY(payload.startsWith(QStringLiteral("arachnel-cli:install/")));
    QVERIFY(!payload.contains(QLatin1Char('\n')));

    const auto decoded = cli_install::decodePayload(payload);
    QVERIFY(decoded);
    QCOMPARE(decoded->query, request.query);
    QCOMPARE(decoded->sourceId, request.sourceId);
    QCOMPARE(decoded->dlc, request.dlc);

    QVERIFY(!cli_install::decodePayload(QStringLiteral("arachnel://game/x")));
    QVERIFY(!cli_install::decodePayload(QStringLiteral("arachnel-cli:install/not json")));
}

void CliInstallTests::startsInstallById()
{
    FakeSprout sprout;
    sprout.rows = {{QStringLiteral("game-1"), QStringLiteral("Hollow Knight")}};
    const QJsonObject result = cli_install::run({QStringLiteral("game-1"), {}}, sprout.hooks());

    QCOMPARE(result.value(QStringLiteral("status")).toString(), QStringLiteral("started"));
    QCOMPARE(result.value(QStringLiteral("jobId")).toString(), QStringLiteral("job-1"));
    QCOMPARE(result.value(QStringLiteral("entryId")).toString(), QStringLiteral("game-1"));
    QCOMPARE(result.value(QStringLiteral("title")).toString(), QStringLiteral("Hollow Knight"));
    QCOMPARE(sprout.started.size(), 1);
    QCOMPARE(sprout.started.first().first, QStringLiteral("game-1"));
    QVERIFY(sprout.openedPages.isEmpty());
}

void CliInstallTests::startsInstallByExactTitle()
{
    FakeSprout sprout;
    sprout.rows = {{QStringLiteral("w3"), QStringLiteral("The Witcher 3: Wild Hunt")},
                   {QStringLiteral("w3-goty"), QStringLiteral("The Witcher 3: Wild Hunt GOTY")}};
    // Case, punctuation and spacing do not matter; the longer title is not a second match.
    const QJsonObject result =
        cli_install::run({QStringLiteral("the witcher 3 wild hunt"), {}}, sprout.hooks());

    QCOMPARE(result.value(QStringLiteral("status")).toString(), QStringLiteral("started"));
    QCOMPARE(result.value(QStringLiteral("entryId")).toString(), QStringLiteral("w3"));
}

void CliInstallTests::listsMatchesForPartialTitle()
{
    FakeSprout sprout;
    sprout.rows = {{QStringLiteral("p1"), QStringLiteral("Portal")},
                   {QStringLiteral("p2"), QStringLiteral("Portal 2")},
                   {QStringLiteral("x"), QStringLiteral("Unrelated")}};
    const QJsonObject result = cli_install::run({QStringLiteral("orta"), {}}, sprout.hooks());

    QCOMPARE(result.value(QStringLiteral("status")).toString(), QStringLiteral("matches"));
    const QJsonArray matches = result.value(QStringLiteral("matches")).toArray();
    QCOMPARE(matches.size(), 2);
    QCOMPARE(matches.at(0).toObject().value(QStringLiteral("id")).toString(), QStringLiteral("p1"));
    QCOMPARE(matches.at(0).toObject().value(QStringLiteral("title")).toString(),
             QStringLiteral("Portal"));
    QVERIFY(sprout.started.isEmpty());

    // Even a single partial match is only offered, never installed.
    const QJsonObject single = cli_install::run({QStringLiteral("unrel"), {}}, sprout.hooks());
    QCOMPARE(single.value(QStringLiteral("status")).toString(), QStringLiteral("matches"));
    QCOMPARE(single.value(QStringLiteral("matches")).toArray().size(), 1);
    QVERIFY(sprout.started.isEmpty());
}

void CliInstallTests::listsMatchesForDuplicateTitles()
{
    FakeSprout sprout;
    sprout.rows = {{QStringLiteral("a"), QStringLiteral("Doom")},
                   {QStringLiteral("b"), QStringLiteral("DOOM")}};
    const QJsonObject result = cli_install::run({QStringLiteral("doom"), {}}, sprout.hooks());
    QCOMPARE(result.value(QStringLiteral("status")).toString(), QStringLiteral("matches"));
    QCOMPARE(result.value(QStringLiteral("matches")).toArray().size(), 2);
    QVERIFY(sprout.started.isEmpty());
}

void CliInstallTests::reportsNoMatch()
{
    FakeSprout sprout;
    sprout.rows = {{QStringLiteral("p1"), QStringLiteral("Portal")}};
    const QJsonObject result = cli_install::run({QStringLiteral("Celeste"), {}}, sprout.hooks());
    QCOMPARE(result.value(QStringLiteral("status")).toString(), QStringLiteral("not_found"));
    QVERIFY(!result.value(QStringLiteral("message")).toString().isEmpty());
}

void CliInstallTests::reportsBusyWhileCatalogLoads()
{
    FakeSprout sprout;
    sprout.catalogLoading = true;
    const QJsonObject result = cli_install::run({QStringLiteral("Celeste"), {}}, sprout.hooks());
    QCOMPARE(result.value(QStringLiteral("status")).toString(), QStringLiteral("busy"));
}

void CliInstallTests::reportsAlreadyInstalled()
{
    FakeSprout sprout;
    sprout.rows = {{QStringLiteral("p1"), QStringLiteral("Portal")}};
    sprout.installed.insert(QStringLiteral("p1"));
    const QJsonObject result = cli_install::run({QStringLiteral("Portal"), {}}, sprout.hooks());
    QCOMPARE(result.value(QStringLiteral("status")).toString(), QStringLiteral("installed"));
    QCOMPARE(result.value(QStringLiteral("entryId")).toString(), QStringLiteral("p1"));
    QVERIFY(sprout.started.isEmpty());
}

void CliInstallTests::installedGameListsItsDlc()
{
    FakeSprout sprout;
    sprout.rows = {{QStringLiteral("g"), QStringLiteral("Game")}};
    sprout.installed.insert(QStringLiteral("g"));
    sprout.addonLists.insert(QStringLiteral("g"), twoDlc());
    sprout.installedDlc.insert(QStringLiteral("g"), {QStringLiteral("steam-12")});
    const QJsonObject result = cli_install::run({QStringLiteral("g"), {}}, sprout.hooks());

    QCOMPARE(result.value(QStringLiteral("status")).toString(), QStringLiteral("installed"));
    const QJsonArray addons = result.value(QStringLiteral("addons")).toArray();
    QCOMPARE(addons.size(), 2);
    QCOMPARE(addons.at(0).toObject().value(QStringLiteral("installed")).toBool(), false);
    QCOMPARE(addons.at(1).toObject().value(QStringLiteral("installed")).toBool(), true);
    QVERIFY(!result.contains(QStringLiteral("addonsLoading")));
    QVERIFY(sprout.addedDlc.isEmpty());
}

// "Not fetched yet" must not read like "no DLC": the first ask after a restart only starts
// the lookup, and a caller that trusted a bare `installed` would think there is none.
void CliInstallTests::installedGameSaysDlcListIsLoading()
{
    FakeSprout sprout;
    sprout.rows = {{QStringLiteral("g"), QStringLiteral("Game")}};
    sprout.installed.insert(QStringLiteral("g"));
    sprout.addonLists.insert(QStringLiteral("g"), std::nullopt);
    const QJsonObject result = cli_install::run({QStringLiteral("g"), {}}, sprout.hooks());

    QCOMPARE(result.value(QStringLiteral("status")).toString(), QStringLiteral("installed"));
    QCOMPARE(cli_install::exitCode(result), 5);
    QCOMPARE(result.value(QStringLiteral("addonsLoading")).toBool(), true);
    QVERIFY(!result.contains(QStringLiteral("addons")));
    QVERIFY(result.value(QStringLiteral("message")).toString().contains(QStringLiteral("loading")));

    // A game with no DLC says neither.
    sprout.addonLists.insert(QStringLiteral("g"), QVector<cli_install::Addon>{});
    const QJsonObject none = cli_install::run({QStringLiteral("g"), {}}, sprout.hooks());
    QVERIFY(!none.contains(QStringLiteral("addonsLoading")));
    QVERIFY(!none.contains(QStringLiteral("addons")));
}

void CliInstallTests::addsDlcToInstalledGame_data()
{
    QTest::addColumn<QString>("dlc");
    QTest::addColumn<QStringList>("added");
    QTest::newRow("all skips what is there") << QStringLiteral("all") << QStringList{"steam-11"};
    QTest::newRow("one id") << QStringLiteral("steam-11") << QStringList{"steam-11"};
    QTest::newRow("installed one listed too") << QStringLiteral("steam-12,steam-11")
                                              << QStringList{"steam-11"};
}

void CliInstallTests::addsDlcToInstalledGame()
{
    QFETCH(QString, dlc);
    QFETCH(QStringList, added);
    FakeSprout sprout;
    sprout.rows = {{QStringLiteral("g"), QStringLiteral("Game")}};
    sprout.installed.insert(QStringLiteral("g"));
    sprout.addonLists.insert(QStringLiteral("g"), twoDlc());
    sprout.installedDlc.insert(QStringLiteral("g"), {QStringLiteral("steam-12")});
    const QJsonObject result = cli_install::run({QStringLiteral("g"), {}, dlc}, sprout.hooks());

    QCOMPARE(result.value(QStringLiteral("status")).toString(), QStringLiteral("started"));
    QCOMPARE(result.value(QStringLiteral("jobId")).toString(), QStringLiteral("job-1"));
    QStringList reported;
    for (const QJsonValue& id : result.value(QStringLiteral("dlc")).toArray())
        reported.append(id.toString());
    QCOMPARE(reported, added);
    QCOMPARE(sprout.addedDlc.size(), 1);
    QCOMPARE(sprout.addedDlc.first().first, QStringLiteral("g"));
    QCOMPARE(sprout.addedDlc.first().second, added);
    // Adding DLC never reinstalls the base game through the fresh-install path.
    QVERIFY(sprout.started.isEmpty());
}

void CliInstallTests::installedGameAlreadyHasDlc()
{
    FakeSprout sprout;
    sprout.rows = {{QStringLiteral("g"), QStringLiteral("Game")}};
    sprout.installed.insert(QStringLiteral("g"));
    sprout.addonLists.insert(QStringLiteral("g"), twoDlc());
    sprout.installedDlc.insert(QStringLiteral("g"), {QStringLiteral("steam-11"), QStringLiteral("steam-12")});
    for (const QString& dlc : {QStringLiteral("all"), QStringLiteral("steam-11"), QStringLiteral("none")}) {
        const QJsonObject result = cli_install::run({QStringLiteral("g"), {}, dlc}, sprout.hooks());
        QCOMPARE(result.value(QStringLiteral("status")).toString(), QStringLiteral("installed"));
    }
    QVERIFY(sprout.addedDlc.isEmpty());
}

void CliInstallTests::installedGameRejectsUnknownDlc()
{
    FakeSprout sprout;
    sprout.rows = {{QStringLiteral("g"), QStringLiteral("Game")}};
    sprout.installed.insert(QStringLiteral("g"));
    sprout.addonLists.insert(QStringLiteral("g"), twoDlc());
    const QJsonObject result =
        cli_install::run({QStringLiteral("g"), {}, QStringLiteral("steam-99")}, sprout.hooks());
    QCOMPARE(result.value(QStringLiteral("status")).toString(), QStringLiteral("addons"));
    QVERIFY(sprout.addedDlc.isEmpty());
}

void CliInstallTests::installedGameWaitsForDlcList()
{
    FakeSprout sprout;
    sprout.rows = {{QStringLiteral("g"), QStringLiteral("Game")}};
    sprout.installed.insert(QStringLiteral("g"));
    sprout.addonLists.insert(QStringLiteral("g"), std::nullopt);
    const QJsonObject result =
        cli_install::run({QStringLiteral("g"), {}, QStringLiteral("all")}, sprout.hooks());
    QCOMPARE(result.value(QStringLiteral("status")).toString(), QStringLiteral("busy"));
    QVERIFY(sprout.addedDlc.isEmpty());
}

void CliInstallTests::reportsRunningDownload()
{
    FakeSprout sprout;
    sprout.rows = {{QStringLiteral("p1"), QStringLiteral("Portal")}};
    sprout.activeJobs.insert(QStringLiteral("p1"), QStringLiteral("job-7"));
    const QJsonObject result = cli_install::run({QStringLiteral("p1"), {}}, sprout.hooks());
    QCOMPARE(result.value(QStringLiteral("status")).toString(), QStringLiteral("downloading"));
    QCOMPARE(result.value(QStringLiteral("jobId")).toString(), QStringLiteral("job-7"));
    QVERIFY(sprout.started.isEmpty());
}

void CliInstallTests::asksForSourceWhenSeveralOffers()
{
    FakeSprout sprout;
    sprout.rows = {{QStringLiteral("g"), QStringLiteral("Game")}};
    sprout.offers.insert(QStringLiteral("g"),
                         {offer(QStringLiteral("g"), QStringLiteral("s1"), QStringLiteral("One")),
                          offer(QStringLiteral("g-2"), QStringLiteral("s2"), QStringLiteral("Two"))});
    const QJsonObject result = cli_install::run({QStringLiteral("g"), {}}, sprout.hooks());

    QCOMPARE(result.value(QStringLiteral("status")).toString(), QStringLiteral("sources"));
    const QJsonArray sources = result.value(QStringLiteral("sources")).toArray();
    QCOMPARE(sources.size(), 2);
    QCOMPARE(sources.at(1).toObject().value(QStringLiteral("sourceId")).toString(),
             QStringLiteral("s2"));
    QCOMPARE(sources.at(1).toObject().value(QStringLiteral("sourceName")).toString(),
             QStringLiteral("Two"));
    QCOMPARE(sources.at(1).toObject().value(QStringLiteral("sizeLabel")).toString(),
             QStringLiteral("10 GB"));
    QVERIFY(sprout.started.isEmpty());
}

void CliInstallTests::installsFromChosenSource()
{
    FakeSprout sprout;
    sprout.rows = {{QStringLiteral("g"), QStringLiteral("Game")}};
    sprout.offers.insert(QStringLiteral("g"),
                         {offer(QStringLiteral("g"), QStringLiteral("s1"), QStringLiteral("One")),
                          offer(QStringLiteral("g-2"), QStringLiteral("s2"), QStringLiteral("Two"))});
    // The chosen offer's own DLC list decides, not the showcase row's.
    sprout.addonLists.insert(QStringLiteral("g"), twoDlc());
    const QJsonObject result =
        cli_install::run({QStringLiteral("g"), QStringLiteral("s2")}, sprout.hooks());

    QCOMPARE(result.value(QStringLiteral("status")).toString(), QStringLiteral("started"));
    QCOMPARE(result.value(QStringLiteral("sourceId")).toString(), QStringLiteral("s2"));
    QCOMPARE(sprout.started.size(), 1);
    // Like the details page: the game's id plus the chosen source.
    QCOMPARE(sprout.started.first().first, QStringLiteral("g"));
    QCOMPARE(sprout.started.first().second, QStringLiteral("s2"));
}

void CliInstallTests::rejectsUnknownSource()
{
    FakeSprout sprout;
    sprout.rows = {{QStringLiteral("g"), QStringLiteral("Game")}};
    sprout.offers.insert(QStringLiteral("g"),
                         {offer(QStringLiteral("g"), QStringLiteral("s1"), QStringLiteral("One"))});
    const QJsonObject result =
        cli_install::run({QStringLiteral("g"), QStringLiteral("nope")}, sprout.hooks());
    QCOMPARE(result.value(QStringLiteral("status")).toString(), QStringLiteral("sources"));
    QCOMPARE(result.value(QStringLiteral("sources")).toArray().size(), 1);
    QVERIFY(sprout.started.isEmpty());
}

void CliInstallTests::singleOfferUsesItsSource()
{
    FakeSprout sprout;
    sprout.rows = {{QStringLiteral("g"), QStringLiteral("Game")}};
    sprout.offers.insert(QStringLiteral("g"),
                         {offer(QStringLiteral("g"), QStringLiteral("s1"), QStringLiteral("One"))});
    const QJsonObject result = cli_install::run({QStringLiteral("g"), {}}, sprout.hooks());
    QCOMPARE(result.value(QStringLiteral("status")).toString(), QStringLiteral("started"));
    QCOMPARE(sprout.started.first().second, QStringLiteral("s1"));
}

void CliInstallTests::opensGamePageWhenUiWouldAsk_data()
{
    QTest::addColumn<QString>("blocking");
    QTest::newRow("several libraries") << QStringLiteral("library");
    QTest::newRow("proton missing") << QStringLiteral("proton");
}

void CliInstallTests::opensGamePageWhenUiWouldAsk()
{
    QFETCH(QString, blocking);

    FakeSprout sprout;
    sprout.rows = {{QStringLiteral("g"), QStringLiteral("Game")}};
    sprout.blockingChoice = blocking;
    const QJsonObject result = cli_install::run({QStringLiteral("g"), {}}, sprout.hooks());

    QCOMPARE(result.value(QStringLiteral("status")).toString(), QStringLiteral("needs_choice"));
    QCOMPARE(result.value(QStringLiteral("reason")).toString(), blocking);
    QCOMPARE(sprout.openedPages, QStringList{QStringLiteral("g")});
    QVERIFY(sprout.started.isEmpty());
}

void CliInstallTests::reportsBusyWhileAddonsLoad()
{
    FakeSprout sprout;
    sprout.rows = {{QStringLiteral("g"), QStringLiteral("Game")}};
    sprout.addonLists.insert(QStringLiteral("g"), std::nullopt);
    const QJsonObject result = cli_install::run({QStringLiteral("g"), {}}, sprout.hooks());
    QCOMPARE(result.value(QStringLiteral("status")).toString(), QStringLiteral("busy"));
    QVERIFY(sprout.started.isEmpty());
}

void CliInstallTests::listsDlcInsteadOfOpeningThePage()
{
    FakeSprout sprout;
    sprout.rows = {{QStringLiteral("g"), QStringLiteral("Game")}};
    sprout.addonLists.insert(QStringLiteral("g"), twoDlc());
    const QJsonObject result = cli_install::run({QStringLiteral("g"), {}}, sprout.hooks());

    QCOMPARE(result.value(QStringLiteral("status")).toString(), QStringLiteral("addons"));
    QCOMPARE(cli_install::exitCode(result), 3);
    const QJsonArray addons = result.value(QStringLiteral("addons")).toArray();
    QCOMPARE(addons.size(), 2);
    QCOMPARE(addons.at(0).toObject().value(QStringLiteral("id")).toString(), QStringLiteral("steam-11"));
    QCOMPARE(addons.at(0).toObject().value(QStringLiteral("title")).toString(), QStringLiteral("Soundtrack"));
    // A caller in a shell answers with --dlc; no dialog waits for someone at the screen.
    QVERIFY(sprout.openedPages.isEmpty());
    QVERIFY(sprout.started.isEmpty());
}

void CliInstallTests::installsChosenDlc_data()
{
    QTest::addColumn<QString>("dlc");
    QTest::addColumn<QStringList>("expected");
    QTest::newRow("all") << QStringLiteral("all") << QStringList{"steam-11", "steam-12"};
    QTest::newRow("none") << QStringLiteral("none") << QStringList{};
    QTest::newRow("one id") << QStringLiteral("steam-12") << QStringList{"steam-12"};
    QTest::newRow("ids with spaces") << QStringLiteral(" steam-12 , steam-11 ")
                                     << QStringList{"steam-12", "steam-11"};
    QTest::newRow("case of all") << QStringLiteral("ALL") << QStringList{"steam-11", "steam-12"};
}

void CliInstallTests::installsChosenDlc()
{
    QFETCH(QString, dlc);
    QFETCH(QStringList, expected);
    FakeSprout sprout;
    sprout.rows = {{QStringLiteral("g"), QStringLiteral("Game")}};
    sprout.addonLists.insert(QStringLiteral("g"), twoDlc());
    const QJsonObject result = cli_install::run({QStringLiteral("g"), {}, dlc}, sprout.hooks());

    QCOMPARE(result.value(QStringLiteral("status")).toString(), QStringLiteral("started"));
    QCOMPARE(sprout.startedDlc, QList<QStringList>{expected});
    QStringList reported;
    for (const QJsonValue& id : result.value(QStringLiteral("dlc")).toArray())
        reported.append(id.toString());
    QCOMPARE(reported, expected);
    QVERIFY(sprout.openedPages.isEmpty());
}

void CliInstallTests::rejectsUnknownDlc()
{
    FakeSprout sprout;
    sprout.rows = {{QStringLiteral("g"), QStringLiteral("Game")}};
    sprout.addonLists.insert(QStringLiteral("g"), twoDlc());
    const QJsonObject result =
        cli_install::run({QStringLiteral("g"), {}, QStringLiteral("steam-11,steam-99")}, sprout.hooks());

    QCOMPARE(result.value(QStringLiteral("status")).toString(), QStringLiteral("addons"));
    QVERIFY(result.value(QStringLiteral("message")).toString().contains(QStringLiteral("steam-99")));
    QCOMPARE(result.value(QStringLiteral("addons")).toArray().size(), 2);
    QVERIFY(sprout.started.isEmpty());
}

void CliInstallTests::installsGameWithoutDlc_data()
{
    QTest::addColumn<QString>("dlc");
    QTest::newRow("no flag") << QString();
    QTest::newRow("all") << QStringLiteral("all");
    QTest::newRow("none") << QStringLiteral("none");
}

void CliInstallTests::installsGameWithoutDlc()
{
    QFETCH(QString, dlc);
    FakeSprout sprout;
    sprout.rows = {{QStringLiteral("g"), QStringLiteral("Game")}};
    const QJsonObject result = cli_install::run({QStringLiteral("g"), {}, dlc}, sprout.hooks());
    QCOMPARE(result.value(QStringLiteral("status")).toString(), QStringLiteral("started"));
    QCOMPARE(sprout.startedDlc, QList<QStringList>{QStringList{}});
}

void CliInstallTests::reportsStartFailure()
{
    FakeSprout sprout;
    sprout.rows = {{QStringLiteral("g"), QStringLiteral("Game")}};
    sprout.nextJobId.clear();
    const QJsonObject result = cli_install::run({QStringLiteral("g"), {}}, sprout.hooks());
    QCOMPARE(result.value(QStringLiteral("status")).toString(), QStringLiteral("error"));
    QCOMPARE(sprout.started.size(), 1);
}

void CliInstallTests::usageForEmptyQuery()
{
    FakeSprout sprout;
    const QJsonObject result = cli_install::run({QStringLiteral("  "), {}}, sprout.hooks());
    QCOMPARE(result.value(QStringLiteral("status")).toString(), QStringLiteral("usage"));
}

void CliInstallTests::exitCodes_data()
{
    QTest::addColumn<QString>("status");
    QTest::addColumn<int>("code");
    QTest::newRow("started") << QStringLiteral("started") << 0;
    QTest::newRow("error") << QStringLiteral("error") << 1;
    QTest::newRow("not_running") << QStringLiteral("not_running") << 1;
    QTest::newRow("usage") << QStringLiteral("usage") << 2;
    QTest::newRow("matches") << QStringLiteral("matches") << 3;
    QTest::newRow("sources") << QStringLiteral("sources") << 3;
    QTest::newRow("addons") << QStringLiteral("addons") << 3;
    QTest::newRow("not_found") << QStringLiteral("not_found") << 4;
    QTest::newRow("installed") << QStringLiteral("installed") << 5;
    QTest::newRow("downloading") << QStringLiteral("downloading") << 6;
    QTest::newRow("needs_choice") << QStringLiteral("needs_choice") << 7;
    QTest::newRow("busy") << QStringLiteral("busy") << 8;
}

void CliInstallTests::exitCodes()
{
    QFETCH(QString, status);
    QFETCH(int, code);
    QJsonObject result;
    result.insert(QStringLiteral("status"), status);
    QCOMPARE(cli_install::exitCode(result), code);
}

void CliInstallTests::interpretsPrimaryReply()
{
    QCOMPARE(cli_install::interpretReply(std::nullopt).value(QStringLiteral("status")).toString(),
             QStringLiteral("not_running"));
    // An older Sprout answers every message with "ok" and never runs the install.
    QCOMPARE(cli_install::interpretReply(QStringLiteral("ok"))
                 .value(QStringLiteral("status")).toString(),
             QStringLiteral("error"));
    QCOMPARE(cli_install::interpretReply(QStringLiteral("quitting"))
                 .value(QStringLiteral("status")).toString(),
             QStringLiteral("not_running"));
    const QJsonObject started = cli_install::interpretReply(
        QStringLiteral("{\"status\":\"started\",\"jobId\":\"j\"}"));
    QCOMPARE(started.value(QStringLiteral("jobId")).toString(), QStringLiteral("j"));
}

void CliInstallTests::singleInstanceRoundTrip()
{
    qputenv("ARACHNEL_INSTANCE",
            QStringLiteral("cli-install-test-%1").arg(QCoreApplication::applicationPid()).toUtf8());

    arachnel::SingleInstanceGuard primary;
    QVERIFY(primary.tryBecomePrimary());
    QStringList received;
    connect(&primary, &arachnel::SingleInstanceGuard::messageReceived, this,
            [&received](const QString& payload) { received.append(payload); });
    primary.setRequestHandler([](const QString& payload) -> QString {
        const auto request = cli_install::decodePayload(payload);
        if (!request)
            return {};
        QJsonObject reply;
        reply.insert(QStringLiteral("status"), QStringLiteral("started"));
        reply.insert(QStringLiteral("jobId"), request->query + QStringLiteral("-job"));
        return QString::fromUtf8(QJsonDocument(reply).toJson(QJsonDocument::Compact));
    });

    // The sender blocks on the socket, so it runs off the thread serving the primary.
    QFuture<std::optional<QString>> answer = QtConcurrent::run([]() {
        arachnel::SingleInstanceGuard secondary;
        return secondary.requestFromPrimary(
            cli_install::encodePayload({QStringLiteral("game-9"), {}}), 5000);
    });
    QTRY_VERIFY_WITH_TIMEOUT(answer.isFinished(), 8000);
    const std::optional<QString> reply = answer.result();
    QVERIFY(reply);
    const QJsonObject result = cli_install::interpretReply(reply);
    QCOMPARE(result.value(QStringLiteral("status")).toString(), QStringLiteral("started"));
    QCOMPARE(result.value(QStringLiteral("jobId")).toString(), QStringLiteral("game-9-job"));
    // A handled request is answered, not also re-emitted as a deep link.
    QVERIFY(received.isEmpty());

    // Payloads the handler does not take still reach the deep-link path.
    QFuture<bool> forwarded = QtConcurrent::run([]() {
        arachnel::SingleInstanceGuard secondary;
        return secondary.forwardToPrimary(QStringLiteral("arachnel://game/abc"));
    });
    QTRY_VERIFY_WITH_TIMEOUT(forwarded.isFinished(), 8000);
    QVERIFY(forwarded.result());
    QTRY_COMPARE(received, QStringList{QStringLiteral("arachnel://game/abc")});

    qputenv("ARACHNEL_INSTANCE", "cli-install-test-nobody-listening");
    arachnel::SingleInstanceGuard lonely;
    QVERIFY(!lonely.requestFromPrimary(QStringLiteral("x"), 500));
    qunsetenv("ARACHNEL_INSTANCE");
}

QTEST_GUILESS_MAIN(CliInstallTests)
#include "cli_install_tests.moc"
