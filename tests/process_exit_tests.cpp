#include "process_exit.h"

#include <QCoreApplication>
#include <QProcess>
#include <QtTest>

#include <cstdio>

namespace {

constexpr int kExitCode = 7;

struct Leftover : QObject
{
    ~Leftover() override
    {
        std::fputs(" deleted", stdout);
        std::fflush(stdout);
    }
};

} // namespace

class ProcessExitTests : public QObject
{
    Q_OBJECT

private slots:
    // Sprout for Windows used to crash after it had quit: controls still waiting to be deleted were
    // deleted while the DLLs were cleaning up, after the Qt globals they use. Windows reports the
    // requested exit code even then, so look for the deletion itself.
    void nothingIsDeletedAfterLeaving()
    {
        QProcess child;
        child.start(QCoreApplication::applicationFilePath(), {QStringLiteral("--leave")});
        QVERIFY2(child.waitForFinished(30000), qPrintable(child.errorString()));
        QCOMPARE(child.exitStatus(), QProcess::NormalExit);
        QCOMPARE(child.exitCode(), kExitCode);
        // Also shows that buffered output is written first.
        QCOMPARE(child.readAllStandardOutput(), QByteArray("leaving"));
    }
};

int main(int argc, char* argv[])
{
    QCoreApplication app(argc, argv);
    if (app.arguments().contains(QStringLiteral("--leave"))) {
        (new Leftover)->deleteLater();
        std::fputs("leaving", stdout);
        arachnel::leaveProcess(kExitCode);
    }
    ProcessExitTests tests;
    return QTest::qExec(&tests, argc, argv);
}

#include "process_exit_tests.moc"
