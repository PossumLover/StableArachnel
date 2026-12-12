// Runtime setup for Windows games on Linux, with a fake Proton and fake downloads.
// Part of core_flow_tests (the class is declared in core_flow_tests.h).
#include "core_flow_tests.h"

#ifdef Q_OS_LINUX
#include "fake_network.h"
#include "runtime_container_manager.h"
#include "runtime_dependency_service.h"

#include <QElapsedTimer>
#include <QThread>

#include <atomic>
#include <memory>

namespace {

const QString kX64Url = QStringLiteral("https://aka.ms/vs/17/release/vc_redist.x64.exe");
const QString kX86Url = QStringLiteral("https://aka.ms/vs/17/release/vc_redist.x86.exe");
const QString kSilent = QStringLiteral(" /install /quiet /norestart");

// Called as `proton run <installer> <args>`. Logs the call, then does what FAKE_RESULT says.
const char kFakeProton[] = R"sh(#!/bin/sh
name=$(basename "$2")
pfx="$STEAM_COMPAT_DATA_PATH/pfx/drive_c/windows"
case "$2" in *" "*) echo "space in path: $2" >> "$FAKE_LOG";; esac
shift 2
echo "$name${*:+ $*}" >> "$FAKE_LOG"
crt() {
    mkdir -p "$pfx/$1"
    for dll in vcruntime140 msvcp140 msvcp140_1; do head -c 50000 /dev/zero > "$pfx/$1/$dll.dll"; done
}
case "$FAKE_RESULT" in
works)
    case "$name" in
    vc_redist.x64.exe) crt system32;;
    vc_redist.x86.exe) crt syswow64;;
    oalinst.exe) mkdir -p "$pfx/system32"; echo dll > "$pfx/system32/OpenAL32.dll";;
    esac;;
fails) exit 5;;
hangs) exec sleep 60;;
esac
)sh";

bool writeTestFile(const QString& anyPath, const QByteArray& data)
{
    const QString path = QDir::cleanPath(anyPath);
    QFile file(path);
    return QDir().mkpath(QFileInfo(path).path()) && file.open(QIODevice::WriteOnly)
        && file.write(data) == data.size();
}

} // namespace

// A home folder of its own, so neither Steam nor Sprout data of the machine is seen.
struct CoreFlowTests::RuntimeFixture
{
    struct Outcome {
        bool ok = false;
        QString error;
        QStringList urls;
    };

