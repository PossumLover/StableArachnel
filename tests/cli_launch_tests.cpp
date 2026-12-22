// `--launch` CLI verb: which library game, which launch option, and the one-line answer a
// caller (a person or a local model driving Sprout from a shell) gets back instead of a
// dialog it cannot see.

#include "cli_launch.h"
#include "launch_controller.h"
#include "plugin_host.h"
#include "proton_manager.h"
#include "settings_store.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

using namespace arachnel::core;

namespace {

struct FakeSprout
{
    QVector<cli_launch::Game> games;
    QHash<QString, QVector<cli_launch::Option>> options;
    QHash<QString, QString> savedOptions;
    QHash<QString, QString> activeJobs;
    QString runningGameId;
    bool launchPending = false;

    QList<QPair<QString, QString>> launched;

    cli_launch::Hooks hooks()
    {
        cli_launch::Hooks h;
        h.games = [this]() { return games; };
        h.runningGameId = [this]() { return runningGameId; };
        h.launchPending = [this]() { return launchPending; };
        h.activeJobId = [this](const QString& id) { return activeJobs.value(id); };
        h.options = [this](const QString& id) { return options.value(id); };
        h.savedOptionId = [this](const QString& id) { return savedOptions.value(id); };
        h.launch = [this](const QString& id, const QString& option) { launched.append({id, option}); };
        return h;
    }
};

QVector<cli_launch::Option> twoOptions()
{
    return {{QStringLiteral("default"), QStringLiteral("Rise (Recommended)"),
             QStringLiteral("game.exe"), {}, true},
            {QStringLiteral("opengl"), QStringLiteral("Rise (Compatibility)"),
             QStringLiteral("game.exe"), {QStringLiteral("--rendering-driver"), QStringLiteral("opengl3")},
             false}};
}

QString status(const QJsonObject& result)
{
    return result.value(QStringLiteral("status")).toString();
}

} // namespace

class CliLaunchTests : public QObject
{
    Q_OBJECT

private slots:
    void controllerMarkerSelection();
    void controllerMissingExecutable();
    void controllerSessionEnd();
#ifdef Q_OS_LINUX
    void controllerUbisoftArguments_data();
    void controllerUbisoftArguments();
    void controllerPrefixCrashHeadline();
#endif
    void parsesArguments();
    void payloadRoundTrips();
    void launchesById();
    void launchesByExactTitle();
    void listsMatchesForPartialTitle();
    void reportsNoMatch();
    void reportsNotInstalled();
    void reportsDownloading();
    void reportsAlreadyRunning();
    void reportsAnotherGameRunning();
    void reportsLaunchPending();
    void listsOptionsInsteadOfAskingOnScreen();
    void launchesChosenOption();
    void rejectsUnknownOption();
    void savedOptionNeedsNoChoice();
    void singleOptionNeedsNoChoice();
    void usageForEmptyQuery();
    void exitCodes_data();
    void exitCodes();
    void interpretsPrimaryReply();
};

