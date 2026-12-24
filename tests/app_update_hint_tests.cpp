#include "core/settings/app_update_hint.h"

#include "core/settings/installer_download.h"
#include <QtTest>

using arachnel::core::linuxManualUpdateHint;

class AppUpdateHintTests : public QObject
{
    Q_OBJECT

private slots:
    void installerChecksums()
    {
        using namespace arachnel::core;
        const QByteArray data("test installer");
        const auto hash = QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex();
        const QByteArray filename("SproutLauncher-1.2.3-Setup.exe");
        const auto record = hash + "  " + filename;
        QCOMPARE(installerChecksum(record, "1.2.3"), hash);
        QCOMPARE(installerChecksum(hash.toUpper() + " *" + filename + "\r\n", "1.2.3"), hash);
        QVERIFY(installerChecksum(record, "1.2.4").isEmpty());
        QVERIFY(installerChecksum(record + "\n" + record, "1.2.3").isEmpty());
        QVERIFY(installerChecksum(hash + "  other.exe", "1.2.3").isEmpty());
        QVERIFY(installerChecksum(QByteArray(64, 'z') + "  " + filename, "1.2.3").isEmpty());
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QFile file(dir.filePath("fixture"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QVERIFY(writeInstallerChunk(file, data));
        file.close();
        QVERIFY(installerMatches(file.fileName(), hash));
        QVERIFY(!installerMatches(file.fileName(), QByteArray(64, '0')));
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        file.close();
        QVERIFY(!installerMatches(file.fileName(), hash));
    }

    void shortInstallerWrite()
    {
        struct ShortWriter : QIODevice {
            qint64 readData(char*, qint64) override { return -1; }
            qint64 writeData(const char*, qint64 length) override { return length - 1; }
        } out;
        QVERIFY(out.open(QIODevice::WriteOnly));
        QVERIFY(!arachnel::core::writeInstallerChunk(out, "payload"));
    }

    void replaceableAppImageUpdatesInApp()
    {
        QVERIFY(linuxManualUpdateHint(QStringLiteral("/home/rose/Sprout.AppImage"), true).isEmpty());
    }

    void sourceBuildSaysToPullAndRebuild()
    {
        const QString hint = linuxManualUpdateHint(QString(), false);
        QVERIFY(hint.contains(QStringLiteral("source")));
        QVERIFY(hint.contains(QStringLiteral("rebuild")));
        QVERIFY(!hint.contains(QStringLiteral("release page")));
    }

    void readOnlyAppImageSaysToDownloadIt()
    {
        const QString hint =
            linuxManualUpdateHint(QStringLiteral("/opt/Sprout.AppImage"), false);
        QVERIFY(hint.contains(QStringLiteral("AppImage")));
        QVERIFY(hint.contains(QStringLiteral("release page")));
    }
};

QTEST_GUILESS_MAIN(AppUpdateHintTests)
#include "app_update_hint_tests.moc"
