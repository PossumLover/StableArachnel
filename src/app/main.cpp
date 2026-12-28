#include "wivrn_recenter.h"
#include <QCoreApplication>
#include <QDir>
#include <QFont>
#include <QFontDatabase>
#include <QIcon>
#include <QPixmapCache>
#include <QStandardPaths>
#include <QQmlApplicationEngine>

#include <cstdio>
#include <cstdlib>
#include <QQmlError>
#include <QStyleHints>
#include <QWindow>
#include <QString>
#include <QTimer>
#include <QJsonDocument>
#include <QJsonObject>

#if defined(Q_OS_UNIX)
#include <sys/resource.h>
#endif
#if defined(Q_OS_WIN)
#include <windows.h>
#endif

#if !defined(Q_OS_WIN)
#include <QApplication>
#else
#include <QGuiApplication>
#endif

#include "core/facade/core_controller.h"
#include "core/facade/library_facade.h"
#include "core/facade/install_facade.h"
#include "core/facade/catalog_facade.h"
#include "core/install/cli_install.h"
#include "core/launch/cli_launch.h"
#include "core/util/process_memory.h"
#include "core/settings/settings_store.h"
#include "core/i18n/translation_service.h"
#include "crash_log.h"
#include "deep_link.h"
#include "process_exit.h"
#include "settings_identity.h"
#include "window_frame.h"
#include "snap_layouts_filter.h"

#ifndef QT_QML_MATERIAL_IMPORT_PATH
#define QT_QML_MATERIAL_IMPORT_PATH ""
#endif