void CliLaunchTests::controllerMarkerSelection()
{
    QStandardPaths::setTestModeEnabled(true);
    QTemporaryDir install;
    QVERIFY(install.isValid());
    LibraryGame game;
    game.id = "marker-game";
    game.installPath = install.path();
    const QString exe = install.filePath("Game.exe");
    QFile executable(exe);
    QVERIFY(executable.open(QIODevice::WriteOnly));
    executable.close();

    QJsonObject selected{{"id", "store"}, {"executable", exe},
                         {"arguments", QJsonArray{"steam://rungameid/1"}}};
    // ODD: a stale path hides a valid executable in the same marker entry.
    QJsonObject stale = selected;
    stale.insert("path", install.filePath("missing.exe"));
    QFile marker(install.filePath(".arachnel-steamidra"));
    QVERIFY(marker.open(QIODevice::WriteOnly));
    marker.write(QJsonDocument(QJsonObject{{"launchOptions", QJsonArray{
        stale, selected, QJsonObject{{"id", "plain"}, {"path", exe}}}}}).toJson());
    marker.close();

    LibraryModel library;
    library.setGames({game});
    PluginHost plugins;
    QStringList notices;
    LaunchController::Hooks hooks;
    hooks.notice = [&](const QString& notice) { notices.append(notice); };
    LaunchController controller(&library, nullptr, &plugins, nullptr, nullptr, hooks);
    QSignalSpy picker(&controller, &LaunchController::launchOptionSelectionRequested);
    controller.launchGame(game.id);
    QCOMPARE(picker.size(), 1);
    QCOMPARE(picker.first().first().toString(), game.id);
    const auto options = picker.first().last().value<QVector<GameLaunchOption>>();
    QCOMPARE(options.size(), 2);
    QCOMPARE(options.first().id, "store");
    QCOMPARE(options.last().id, "plain");
    QVERIFY(!controller.launchPending());

    controller.launchGame(game.id, "store");
    QVERIFY(controller.launchPending());
    QTRY_VERIFY(!controller.launchPending());
    const QString reason = "Game files are missing or incomplete - reinstall from the catalog. "
                           "Steam Store launch is not used.";
    QCOMPARE(notices, QStringList{reason});
    QVERIFY(controller.launchLogText(game.id).split('\n').contains(reason));
}

void CliLaunchTests::controllerMissingExecutable()
{
    QStandardPaths::setTestModeEnabled(true);
    QTemporaryDir install;
    QVERIFY(install.isValid());
    LibraryGame game;
    game.id = "empty-install";
    game.title = "Empty";
    game.installPath = install.path();
    LibraryModel library;
    library.setGames({game});
    PluginHost plugins;
    SettingsStore settings;
    QStringList notices;
    LaunchController::Hooks hooks;
    hooks.notice = [&](const QString& notice) { notices.append(notice); };
    LaunchController controller(&library, &settings, &plugins, nullptr, nullptr, hooks);
    QSignalSpy ended(&controller, &LaunchController::launchSessionEnded);
    QCOMPARE(controller.launchLogHeadline(game.id), "Online Fix: not installed");
    controller.launchGame(game.id);
    QTRY_VERIFY(!controller.launchPending());
    QCOMPARE(notices, QStringList{"Executable not found for Empty"});
    const auto lines = controller.launchLogText(game.id).split('\n');
#ifdef Q_OS_LINUX
    QVERIFY(lines.contains("Could not resolve a launch command (missing Proton or game executable)."));
#else
    QVERIFY(lines.contains(QStringLiteral("[Launch target] ") + notices.first()));
#endif
    QVERIFY(ended.isEmpty());
}

void CliLaunchTests::controllerSessionEnd()
{
    QStandardPaths::setTestModeEnabled(true);
    QTemporaryDir install;
    QVERIFY(install.isValid());
    LibraryGame game;
    game.id = "session-end";
    game.installPath = install.path();
#ifdef Q_OS_WIN
    const QString program = QDir(qEnvironmentVariable("SystemRoot")).filePath("System32/ping.exe");
    game.executableOverride = install.filePath("game.exe");
    game.launchArgs = "-n 10 127.0.0.1";
#else
    const QString program = QStandardPaths::findExecutable("sleep");
    game.executableOverride = install.filePath("game");
    game.launchArgs = "10";
#endif
    QVERIFY(QFile::copy(program, game.executableOverride));
    LibraryModel library;
    library.setGames({game});
    PluginHost plugins;
    SettingsStore settings;
    LaunchController controller(&library, &settings, &plugins, nullptr, nullptr, {});
    QSignalSpy changed(&controller, &LaunchController::runningGameChanged);
    QSignalSpy ended(&controller, &LaunchController::launchSessionEnded);
    controller.launchGame(game.id);
    QTRY_VERIFY(controller.gameRunning());
    QCOMPARE(controller.launchLogHeadline(game.id), "Running · Online Fix: not installed");
    controller.stopRunningGame();
    QCOMPARE(changed.size(), 2);
    QCOMPARE(ended.size(), 1);
    QCOMPARE(ended.first()[0].toString(), game.id);
    QVERIFY(ended.first()[2].toBool());
    const QString seconds = QString::number(ended.first()[1].toLongLong() / 1000.0, 'f', 1);
    QCOMPARE(controller.launchLogHeadline(game.id),
             QStringLiteral("Exited after %1 s · Online Fix: not installed").arg(seconds));
    QVERIFY(controller.launchLogText(game.id).split('\n').contains("Stopped by the user"));
}

