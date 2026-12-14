#include "mod_manager.h"
#include "mod_archive.h"
#include "mod_workshop.h"
#include "mod_packs.h"
#include "mod_store.h"

#include <QFile>
#include <QtTest>

using namespace arachnel::mods;

class ModStagingTests : public QObject {
    Q_OBJECT

    static bool put(const QString& path, const QByteArray& contents)
    {
        QFile file(path);
        return QDir().mkpath(QFileInfo(path).absolutePath()) && file.open(QIODevice::WriteOnly)
            && file.write(contents) == contents.size() && file.flush();
    }

    static QByteArray read(const QString& path)
    {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }

private slots:
    void teardownLifecycle()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        ModContext ctx{"steam-1167630", "1167630", tmp.filePath("Teardown"), tmp.filePath("state")};
        QVERIFY(QDir().mkpath(ctx.gameRoot));
        const QString source = tmp.filePath("Steam/steamapps/workshop/content/1167630/12345");
        const auto item = ctx.gameRoot + "/mods/workshop-12345";
        const QVariantMap opts{{"steamLibrary", tmp.filePath("Steam")}, {"offline", true}};
        QVERIFY(put(source + "/info.txt", "name = Test fixture"));
        QVERIFY(put(source + "/main.xml", "<scene/>"));
        QString error;
        auto results = searchWorkshop(ctx, {}, opts, &error);
        QCOMPARE(results.size(), 1);
        auto task = stageDownload(ctx, results.first().toMap(), opts, "auto");
        QVERIFY2(task.result.ok, qPrintable(task.result.error));
        QCOMPARE(task.stage.preview.size(), 1);
        QCOMPARE(task.stage.preview.first().toMap()["target"].toString(), "mods/workshop-12345");
        QVERIFY(!QFileInfo::exists(item));
        const auto install = installReviewed(ctx, task.stage);
        QVERIFY2(install.ok, qPrintable(install.error));
        QCOMPARE(read(item + "/main.xml"), "<scene/>");
        QVERIFY(saveProfile(ctx, "Original set").ok);
        QVERIFY(setModEnabled(ctx, "workshop-12345", false).ok);
        QVERIFY(!QFileInfo::exists(item + "/main.xml"));
        QVERIFY(activateProfile(ctx, "Original set").ok);
        QVERIFY(put(source + "/main.xml", "<scene name='update'/>"));
        results = searchWorkshop(ctx, {}, opts, &error);
        QVERIFY(!results.isEmpty());
        task = stageDownload(ctx, results.first().toMap(), opts, "auto");
        QVERIFY2(task.result.ok, qPrintable(task.result.error));
        QVERIFY(task.stage.preview.first().toMap()["updating"].toBool());
        QVERIFY(installReviewed(ctx, task.stage).ok);
        QCOMPARE(read(item + "/main.xml"), "<scene name='update'/>");
        const auto pack = tmp.filePath("example.zip");
        const auto exported = exportPack(ctx, pack, false);
        QVERIFY2(exported.ok, qPrintable(exported.error));
        QVERIFY(setModEnabled(ctx, "workshop-12345", false).ok);
        auto update = stageDownload(ctx, results.first().toMap(), opts, "auto");
        QVERIFY(update.result.ok);
        QCOMPARE(update.stage.preview.first().toMap()["enabled"], QVariant(false));
        const auto restore = stageLocal(ctx, pack, {}, {}, true);
        QVERIFY2(restore.result.ok, qPrintable(restore.result.error));
        QCOMPARE(restore.stage.preview.first().toMap()["enabled"], QVariant(true));
        QVERIFY(installReviewed(ctx, restore.stage).ok);
        QVERIFY(QFileInfo::exists(item + "/main.xml"));
        QVERIFY(removeMod(ctx, "workshop-12345").ok);
        QVERIFY(!QFileInfo::exists(item + "/info.txt"));
        const auto imported = stageLocal(ctx, pack, {}, {}, true);
        QVERIFY2(imported.result.ok, qPrintable(imported.result.error));
        QVERIFY(installReviewed(ctx, imported.stage).ok);
        QCOMPARE(read(item + "/main.xml"), "<scene name='update'/>");
        QVERIFY(removeMod(ctx, "workshop-12345").ok);
        QCOMPARE(read(source + "/main.xml"), "<scene name='update'/>");
    }

    void missingLoaderBeforeReview()
    {
        QTemporaryDir tmp;
        ModContext ctx{"test", "1", tmp.filePath("game"), tmp.filePath("state")};
        QVERIFY(QDir().mkpath(ctx.gameRoot));
        const auto dll = tmp.filePath("plugin.dll");
        QVERIFY(put(dll, "fixture"));
        const auto task = stageLocal(ctx, dll, "bepinex-plugin", {}, false);
        QVERIFY(!task.result.ok);
        QVERIFY2(task.result.error.contains("requires bepinex"), qPrintable(task.result.error));
    }

    void editedAfterPreview()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const ModContext ctx{"test", "1167630", tmp.filePath("game"), tmp.filePath("state")};
        QVERIFY(QDir().mkpath(ctx.gameRoot));
        const auto source = tmp.filePath("my map");
        QVERIFY(put(source + "/info.txt", "name = test"));
        const auto task = stageLocal(ctx, source, "auto", {}, false);
        QVERIFY2(task.result.ok, qPrintable(task.result.error));
        QVERIFY(put(source + "/info.txt", "name = changed"));
        QVERIFY(!installReviewed(ctx, task.stage).ok);
        QVERIFY(installedMods(ctx).isEmpty());
        QVERIFY(!stageLocal(ctx, source, "root", {}, false).result.ok);
        QVERIFY(!QFileInfo::exists(ctx.gameRoot + "/info.txt"));
    }
};

QTEST_GUILESS_MAIN(ModStagingTests)
#include "mod_staging_tests.moc"