    RuntimeFixture()
    {
        qputenv("HOME", home.path().toUtf8());
        request.gameId = QStringLiteral("runtime-game");
        request.cancelled = std::make_shared<std::atomic_bool>(false);
        request.protonExecutable = home.filePath("proton");
        ready = home.isValid() && writeTestFile(request.protonExecutable, kFakeProton)
            && QFile::setPermissions(request.protonExecutable,
                                     QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        request.environment = QProcessEnvironment::systemEnvironment();
        request.environment.insert("STEAM_COMPAT_DATA_PATH",
                                   containers.containerRootForGame(request.gameId));
        request.environment.insert("FAKE_LOG", home.filePath("runs.txt"));
        setResult("works");
    }
    ~RuntimeFixture() { qputenv("HOME", oldHome); }

    void setResult(const QString& result) { request.environment.insert("FAKE_RESULT", result); }

    QStringList runs() const
    {
        QFile log(home.filePath("runs.txt"));
        return log.open(QIODevice::ReadOnly)
            ? QString::fromUtf8(log.readAll()).split('\n', Qt::SkipEmptyParts) : QStringList();
    }
    QString windowsFile(const QString& path) const
    {
        return containers.prefixDirForGame(request.gameId) + "/drive_c/windows/" + path;
    }
    bool addCrt(const QString& folder, int size) const
    {
        for (const char* dll : {"vcruntime140", "msvcp140", "msvcp140_1"}) {
            if (!writeTestFile(windowsFile(folder + '/' + dll + ".dll"), QByteArray(size, 'x')))
                return false;
        }
        return true;
    }
    // Steam's shared installers, at their real location ("Steamworks Shared" has a space).
    bool addSteamInstaller(const QString& folder, const QString& exe, const QByteArray& args) const
    {
        const QString shared = home.filePath(".steam/steam/steamapps/common/Steamworks Shared/");
        const QString dir = "_CommonRedist/" + folder + '/';
        const QByteArray script = "\"InstallScript\"\n{\n\"Run Process\"\n{\n\"x\"\n{\n"
            "\"HasRunKey\" \"HKEY_LOCAL_MACHINE\\\\Software\\\\Valve\\\\Steam\\\\Apps\\\\CommonRedist\\\\x\"\n"
            "\"process 1\" \"%INSTALLDIR%\\\\" + QString(dir + exe).replace('/', "\\\\").toUtf8()
            + "\"\n\"command 1\" \"" + args + "\"\n}\n}\n}\n";
        return writeTestFile(shared + dir + exe, "MZ")
            && writeTestFile(shared + dir + "installscript.vdf", script);
    }
    bool isMarked(const QString& depotId) const
    {
        return containers.isDepotInstalledForGame(request.gameId, depotId);
    }

    // The service blocks on the network, so like the app this uses a thread of its own.
    template <typename Work>
    QStringList onWorker(Work work)
    {
        QStringList urls;
        std::unique_ptr<QThread> thread(QThread::create([&] {
            RuntimeDependencyService service;
            auto* network = new FakeNetwork;
            network->setParent(&service);
            network->handler = [&](const QNetworkRequest& req, const QByteArray&) {
                return Response{req.url().host() == "api.steamcmd.net" ? steamInfo : download};
            };
            service.m_network = network;
            work(service);
            for (const QNetworkRequest& req : network->requests)
                urls.append(req.url().toString());
        }));
        thread->start();
        thread->wait();
        return urls;
    }
    Outcome install(const QString& depotId, const QString& os = QStringLiteral("windows"))
    {
        Outcome out;
        out.urls = onWorker([&](RuntimeDependencyService& service) {
            out.ok = service.installDepotIntoContainer({depotId, "Runtime " + depotId, os}, request,
                                                       {}, &out.error);
        });
        return out;
    }
    // What a game launch does.
    RuntimeEnsureResult ensure(const QStringList& depotIds)
    {
        QJsonObject depots;
        for (const QString& id : depotIds)
            depots.insert(id, QJsonObject{{"sharedinstall", "1"}, {"depotfromapp", "228980"}});
        steamInfo = QJsonDocument(QJsonObject{{"data", QJsonObject{{"10", QJsonObject{{"depots", depots}}}}}})
                        .toJson();
        request.steamAppId = "10";
        RuntimeEnsureResult result;
        onWorker([&](RuntimeDependencyService& service) { result = service.ensureInstalled(request); });
        return result;
    }

    const QByteArray oldHome = qgetenv("HOME");
    QTemporaryDir home;
    RuntimeContainerManager containers;
    RuntimeEnsureRequest request;
    QByteArray download = "MZ fake installer";
    QByteArray steamInfo;
    bool ready = false;
};

void CoreFlowTests::runtimeDepotInstall_data()
{
    QTest::addColumn<QString>("depotId");
    QTest::addColumn<QString>("os");
    QTest::addColumn<QStringList>("urls");
    QTest::addColumn<QStringList>("runs");
    const QString x64 = "vc_redist.x64.exe" + kSilent;
    const QString x86 = "vc_redist.x86.exe" + kSilent;
    QTest::newRow("current VC++ gets both") << "228986" << "windows" << QStringList{kX64Url, kX86Url} << QStringList{x64, x86};
    QTest::newRow("no os means windows") << "228989" << "" << QStringList{kX64Url, kX86Url} << QStringList{x64, x86};
    QTest::newRow("older VC++, 32-bit") << "228985" << "windows" << QStringList{kX86Url} << QStringList{x86};
    QTest::newRow("older VC++, 64-bit") << "228984" << "windows" << QStringList{kX64Url} << QStringList{x64};
    QTest::newRow(".NET is left to wine-mono") << "229007" << "windows" << QStringList{} << QStringList{};
    QTest::newRow("linux depot") << "228986" << "linux" << QStringList{} << QStringList{};
    QTest::newRow("DirectX without Steam") << "228990" << "windows" << QStringList{} << QStringList{};
    QTest::newRow("OpenAL without Steam") << "229020" << "windows" << QStringList{} << QStringList{};
    QTest::newRow("XNA without Steam") << "229012" << "windows" << QStringList{} << QStringList{};
}

void CoreFlowTests::runtimeDepotInstall()
{
    QFETCH(QString, depotId);
    QFETCH(QString, os);
    QFETCH(QStringList, urls);
    QFETCH(QStringList, runs);
    RuntimeFixture fixture;
    QVERIFY(fixture.ready);
    const auto result = fixture.install(depotId, os);
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(result.urls, urls);
    QCOMPARE(fixture.runs(), runs);
    QCOMPARE(fixture.isMarked(depotId), !runs.isEmpty());

    // Nothing is downloaded or run again once it is there.
    const auto again = fixture.install(depotId, os);
    QVERIFY(again.ok);
    QCOMPARE(again.urls, QStringList());
    QCOMPARE(fixture.runs(), runs);
}

void CoreFlowTests::runtimeDepotFailure()
{
    RuntimeFixture fixture;
    QVERIFY(fixture.ready);
    const QString depot = "228986";

    fixture.download.clear(); // offline
    QVERIFY(!fixture.install(depot).ok);
    QCOMPARE(fixture.runs(), QStringList());

    fixture.download = "MZ fake installer";
    for (const char* result : {"nothing", "fails"}) {
        fixture.setResult(result);
        const auto failed = fixture.install(depot);
        QVERIFY(!failed.ok);
        QVERIFY2(failed.error.contains("Runtime 228986"), qPrintable(failed.error));
        QVERIFY(!fixture.isMarked(depot));
    }

    const QString proton = std::exchange(fixture.request.protonExecutable, QString());
    const auto noProton = fixture.install(depot);
    QVERIFY(!noProton.ok);
    QVERIFY2(noProton.error.contains("Proton"), qPrintable(noProton.error));

    // The next try recovers without downloading again.
    fixture.request.protonExecutable = proton;
    fixture.setResult("works");
    const auto recovered = fixture.install(depot);
    QVERIFY2(recovered.ok, qPrintable(recovered.error));
    QCOMPARE(recovered.urls, QStringList());
}

void CoreFlowTests::runtimeDownloadThatIsNotAnInstaller()
{
    // A hotel login page, say. Keeping it would break every later launch.
    RuntimeFixture fixture;
    QVERIFY(fixture.ready);
    fixture.download = "<html>Please sign in</html>";
    const auto blocked = fixture.install("228986");
    QVERIFY(!blocked.ok);
    QVERIFY(!blocked.error.isEmpty());
    QCOMPARE(fixture.runs(), QStringList());

    fixture.download = "MZ fake installer";
    const auto recovered = fixture.install("228986");
    QVERIFY2(recovered.ok, qPrintable(recovered.error));
    QCOMPARE(recovered.urls, (QStringList{kX64Url, kX86Url}));

    // A page saved by an older version is replaced.
    RuntimeFixture old;
    QVERIFY(old.ready);
    QVERIFY(writeTestFile(old.containers.cacheDirForGame(old.request.gameId)
                              + "/redist/228986/vc_redist.x64.exe", "<html>"));
    QVERIFY(old.install("228986").ok);
}

void CoreFlowTests::runtimeVcDetection_data()
{
    QTest::addColumn<QString>("folder");
    QTest::addColumn<int>("size");
    QTest::addColumn<QString>("depotId");
    QTest::addColumn<bool>("installed");
    QTest::newRow("64-bit for 64-bit") << "system32" << 50000 << "228986" << true;
    QTest::newRow("32-bit for 32-bit") << "syswow64" << 50000 << "228985" << true;
    QTest::newRow("folder in another case") << "System32" << 50000 << "228986" << true;
    QTest::newRow("Proton's small stubs") << "system32" << 5000 << "228986" << false;
    QTest::newRow("32-bit for 64-bit") << "syswow64" << 50000 << "228986" << false;
    QTest::newRow("64-bit for 32-bit") << "system32" << 50000 << "228985" << false;
    QTest::newRow("a program's own copy") << "../Program Files/App" << 50000 << "228986" << false;
}

void CoreFlowTests::runtimeVcDetection()
{
    QFETCH(QString, folder);
    QFETCH(int, size);
    QFETCH(QString, depotId);
    QFETCH(bool, installed);
    RuntimeFixture fixture;
    QVERIFY(fixture.ready);
    QVERIFY(fixture.addCrt(folder, size));
    const auto result = fixture.install(depotId);
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(fixture.runs().isEmpty(), installed);
}

void CoreFlowTests::runtimeSteamInstaller()
{
    RuntimeFixture fixture;
    QVERIFY(fixture.ready);
    QVERIFY(fixture.addSteamInstaller("OpenAL/2.0.7.0", "oalinst.exe", "/s /fromscript"));
    const auto openAl = fixture.install("229020");
    QVERIFY2(openAl.ok, qPrintable(openAl.error));
    QCOMPARE(openAl.urls, QStringList());
    // Copied to a path without spaces first, or the fake Proton would have logged it.
    QCOMPARE(fixture.runs(), QStringList{"oalinst.exe /s /fromscript"});
    QVERIFY(fixture.isMarked("229020"));
}

void CoreFlowTests::runtimeOldSteamVcFallsBackToDownload()
{
    RuntimeFixture fixture;
    QVERIFY(fixture.ready);
    QVERIFY(fixture.addSteamInstaller("vcredist/2013", "vcredist_x86.exe", "/q"));
    const auto result = fixture.install("228985");
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(result.urls, QStringList{kX86Url});
    QCOMPARE(fixture.runs(), (QStringList{"vcredist_x86.exe /q", "vc_redist.x86.exe" + kSilent}));
}

void CoreFlowTests::runtimeRecordedBySteam_data()
{
    QTest::addColumn<QString>("folder");
    QTest::addColumn<QString>("depotId");
    QTest::newRow("older VC++") << "vcredist/2013" << "228985";
    QTest::newRow("DirectX") << "DirectX/Jun2010" << "228990";
    QTest::newRow("OpenAL") << "OpenAL/2.0.7.0" << "229020";
    QTest::newRow("XNA") << "XNA/4.0" << "229012";
}

void CoreFlowTests::runtimeRecordedBySteam()
{
    QFETCH(QString, folder);
    QFETCH(QString, depotId);
    RuntimeFixture fixture;
    QVERIFY(fixture.ready);
    QVERIFY(fixture.addSteamInstaller(folder, "installer.exe", "/q"));
    QVERIFY(writeTestFile(fixture.containers.prefixDirForGame(fixture.request.gameId) + "/system.reg",
                          "[Software\\\\Valve\\\\Steam\\\\Apps\\\\CommonRedist\\\\x] 1700000000\n"));
    const auto result = fixture.install(depotId);
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(result.urls, QStringList());
    QCOMPARE(fixture.runs(), QStringList());
    QVERIFY(fixture.isMarked(depotId));
}

void CoreFlowTests::runtimeEnsureForLaunch()
{
    RuntimeFixture fixture;
    QVERIFY(fixture.ready);
    const auto first = fixture.ensure({"228986", "229007"});
    QVERIFY2(first.success, qPrintable(first.error));
    QCOMPARE(first.installedLabels, QStringList{"Visual C++ 2015"});
    QCOMPARE(first.skippedLabels, QStringList{".NET Framework 4.8"});
    const QStringList runs = fixture.runs();
    QCOMPARE(runs.size(), 2);

    const auto second = fixture.ensure({"228986", "229007"});
    QVERIFY(second.success);
    QCOMPARE(second.installedLabels, QStringList());
    QCOMPARE(fixture.runs(), runs);

    // A deleted prefix needs its runtimes again, whatever was recorded before.
    QVERIFY(QDir(fixture.containers.prefixDirForGame(fixture.request.gameId)).removeRecursively());
    fixture.setResult("nothing");
    const auto broken = fixture.ensure({"228986"});
    QVERIFY(!broken.success);
    QVERIFY(!broken.error.isEmpty());
    QVERIFY(!fixture.isMarked("228986"));
}

void CoreFlowTests::runtimeOptionalInstallerRunsOnce()
{
    // XNA leaves nothing behind that Sprout can look for.
    RuntimeFixture fixture;
    QVERIFY(fixture.ready);
    QVERIFY(fixture.addSteamInstaller("XNA/4.0", "xnafx40_redist.exe", "/q"));
    const QString run = "xnafx40_redist.exe /q";

    fixture.setResult("fails");
    QVERIFY(fixture.ensure({"229012"}).success); // optional: never blocks the game
    QCOMPARE(fixture.runs(), QStringList{run});

    fixture.setResult("works");
    QVERIFY(fixture.ensure({"229012"}).success); // it failed, so try again
    QCOMPARE(fixture.runs(), (QStringList{run, run}));
    QVERIFY(fixture.ensure({"229012"}).success); // it worked, so leave it
    QCOMPARE(fixture.runs(), (QStringList{run, run}));

    QVERIFY(QDir(fixture.containers.prefixDirForGame(fixture.request.gameId)).removeRecursively());
    QVERIFY(fixture.ensure({"229012"}).success); // new prefix
    QCOMPARE(fixture.runs(), (QStringList{run, run, run}));
}

void CoreFlowTests::runtimeDirectXInstallerRunsOnce()
{
    // A game's own DirectX subset can leave no d3dx9_43.dll, which is what Sprout looks for.
    RuntimeFixture fixture;
    QVERIFY(fixture.ready);
    QVERIFY(fixture.addSteamInstaller("DirectX/Jun2010", "DXSETUP.exe", "/silent"));
    const QString run = "DXSETUP.exe /silent";
    QVERIFY(fixture.ensure({"228990"}).success);
    QCOMPARE(fixture.runs(), QStringList{run});
    QVERIFY(fixture.ensure({"228990"}).success);
    QCOMPARE(fixture.runs(), QStringList{run});
}

void CoreFlowTests::runtimeInstallCancelled()
{
    RuntimeFixture fixture;
    QVERIFY(fixture.ready);
    fixture.setResult("hangs");
    std::unique_ptr<QThread> canceller(QThread::create([&] {
        for (int i = 0; i < 200 && fixture.runs().isEmpty(); ++i)
            QThread::msleep(50);
        fixture.request.cancelled->store(true);
    }));
    canceller->start();
    QElapsedTimer timer;
    timer.start();
    const auto result = fixture.install("228986");
    canceller->wait();
    QVERIFY(!result.ok);
    QVERIFY(timer.elapsed() < 20000);
    QCOMPARE(fixture.runs().size(), 1); // the second installer never starts
    QVERIFY(!fixture.isMarked("228986"));
}
#endif