#ifdef Q_OS_LINUX
void CliLaunchTests::controllerUbisoftArguments_data()
{
    QTest::addColumn<QStringList>("optionArgs");
    QTest::newRow("append") << QStringList{"-windowed"};
    QTest::newRow("already-present") << QStringList{"-windowed", "-uplay_steam_mode"};
}

void CliLaunchTests::controllerUbisoftArguments()
{
    QFETCH(QStringList, optionArgs);
    QStandardPaths::setTestModeEnabled(true);
    QTemporaryDir install;
    QVERIFY(install.isValid());
    QFile loader(install.filePath("uplay.dll"));
    QVERIFY(loader.open(QIODevice::WriteOnly));
    loader.close();
    QFile executable(install.filePath("game"));
    QVERIFY(executable.open(QIODevice::WriteOnly));
    executable.close();

    GameLaunchOption option;
    option.id = "native";
    option.executable = executable.fileName();
    option.arguments = optionArgs;
    LibraryGame game;
    game.id = "ubisoft-arguments";
    game.installPath = install.path();
    game.launchOptions = {option};
    LibraryModel library;
    library.setGames({game});
    PluginHost plugins;
    SettingsStore settings;
    LaunchController controller(&library, &settings, &plugins, nullptr, nullptr, {});
    controller.launchGame(game.id, option.id);
    QTRY_VERIFY(!controller.launchPending());
    const auto lines = controller.launchLogText(game.id).split('\n');
    QVERIFY(lines.contains("Ubisoft game detected - applied launcher-less Steam mode"));
    QVERIFY(lines.contains("Args: -windowed -uplay_steam_mode"));
}

void CliLaunchTests::controllerPrefixCrashHeadline()
{
    QStandardPaths::setTestModeEnabled(true);
    ProtonManager protons;
    QTemporaryDir prefix(protons.compatDataRoot() + "/headline-XXXXXX");
    QVERIFY(prefix.isValid());
    SettingsStore settings;
    LaunchController controller(nullptr, &settings, nullptr, &protons, nullptr, {});
    const QString gameId = QFileInfo(prefix.path()).fileName();
    QVERIFY(controller.launchLogText(gameId).split('\n')
                .contains("Player.log: not found under Proton prefix yet"));
    QFile player(prefix.filePath("output_log.txt"));
    QVERIFY(player.open(QIODevice::WriteOnly));
    player.write("FATAL ERROR");
    player.close();
    QVERIFY(controller.launchLogHeadline(gameId).endsWith("Player.log has a crash"));
    QVERIFY(controller.launchLogText(gameId).contains(
        QStringLiteral("--- Player.log (%1) ---\nFATAL ERROR").arg(player.fileName())));
}
#endif

void CliLaunchTests::parsesArguments()
{
    QVERIFY(!cli_launch::parseArguments({QStringLiteral("sprout"), QStringLiteral("--install"),
                                         QStringLiteral("x")}));
    const auto plain = cli_launch::parseArguments(
        {QStringLiteral("sprout"), QStringLiteral("--launch"), QStringLiteral("steam-1")});
    QVERIFY(plain);
    QCOMPARE(plain->query, QStringLiteral("steam-1"));
    QVERIFY(plain->optionId.isEmpty());

    const auto withOption = cli_launch::parseArguments(
        {QStringLiteral("sprout"), QStringLiteral("--launch"), QStringLiteral("steam-1"),
         QStringLiteral("--option"), QStringLiteral("opengl")});
    QVERIFY(withOption);
    QCOMPARE(withOption->optionId, QStringLiteral("opengl"));

    const auto missing =
        cli_launch::parseArguments({QStringLiteral("sprout"), QStringLiteral("--launch")});
    QVERIFY(missing);
    QVERIFY(missing->query.isEmpty());
}

