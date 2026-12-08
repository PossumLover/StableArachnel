#include "core/settings/app_update_hint.h"

#include <QtTest>

using arachnel::core::linuxManualUpdateHint;

class AppUpdateHintTests : public QObject
{
    Q_OBJECT

private slots:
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