namespace {

void configureQmlEngine(QQmlApplicationEngine& engine)
{
    const QString appDir = QCoreApplication::applicationDirPath();
    engine.addImportPath(appDir + QStringLiteral("/qml"));
    engine.addImportPath(appDir + QStringLiteral("/qml_modules"));

    const QByteArray materialPathEnv = qgetenv("QT_QML_MATERIAL_IMPORT_PATH");
    const QString materialPath = materialPathEnv.isEmpty()
        ? QStringLiteral(QT_QML_MATERIAL_IMPORT_PATH)
        : QString::fromLocal8Bit(materialPathEnv);
    if (!materialPath.isEmpty()) {
        const QString resolved = QDir::isAbsolutePath(materialPath)
            ? materialPath
            : (appDir + QLatin1Char('/') + materialPath);
        engine.addImportPath(resolved);
    }
}

void wireEngineLogging(QQmlApplicationEngine& engine, QCoreApplication& app)
{
    QObject::connect(
        &engine,
        &QQmlEngine::warnings,
        &app,
        [](const QList<QQmlError>& errors) {
            for (const QQmlError& error : errors)
                arachnel::logQmlWarning(error.url(), error.line(), error.column(),
                                        error.description());
        });

    QObject::connect(
        &engine,
        &QQmlApplicationEngine::objectCreationFailed,
        &app,
        []() {
            fprintf(stderr, "Failed to load arachnel QML entry point\n");
            fflush(stderr);
            QCoreApplication::exit(1);
        },
        Qt::QueuedConnection);
}

void applyTranslations(QQmlApplicationEngine& engine, QCoreApplication& app)
{
    auto& core = arachnel::core::CoreController::instance();
    auto& translations = arachnel::core::TranslationService::instance();
    translations.setEngine(&engine);
    translations.applyLanguage(core.settings()->uiLanguage());

    QObject::connect(core.settings(), &arachnel::core::SettingsStore::uiLanguageChanged, &app,
                     [&translations, &core]() {
                         translations.applyLanguage(core.settings()->uiLanguage());
                         core.jobs()->refreshLocalizedText();
                     });
}

/** The one-way `--launch` message copies from before v0.3.18 still send. */
void launchFromCli(const QString& gameId)
{
    if (gameId.isEmpty())
        return;
    arachnel::logDiagnostic(QStringLiteral("[cli] launch requested: %1").arg(gameId));
    arachnel::core::CoreController::instance().libraryFacade()->launchGame(gameId);
}

/** One JSON line for whoever ran `--install`/`--launch`; a Windows GUI build first finds its console. */
void printCliAnswer(const QJsonObject& answer)
{
    const QByteArray line = QJsonDocument(answer).toJson(QJsonDocument::Compact);
#if defined(Q_OS_WIN)
    const HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    if ((out == nullptr || out == INVALID_HANDLE_VALUE) && AttachConsole(ATTACH_PARENT_PROCESS)) {
        FILE* reopened = nullptr;
        freopen_s(&reopened, "CONOUT$", "w", stdout);
    }
#endif
    fwrite(line.constData(), 1, size_t(line.size()), stdout);
    fputc('\n', stdout);
    fflush(stdout);
}

/**
 * `--install <gameId or title> [--source <sourceId>]`: ask the running instance to install a
 * catalog game through its real install path and print its one-line JSON answer. Like
 * `--launch` this is never a URL verb; unlike it, nothing starts when Sprout is not running,
 * because the answer could not reach the caller.
 */
int runCliInstall(const arachnel::core::cli_install::Request& request,
                  arachnel::SingleInstanceGuard& guard)
{
    namespace cli = arachnel::core::cli_install;
    QJsonObject result;
    if (request.query.isEmpty())
        result = cli::run(request, {});
    else
        result = cli::interpretReply(guard.requestFromPrimary(cli::encodePayload(request), 30000));
    printCliAnswer(result);
    return cli::exitCode(result);
}

/**
 * Another copy is already running: hand it the `--launch` request or the deep link. Returns
 * this process's exit code, or nullopt when the other copy was closing and this one should
 * start in its place.
 */
std::optional<int> handOffToPrimary(arachnel::SingleInstanceGuard& guard,
                                    const std::optional<arachnel::core::cli_launch::Request>& cliLaunch,
                                    const QString& launchLink)
{
    namespace cli_launch = arachnel::core::cli_launch;
    if (!cliLaunch) {
        const bool handedOff = guard.forwardToPrimary(launchLink);
        // The running copy is closing (it waits up to 5 s for plugin work, then saves).
        // Start once it is gone rather than leave the user with no window.
        if (handedOff || !guard.waitToBecomePrimary(30000))
            return 0;
        return std::nullopt;
    }
    const std::optional<QString> reply =
        guard.requestFromPrimary(cli_launch::encodePayload(*cliLaunch), 30000);
    const bool closing = reply && reply->trimmed() == QStringLiteral("quitting");
    if (reply && !closing) {
        const QJsonObject result = cli_launch::interpretReply(reply);
        printCliAnswer(result);
        return cli_launch::exitCode(result);
    }
    if (guard.waitToBecomePrimary(30000))
        return std::nullopt;
    const QJsonObject result = cli_launch::interpretReply(std::nullopt);
    printCliAnswer(result);
    return cli_launch::exitCode(result);
}

/** `--update <gameId>` / `--verify <gameId>`: run `action` once a cold start has settled. */
void scheduleColdStartCommand(const QStringList& args, const QString& flag,
                              void (arachnel::core::InstallFacade::*action)(const QString&))
{
    const int at = args.indexOf(flag);
    if (at < 0 || at + 1 >= args.size())
        return;
    QTimer::singleShot(12000, [entryId = args.at(at + 1), action]() {
        (arachnel::core::CoreController::instance().installFacade()->*action)(entryId);
    });
}

#if defined(Q_OS_UNIX)
/**
 * Raise RLIMIT_NOFILE to the hard limit.
 *
 * Source plugins open a descriptor per file they write, and a large depot
 * download can hold hundreds at once - a steamidra download of one game was
 * seen holding 499. At the usual 1024 soft limit the process then runs out of
 * descriptors, and because *core* is the one that can no longer open a file,
 * the symptom is that settings, the library and crash reports silently stop
 * being written while the leak itself stays invisible.
 */
void raiseFileDescriptorLimit()
{
    rlimit limit{};
    if (getrlimit(RLIMIT_NOFILE, &limit) != 0)
        return;
    if (limit.rlim_cur >= limit.rlim_max)
        return;
    const rlim_t previous = limit.rlim_cur;
    limit.rlim_cur = limit.rlim_max;
    if (setrlimit(RLIMIT_NOFILE, &limit) == 0) {
        arachnel::logDiagnostic(
            QStringLiteral("Open-file limit raised from %1 to %2")
                .arg(static_cast<qulonglong>(previous))
                .arg(static_cast<qulonglong>(limit.rlim_max)));
    }
}
#endif

#if defined(Q_OS_LINUX)
std::optional<int> runVrHelper(int argc, char** argv)
{
    if (argc != 2)
        return {};
    const QByteArrayView flag(argv[1]);
    const bool forceFloor = flag == "--wivrn-floor-helper";
    if (!forceFloor && flag != "--wivrn-recenter-helper")
        return {};
    QCoreApplication helper(argc, argv);
    return arachnel::core::wivrn::runHelper(forceFloor);
}
#endif

void configureAppearance(QGuiApplication& app)
{
    const QIcon windowIcon = []() {
        QIcon icon;
        for (const int size : {16, 24, 32, 48, 64, 128, 256, 512}) {
            icon.addFile(QStringLiteral(":/icons/%1.png").arg(size), QSize(size, size));
        }
        return icon;
    }();
    if (!windowIcon.isNull())
        app.setWindowIcon(windowIcon);

    // Nunito everywhere: QmlMaterial draws all text from the application font.
    {
        bool loaded = false;
        for (const char* weight : {"Regular", "Medium", "SemiBold", "Bold"}) {
            loaded |= QFontDatabase::addApplicationFont(
                          QStringLiteral(":/fonts/Nunito-%1.ttf").arg(QLatin1String(weight)))
                      >= 0;
        }
        if (loaded) {
            QFont uiFont = QGuiApplication::font();
            uiFont.setFamilies({QStringLiteral("Nunito")});
            QGuiApplication::setFont(uiFont);
        }
    }
}

} // namespace