void CliLaunchTests::payloadRoundTrips()
{
    const cli_launch::Request request{QStringLiteral("Tom & Jerry: \"Special\"\nEdition"),
                                      QStringLiteral("opt/1")};
    const QString payload = cli_launch::encodePayload(request);
    QVERIFY(cli_launch::isPayload(payload));
    QVERIFY(!payload.contains(QLatin1Char('\n')));
    // The old one-way `arachnel-cli:launch/<id>` message is a different payload.
    QVERIFY(!cli_launch::isPayload(QStringLiteral("arachnel-cli:launch/steam-1")));

    const auto decoded = cli_launch::decodePayload(payload);
    QVERIFY(decoded);
    QCOMPARE(decoded->query, request.query);
    QCOMPARE(decoded->optionId, request.optionId);
    QVERIFY(!cli_launch::decodePayload(QStringLiteral("arachnel-cli:install/{}")));
}

void CliLaunchTests::launchesById()
{
    FakeSprout sprout;
    sprout.games = {{QStringLiteral("steam-1"), QStringLiteral("The Witness"), true}};
    const QJsonObject result = cli_launch::run({QStringLiteral("steam-1"), {}}, sprout.hooks());

    QCOMPARE(status(result), QStringLiteral("started"));
    QCOMPARE(result.value(QStringLiteral("gameId")).toString(), QStringLiteral("steam-1"));
    QCOMPARE(result.value(QStringLiteral("title")).toString(), QStringLiteral("The Witness"));
    QCOMPARE(sprout.launched, (QList<QPair<QString, QString>>{{"steam-1", {}}}));
}

void CliLaunchTests::launchesByExactTitle()
{
    FakeSprout sprout;
    sprout.games = {{QStringLiteral("a"), QStringLiteral("The Case of the Golden Idol"), true},
                    {QStringLiteral("b"), QStringLiteral("The Rise of the Golden Idol"), true}};
    const QJsonObject result =
        cli_launch::run({QStringLiteral("the case of the golden idol"), {}}, sprout.hooks());
    QCOMPARE(status(result), QStringLiteral("started"));
    QCOMPARE(sprout.launched.first().first, QStringLiteral("a"));
}

void CliLaunchTests::listsMatchesForPartialTitle()
{
    FakeSprout sprout;
    sprout.games = {{QStringLiteral("a"), QStringLiteral("The Case of the Golden Idol"), true},
                    {QStringLiteral("b"), QStringLiteral("The Rise of the Golden Idol"), true}};
    const QJsonObject result = cli_launch::run({QStringLiteral("golden idol"), {}}, sprout.hooks());
    QCOMPARE(status(result), QStringLiteral("matches"));
    QCOMPARE(result.value(QStringLiteral("matches")).toArray().size(), 2);
    QVERIFY(sprout.launched.isEmpty());
}

void CliLaunchTests::reportsNoMatch()
{
    FakeSprout sprout;
    sprout.games = {{QStringLiteral("a"), QStringLiteral("Celeste"), true}};
    const QJsonObject result = cli_launch::run({QStringLiteral("doom"), {}}, sprout.hooks());
    QCOMPARE(status(result), QStringLiteral("not_found"));
}

void CliLaunchTests::reportsNotInstalled()
{
    FakeSprout sprout;
    sprout.games = {{QStringLiteral("a"), QStringLiteral("Celeste"), false}};
    const QJsonObject result = cli_launch::run({QStringLiteral("a"), {}}, sprout.hooks());
    QCOMPARE(status(result), QStringLiteral("not_installed"));
    QVERIFY(sprout.launched.isEmpty());
}

