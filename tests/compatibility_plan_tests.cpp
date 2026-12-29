#include "compatibility_plan.h"
#include "catalog_types.h"

#include <QtTest>

using namespace arachnel::core;

class CompatibilityPlanTests : public QObject
{
    Q_OBJECT

private slots:
    void choose_data()
    {
        QTest::addColumn<QVariantMap>("details");
        QTest::addColumn<QString>("appId");
        QTest::addColumn<QString>("platform");
        QTest::addColumn<QJsonObject>("results");
        QTest::addColumn<QString>("target");
        QTest::addColumn<QString>("reason");
        QTest::addColumn<QString>("report");

        const QVariantMap fresh{
            {"compatibilityMode", "original"},
            {"windowsExecutable", true},
            {"windowsBits", 64},
            {"steamApiPaths", QStringList{"bin/steam_api64.dll"}},
        };
        auto row = [](const char* name, const QVariantMap& details, QString target, QString reason,
                      QJsonObject results = {}, QString appId = "42", QString platform = "windows",
                      QString report = {}) {
            QTest::newRow(name) << details << appId << platform << results << target << reason << report;
        };

        row("fresh-missing-metadata", fresh, "uc-online2", "api");
        auto multiplayer = fresh;
        multiplayer["playModeMask"] = kPlayModeCoop;
        row("fresh-coop", multiplayer, "uc-online2", "api");
        multiplayer["playModeMask"] = kPlayModeSingle | kPlayModeCoop;
        row("fresh-mixed", multiplayer, "uc-online2", "api");
        multiplayer["playModeMask"] = kPlayModeMulti;
        row("fresh-multiplayer", multiplayer, "uc-online2", "api");

        auto single = fresh;
        single["playModeMask"] = kPlayModeSingle;
        single["multiplayerComponents"] = QStringList{"Steamworks"};
        row("single-steamworks", single, "offline", "single");
        auto network = single;
        network["multiplayerComponents"] = QStringList{"Steamworks", "EOS"};
        row("other-network-service", network, "uc-online2", "api");
        network = single;
        network["photonComponents"] = QStringList{"PhotonUnityNetworking"};
        row("photon", network, "uc-online2", "api");
        network = single;
        network["onlineFixRelevant"] = true;
        row("online-fix-relevant", network, "offline", "single");

        auto package = fresh;
        package["onlineFixCanToggle"] = true;
        row("fresh-api-before-package", package, "uc-online2", "api");
        auto bundled = package;
        bundled["compatibilityMode"] = "online-fix";
        row("active-package-before-first-launch", bundled, "uc-online2", "api");
        row("worked-package-before-api", bundled, "online-fix", "personal",
            {{"windows/42/online-fix", "worked"}});
        row("failed-api-falls-back-to-package", bundled, "online-fix", "package",
            {{"windows/42/uc-online2", "failed"}});
        bundled["compatibilityMode"] = "offline";
        row("keep-offline-with-package", bundled, "offline", "keep");
        auto singlePackage = single;
        singlePackage["onlineFixCanToggle"] = true;
        singlePackage["onlineFixRelevant"] = true;
        singlePackage["compatibilityMode"] = "online-fix";
        row("single-before-package", singlePackage, "offline", "single");
        singlePackage["steamApiPaths"] = QStringList{"steam_api64.dll", "Plugins/steam_api64.dll"};
        row("ambiguous-single", singlePackage, "online-fix", "package");
        singlePackage["adjacentSteamApi"] = true;
        row("single-with-unity-copy", singlePackage, "offline", "single");
        singlePackage["playModeMask"] = kPlayModeSingle | kPlayModeCoop;
        row("mixed-with-adjacent-copy", singlePackage, "uc-online2", "api");
        singlePackage.remove("adjacentSteamApi");
        row("mixed-ambiguous-with-package", singlePackage, "online-fix", "package");
        auto noApi = fresh;
        noApi.remove("steamApiPaths");
        row("missing-api", noApi, "original", "fallback");
        auto ambiguous = fresh;
        ambiguous["steamApiPaths"] = QStringList{"a/steam_api64.dll", "b/steam_api64.dll"};
        row("ambiguous-api", ambiguous, "original", "fallback");
        auto offline = fresh;
        offline["compatibilityMode"] = "offline";
        row("existing-offline-missing-metadata", offline, "offline", "keep");

        auto current = package;
        current["compatibilityMode"] = "online-fix";
        const QJsonObject worked{{"windows/42/original", "worked"},
                                 {"windows/42/uc-online2", "worked"},
                                 {"windows/42/online-fix", "worked"}};
        row("current-success-first", current, "online-fix", "personal", worked);
        row("original-success-before-package", package, "original", "personal", worked);
        row("api-success-before-package", package, "uc-online2", "personal",
            {{"windows/42/uc-online2", "worked"}, {"windows/42/online-fix", "worked"}});
        row("ignore-unavailable-successes", noApi, "original", "fallback",
            {{"windows/42/uc-online2", "worked"}, {"windows/42/online-fix", "worked"}});
        row("offline-success-not-fresh-default", fresh, "uc-online2", "api",
            {{"windows/42/offline", "worked"}});
        row("unrelated-results", fresh, "uc-online2", "api",
            {{"linux/42/original", "worked"}, {"windows/43/uc-online2", "failed"}});
        row("failed-offline", single, "uc-online2", "api", {{"windows/42/offline", "failed"}});
        row("failed-package", package, "uc-online2", "api", {{"windows/42/online-fix", "failed"}});
        row("failed-api", fresh, "original", "fallback", {{"windows/42/uc-online2", "failed"}});
        row("all-failed", current, "online-fix", "exhausted",
            {{"windows/42/online-fix", "failed"}, {"windows/42/uc-online2", "failed"},
             {"windows/42/original", "failed"}});

        row("windows-joined", package, "uc-online2", "report", {}, "3883570", "windows", "joined");
        row("windows-servers", single, "uc-online2", "report", {}, "1203620", "windows", "servers");
        row("flock-windows", package, "uc-online2", "report", {}, "3618030", "windows", "flock-around");
        row("flock-linux", package, "uc-online2", "report", {}, "3618030", "linux", "flock-around");
        row("flock-personal-failure", package, "online-fix", "package",
            {{"linux/3618030/uc-online2", "failed"}}, "3618030", "linux", "flock-around");
        row("linux-no-report", package, "uc-online2", "api", {}, "3883570", "linux");
        auto x86 = package;
        x86["windowsBits"] = 32;
        x86["steamApiPaths"] = QStringList{"bin/steam_api.dll"};
        row("windows-x86-no-report", x86, "uc-online2", "api", {}, "3883570");
        row("flock-x86-no-report", x86, "uc-online2", "api", {}, "3618030", "windows");
        row("personal-before-report", package, "original", "personal",
            {{"windows/3883570/original", "worked"}}, "3883570", "windows", "joined");
        row("failed-report-mode", package, "online-fix", "package",
            {{"windows/1203620/uc-online2", "failed"}}, "1203620", "windows", "servers");
        row("report-without-api", noApi, "original", "fallback", {}, "3883570", "windows", "joined");

        row("invalid-id", fresh, {}, {}, {}, "invalid");
        row("zero-id", fresh, {}, {}, {}, "0");
        auto missing = fresh;
        missing.remove("windowsExecutable");
        row("missing-executable", missing, {}, {});
        missing = fresh;
        missing["installUnavailable"] = true;
        row("unavailable-install", missing, {}, {}, worked);
        auto external = fresh;
        external["compatibilityMode"] = "refix-online";
        row("refix", external, {}, {}, worked);
        external = fresh;
        external["unsteamEnabled"] = true;
        row("unsteam", external, {}, {}, worked);
    }

    void choose()
    {
        QFETCH(QVariantMap, details);
        QFETCH(QString, appId);
        QFETCH(QString, platform);
        QFETCH(QJsonObject, results);

        const auto plan = chooseCompatibility(details, appId, platform, results);
        QTEST(plan.target, "target");
        QTEST(plan.reason, "reason");
        QTEST(plan.report, "report");
    }
};

QTEST_APPLESS_MAIN(CompatibilityPlanTests)
#include "compatibility_plan_tests.moc"