int main(int argc, char* argv[])
{
#if defined(Q_OS_LINUX)
    if (auto result = runVrHelper(argc, argv))
        return *result;
#endif
#if !defined(Q_OS_WIN)
    QApplication app(argc, argv);
#else
    QGuiApplication app(argc, argv);
#endif

    // Dev/test only: keep every data and config file under Qt's test-mode locations, so a probe
    // run never touches the real library, settings or caches.
    if (qEnvironmentVariableIntValue("ARACHNEL_SANDBOX") > 0)
        QStandardPaths::setTestModeEnabled(true);

    arachnel::configureApplicationIdentity();

    const bool crashDialogMode = arachnel::isCrashDialogMode(argc, argv);

    arachnel::installCrashLogging();
    arachnel::logRunStarted(argc, argv);
#if defined(Q_OS_UNIX)
    raiseFileDescriptorLimit();
#endif

    configureAppearance(app);

    arachnel::core::logMemoryStage(QStringLiteral("startup"));
    arachnel::core::registerCoreTypes();
    if (arachnel::core::memoryStageLogEnabled()) {
        auto* memTimer = new QTimer(&app);
        memTimer->setInterval(2500);
        QObject::connect(memTimer, &QTimer::timeout, &app,
                         []() { arachnel::core::logMemoryStage(QStringLiteral("tick")); });
        memTimer->start();
    }
    QPixmapCache::setCacheLimit(24 * 1024);

    arachnel::SingleInstanceGuard* singleInstance = nullptr;
    if (!crashDialogMode) {
        arachnel::registerGameDeepLinkProtocol();

        singleInstance = new arachnel::SingleInstanceGuard(&app);
        if (const auto install = arachnel::core::cli_install::parseArguments(app.arguments()))
            return runCliInstall(*install, *singleInstance);
        const QString launchLink = arachnel::findDeepLinkArgument(app.arguments());

        // `--launch <gameId or title> [--option <id>]`: launch a library game through the
        // running instance's real launch path, from a shell, and print a one-line JSON
        // answer. It is deliberately NOT a URL verb: arachnel:// links reach this binary
        // from any web page via xdg-open, and a page must not be able to start games. The
        // payload schemes below can only come from this flag or a local process of the same
        // user on the single-instance socket.
        namespace cli_launch = arachnel::core::cli_launch;
        const std::optional<cli_launch::Request> cliLaunch =
            cli_launch::parseArguments(app.arguments());
        if (cliLaunch && cliLaunch->query.isEmpty()) {
            const QJsonObject usage = cli_launch::run(*cliLaunch, {});
            printCliAnswer(usage);
            return cli_launch::exitCode(usage);
        }

        if (!singleInstance->tryBecomePrimary()) {
            if (const std::optional<int> exitNow =
                    handOffToPrimary(*singleInstance, cliLaunch, launchLink))
                return *exitNow;
        }
        singleInstance->setShuttingDownCheck([]() {
            return arachnel::core::CoreController::instance().quitRequested();
        });
        singleInstance->setRequestHandler([](const QString& payload) {
            auto& core = arachnel::core::CoreController::instance();
            if (arachnel::core::cli_launch::isPayload(payload))
                return core.libraryFacade()->answerCliLaunch(payload);
            return core.installFacade()->answerCliInstall(payload);
        });

        // Copies from before v0.3.18 send `--launch` one way, with no answer to wait for.
        static const QString kCliLaunchPrefix = QStringLiteral("arachnel-cli:launch/");
        QObject::connect(singleInstance, &arachnel::SingleInstanceGuard::messageReceived, &app,
                         [](const QString& url) {
                             if (url.startsWith(kCliLaunchPrefix)) {
                                 launchFromCli(url.mid(kCliLaunchPrefix.size()).trimmed());
                                 return;
                             }
                             arachnel::core::CoreController::instance().requestDeepLink(url);
                         });

        if (cliLaunch) {
            // Started cold with --launch: say so, then give the library and plugins time
            // to load. This process goes on as Sprout itself.
            printCliAnswer(cli_launch::startingAnswer(cliLaunch->query));
            // Same decisions as a running copy; nobody reads this answer, so it goes to the log.
            QTimer::singleShot(8000, &app, [payload = cli_launch::encodePayload(*cliLaunch)]() {
                arachnel::core::CoreController::instance().libraryFacade()->answerCliLaunch(payload);
            });
        }

        if (!launchLink.isEmpty())
            arachnel::core::CoreController::instance().requestDeepLink(launchLink);
    }

    int exitCode = 1;
    {
        // Catalog download / snapshot read runs on worker threads while the QML engine below loads.
        if (!crashDialogMode)
            arachnel::core::CoreController::instance().catalogFacade()->startCatalogLoadEarly();
        QQmlApplicationEngine engine;
        configureQmlEngine(engine);
        wireEngineLogging(engine, app);
        QObject::connect(&engine, &QQmlApplicationEngine::objectCreated, &app,
                         [](QObject* object, const QUrl&) {
                             arachnel::configureWindowFrame(qobject_cast<QWindow*>(object));
                         });

        if (crashDialogMode)
            arachnel::core::CoreController::setCrashReporterMode(true);
        if (auto* guiApp = qobject_cast<QGuiApplication*>(&app))
            guiApp->setQuitOnLastWindowClosed(true);
        QObject::connect(&app, &QCoreApplication::aboutToQuit, &app, []() {
            arachnel::markApplicationShuttingDown();
        });

        if (crashDialogMode)
            engine.loadFromModule(QStringLiteral("arachnel"), QStringLiteral("CrashReportWindow"));
        else
            engine.loadFromModule(QStringLiteral("arachnel"), QStringLiteral("Main"));
        arachnel::core::logMemoryStage(QStringLiteral("qml loaded"));

        if (!crashDialogMode) {
            if (!engine.rootObjects().isEmpty()) {
                QObject* root = engine.rootObjects().first();
                arachnel::installSnapLayoutsFilter(qobject_cast<QWindow*>(root),
                                                   root->findChild<QObject*>(QStringLiteral("appTitleBar")));
#if defined(Q_OS_WIN)
                // A minimized launcher is not being looked at: hand its idle pages (the catalog
                // rows, decoded covers, QML caches) back to the OS. They fault back in on demand.
                if (auto* window = qobject_cast<QWindow*>(root)) {
                    QObject::connect(window, &QWindow::visibilityChanged, window,
                                     [window](QWindow::Visibility visibility) {
                                         if (visibility != QWindow::Minimized)
                                             return;
                                         QTimer::singleShot(3000, window, [window]() {
                                             if (window->visibility() == QWindow::Minimized) {
                                                 SetProcessWorkingSetSize(GetCurrentProcess(),
                                                                          static_cast<SIZE_T>(-1),
                                                                          static_cast<SIZE_T>(-1));
                                             }
                                         });
                                     });
                }
#endif
            }
            applyTranslations(engine, app);
            QTimer::singleShot(0, &app, []() { arachnel::startHangWatchdog(); });
            // `--verify` is the game page's "Verify files", for scripted testing of the
            // download plugin.
            const QStringList args = app.arguments();
            scheduleColdStartCommand(args, QStringLiteral("--update"),
                                     &arachnel::core::InstallFacade::updateCatalogEntry);
            scheduleColdStartCommand(args, QStringLiteral("--verify"),
                                     &arachnel::core::InstallFacade::verifyGameFiles);
        }

        exitCode = app.exec();

        // Tear down QML while Core is still alive, then shut Core down.
        arachnel::markApplicationShuttingDown();
        const QList<QObject*> roots = engine.rootObjects();
        for (QObject* root : roots)
            delete root;
        engine.clearComponentCache();

        if (!crashDialogMode)
            arachnel::core::CoreController::instance().prepareShutdown();

        // Then leave without unwinding the QQmlEngine. prepareShutdown() has already
        // flushed jobs, settings and library, stopped the sessions and unloaded the
        // plugins, but ~QQmlEngine reliably aborts with "free(): invalid size" inside
        // libQt6Qml, tearing down QML objects whose native plugin code is already gone -
        // ordering the teardown alone did not fix it. Every close was a crash (and, with
        // core dumps armed, a 294 MB core). This is the only way out of main().
        arachnel::logRunFinished(exitCode);
        arachnel::leaveProcess(exitCode);
    }
}