void CliLaunchTests::reportsDownloading()
{
    FakeSprout sprout;
    sprout.games = {{QStringLiteral("a"), QStringLiteral("Celeste"), true}};
    sprout.activeJobs.insert(QStringLiteral("a"), QStringLiteral("job-7"));
    const QJsonObject result = cli_launch::run({QStringLiteral("a"), {}}, sprout.hooks());
    QCOMPARE(status(result), QStringLiteral("busy"));
    QCOMPARE(result.value(QStringLiteral("jobId")).toString(), QStringLiteral("job-7"));
    QVERIFY(sprout.launched.isEmpty());
}

void CliLaunchTests::reportsAlreadyRunning()
{
    FakeSprout sprout;
    sprout.games = {{QStringLiteral("a"), QStringLiteral("Celeste"), true}};
    sprout.runningGameId = QStringLiteral("a");
    const QJsonObject result = cli_launch::run({QStringLiteral("a"), {}}, sprout.hooks());
    QCOMPARE(status(result), QStringLiteral("running"));
    QVERIFY(sprout.launched.isEmpty());
}

void CliLaunchTests::reportsAnotherGameRunning()
{
    FakeSprout sprout;
    sprout.games = {{QStringLiteral("a"), QStringLiteral("Celeste"), true},
                    {QStringLiteral("b"), QStringLiteral("The Witness"), true}};
    sprout.runningGameId = QStringLiteral("b");
    const QJsonObject result = cli_launch::run({QStringLiteral("a"), {}}, sprout.hooks());
    QCOMPARE(status(result), QStringLiteral("busy"));
    QCOMPARE(result.value(QStringLiteral("runningGameId")).toString(), QStringLiteral("b"));
    QVERIFY(result.value(QStringLiteral("message")).toString().contains(QStringLiteral("The Witness")));
    QVERIFY(sprout.launched.isEmpty());
}

void CliLaunchTests::reportsLaunchPending()
{
    FakeSprout sprout;
    sprout.games = {{QStringLiteral("a"), QStringLiteral("Celeste"), true}};
    sprout.launchPending = true;
    const QJsonObject result = cli_launch::run({QStringLiteral("a"), {}}, sprout.hooks());
    QCOMPARE(status(result), QStringLiteral("busy"));
    QVERIFY(sprout.launched.isEmpty());
}

void CliLaunchTests::listsOptionsInsteadOfAskingOnScreen()
{
    FakeSprout sprout;
    sprout.games = {{QStringLiteral("rise"), QStringLiteral("The Rise of the Golden Idol"), true}};
    sprout.options.insert(QStringLiteral("rise"), twoOptions());
    const QJsonObject result = cli_launch::run({QStringLiteral("rise"), {}}, sprout.hooks());

    QCOMPARE(status(result), QStringLiteral("options"));
    QCOMPARE(cli_launch::exitCode(result), 3);
    const QJsonArray options = result.value(QStringLiteral("options")).toArray();
    QCOMPARE(options.size(), 2);
    const QJsonObject second = options.at(1).toObject();
    QCOMPARE(second.value(QStringLiteral("id")).toString(), QStringLiteral("opengl"));
    QCOMPARE(second.value(QStringLiteral("title")).toString(), QStringLiteral("Rise (Compatibility)"));
    QCOMPARE(second.value(QStringLiteral("arguments")).toString(),
             QStringLiteral("--rendering-driver opengl3"));
    QCOMPARE(options.at(0).toObject().value(QStringLiteral("default")).toBool(), true);
    // Nothing reaches the launch path, so no picker opens on a screen nobody is watching.
    QVERIFY(sprout.launched.isEmpty());
}

void CliLaunchTests::launchesChosenOption()
{
    FakeSprout sprout;
    sprout.games = {{QStringLiteral("rise"), QStringLiteral("Rise"), true}};
    sprout.options.insert(QStringLiteral("rise"), twoOptions());
    const QJsonObject result =
        cli_launch::run({QStringLiteral("rise"), QStringLiteral("opengl")}, sprout.hooks());
    QCOMPARE(status(result), QStringLiteral("started"));
    QCOMPARE(result.value(QStringLiteral("optionId")).toString(), QStringLiteral("opengl"));
    QCOMPARE(sprout.launched, (QList<QPair<QString, QString>>{{"rise", "opengl"}}));
}

void CliLaunchTests::rejectsUnknownOption()
{
    FakeSprout sprout;
    sprout.games = {{QStringLiteral("rise"), QStringLiteral("Rise"), true}};
    sprout.options.insert(QStringLiteral("rise"), twoOptions());
    const QJsonObject result =
        cli_launch::run({QStringLiteral("rise"), QStringLiteral("vulkan")}, sprout.hooks());
    QCOMPARE(status(result), QStringLiteral("options"));
    QVERIFY(result.value(QStringLiteral("message")).toString().contains(QStringLiteral("vulkan")));
    QVERIFY(sprout.launched.isEmpty());
}

void CliLaunchTests::savedOptionNeedsNoChoice()
{
    FakeSprout sprout;
    sprout.games = {{QStringLiteral("rise"), QStringLiteral("Rise"), true}};
    sprout.options.insert(QStringLiteral("rise"), twoOptions());
    sprout.savedOptions.insert(QStringLiteral("rise"), QStringLiteral("opengl"));
    const QJsonObject result = cli_launch::run({QStringLiteral("rise"), {}}, sprout.hooks());
    QCOMPARE(status(result), QStringLiteral("started"));
    // The launch path applies the saved option itself, as Play does.
    QCOMPARE(sprout.launched, (QList<QPair<QString, QString>>{{"rise", {}}}));
}

void CliLaunchTests::singleOptionNeedsNoChoice()
{
    FakeSprout sprout;
    sprout.games = {{QStringLiteral("a"), QStringLiteral("Celeste"), true}};
    sprout.options.insert(QStringLiteral("a"), {twoOptions().first()});
    const QJsonObject result = cli_launch::run({QStringLiteral("a"), {}}, sprout.hooks());
    QCOMPARE(status(result), QStringLiteral("started"));
}

void CliLaunchTests::usageForEmptyQuery()
{
    FakeSprout sprout;
    QCOMPARE(status(cli_launch::run({QStringLiteral(" "), {}}, sprout.hooks())),
             QStringLiteral("usage"));
}

void CliLaunchTests::exitCodes_data()
{
    QTest::addColumn<QString>("status");
    QTest::addColumn<int>("code");
    QTest::newRow("started") << QStringLiteral("started") << 0;
    QTest::newRow("starting") << QStringLiteral("starting") << 0;
    QTest::newRow("error") << QStringLiteral("error") << 1;
    QTest::newRow("not_running") << QStringLiteral("not_running") << 1;
    QTest::newRow("usage") << QStringLiteral("usage") << 2;
    QTest::newRow("matches") << QStringLiteral("matches") << 3;
    QTest::newRow("options") << QStringLiteral("options") << 3;
    QTest::newRow("not_found") << QStringLiteral("not_found") << 4;
    QTest::newRow("not_installed") << QStringLiteral("not_installed") << 5;
    QTest::newRow("running") << QStringLiteral("running") << 6;
    QTest::newRow("busy") << QStringLiteral("busy") << 8;
}

void CliLaunchTests::exitCodes()
{
    QFETCH(QString, status);
    QFETCH(int, code);
    QJsonObject result;
    result.insert(QStringLiteral("status"), status);
    QCOMPARE(cli_launch::exitCode(result), code);
}

void CliLaunchTests::interpretsPrimaryReply()
{
    // An older Sprout answers a request it does not know with "ok" and never launches.
    QCOMPARE(status(cli_launch::interpretReply(QStringLiteral("ok"))), QStringLiteral("error"));
    QCOMPARE(status(cli_launch::interpretReply(QStringLiteral("{\"status\":\"started\"}"))),
             QStringLiteral("started"));
}

QTEST_GUILESS_MAIN(CliLaunchTests)
#include "cli_launch_tests.moc"
