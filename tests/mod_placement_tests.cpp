#include "mod_placement.h"

#include <QTemporaryDir>
#include <QtTest>

using namespace arachnel::mods;

class ModPlacementTests : public QObject
{
    Q_OBJECT

    struct Fixture {
        QTemporaryDir temp;
        ModContext ctx;
        ModInput input;

        bool setup(const QStringList& files, const QString& appId = {})
        {
            if (!temp.isValid())
                return false;
            ctx = {"game", appId, temp.filePath("game"), temp.filePath("data")};
            input.folder = temp.filePath("package");
            input.id = "Example_42-test";
            if (!QDir().mkpath(ctx.gameRoot) || !QDir().mkpath(input.folder))
                return false;
            for (const auto& file : files) {
                if (!write(input.folder, file))
                    return false;
            }
            return true;
        }

        static bool write(const QString& base, const QString& name)
        {
            QFile file(QDir(base).filePath(name));
            return QDir().mkpath(QFileInfo(file).path()) && file.open(QIODevice::WriteOnly)
                && file.write("fixture") == 7;
        }

        ModResult prepare(const QString& key = "auto") { return prepareMod(ctx, input, key); }
    };

private slots:
    void nativeLayouts_data()
    {
        QTest::addColumn<QString>("app");
        QTest::addColumn<QString>("key");
        QTest::addColumn<QStringList>("files");
        QTest::addColumn<QString>("base");
        QTest::newRow("teardown") << "1167630" << "teardown" << QStringList{"info.txt", "main.xml"} << "mods";
        QTest::newRow("zomboid") << "108600" << "zomboid" << QStringList{"mod.info", "media/map.txt"} << "mods";
        QTest::newRow("zomboid42") << "108600" << "zomboid" << QStringList{"42/mod.info", "common/info.txt"} << "mods";
        QTest::newRow("rimworld") << "294100" << "rimworld" << QStringList{"About/About.xml"} << "Mods";
        QTest::newRow("dst") << "322330" << "dst" << QStringList{"modinfo.lua", "modmain.lua"} << "mods";
    }

    void nativeLayouts()
    {
        QFETCH(QString, app);
        QFETCH(QString, key);
        QFETCH(QStringList, files);
        QFETCH(QString, base);
        for (auto& file : files)
            file.prepend("release/example/");
        files.append("README.md");
        Fixture f;
        QVERIFY(f.setup(files, app));
        const auto options = modTargets(f.ctx);
        QCOMPARE(options.first().toMap().value("key").toString(), "auto");
        QSet<QString> keys;
        for (const auto& option : options) {
            const auto map = option.toMap();
            QVERIFY(!map.value("label").toString().isEmpty());
            keys.insert(map.value("key").toString());
        }
        QCOMPARE(keys.size(), options.size());
        QVERIFY(keys.contains(key));
        QVERIFY(f.prepare().ok);
        QCOMPARE(f.input.folder, f.temp.filePath("package/release/example"));
        QCOMPARE(f.input.target, base + "/" + f.input.id);
        QVERIFY(f.prepare(key).ok);
        QVERIFY(!QFileInfo::exists(f.temp.filePath("game/" + base)));
    }

    void workshopDefaultsToUcFolder()
    {
        Fixture f;
        QVERIFY(f.setup({"image.png"}));
        f.input.id = "workshop-987654321";
        f.input.source = "workshop";
        f.input.sourceId = "987654321";
        QVERIFY(f.prepare().ok);
        QCOMPARE(f.input.target, "mods/workshop/987654321");
        QVERIFY(f.prepare("uc-workshop").ok);
        f.input.id = "other";
        f.input.source = "local";
        QVERIFY(!f.prepare("uc-workshop").ok);
    }

    void ambiguousOrUnknown()
    {
        Fixture f;
        QVERIFY(f.setup({"first/info.txt", "second/info.txt"}, "1167630"));
        f.input.target = "old";
        const auto result = f.prepare();
        QVERIFY(!result.ok);
        QVERIFY(!result.error.isEmpty());
        QCOMPARE(f.input.target, "old");
        QVERIFY(!f.prepare("../custom").ok);
        QVERIFY(!f.prepare("dst").ok);
        QVERIFY(f.prepare("mods").ok);
        QCOMPARE(f.input.target, "mods/Example_42-test");
        QVERIFY(f.prepare("root").ok);
        QVERIFY(f.input.target.isEmpty());
        QCOMPARE(f.input.folder, f.temp.filePath("package"));
    }

    void loosePlugin()
    {
        Fixture f;
        QVERIFY(f.setup({"Plugin.DLL"}));
        f.input.dependencies = {"framework"};
        QVERIFY(!f.prepare().ok);
        QVERIFY(f.prepare("bepinex-plugin").ok);
        QVERIFY(Fixture::write(f.ctx.gameRoot, "UnityPlayer.dll"));
        QVERIFY(f.prepare().ok);
        QCOMPARE(f.input.target, "BepInEx/plugins/Example_42-test");
        QCOMPARE(f.input.dependencies, QStringList({"framework", "bepinex"}));
        f.input.id = "bepinex";
        QVERIFY(!f.prepare().ok);
    }

    void wrappedPlugin()
    {
        Fixture f;
        QVERIFY(f.setup({"release/manifest.json", "release/BepInEx/plugins/Test/Example.dll",
                         "release/BepInEx/plugins/Test/assets/image.png"}));
        QVERIFY(f.prepare().ok);
        QCOMPARE(f.input.folder, f.temp.filePath("package/release/BepInEx/plugins/Test"));
        QCOMPARE(f.input.dependencies, QStringList{"bepinex"});
    }

    void mixedPluginNeedsReview()
    {
        Fixture f;
        QVERIFY(f.setup({"BepInEx/plugins/Example.dll", "BepInEx/config/Example.cfg"}));
        QVERIFY(!f.prepare().ok);
        QVERIFY(f.prepare("root").ok);
        QVERIFY(f.input.target.isEmpty());
        QCOMPARE(f.input.folder, f.temp.filePath("package"));
        QCOMPARE(f.input.dependencies, QStringList{"bepinex"});
    }

    void loader_data()
    {
        QTest::addColumn<QStringList>("files");
        QTest::newRow("windows") << QStringList{"winhttp.dll", "doorstop_config.ini", "BepInEx/core/BepInEx.dll"};
        QTest::newRow("linux") << QStringList{"libdoorstop.so", "run_bepinex.sh", "BepInEx/core/BepInEx.Core.dll"};
    }

    void loader()
    {
        QFETCH(QStringList, files);
        const auto existing = files.first();
        for (auto& file : files)
            file.prepend("dist/");
        Fixture f;
        QVERIFY(f.setup(files));
        f.input.source = "workshop";
        QVERIFY(!f.prepare("bepinex-loader").ok);
        f.input.source = "local";
        QVERIFY(Fixture::write(f.ctx.gameRoot, "Example_Data/globalgamemanagers"));
        QVERIFY(!f.prepare("bepinex-plugin").ok);
        QVERIFY(f.prepare().ok);
        QCOMPARE(f.input.folder, f.temp.filePath("package/dist"));
        QCOMPARE(f.input.id, "bepinex");
        QVERIFY(f.input.target.isEmpty());
        QVERIFY(f.input.dependencies.isEmpty());
        QVERIFY(Fixture::write(f.ctx.gameRoot, existing));
        f.input.id = "original";
        QVERIFY(!f.prepare("bepinex-loader").ok);
        QCOMPARE(f.input.id, "original");
        QVERIFY(!f.prepare("root").ok);
    }

    void rejectIncompleteOrMixedLoader()
    {
        Fixture f;
        QVERIFY(f.setup({"winhttp.dll", "doorstop_config.ini"}));
        QVERIFY(!f.prepare("bepinex-loader").ok);
        QVERIFY(!f.prepare("root").ok);
        QVERIFY(Fixture::write(f.input.folder, "BepInEx/core/BepInEx.dll"));
        QVERIFY(Fixture::write(f.input.folder, "unrelated.exe"));
        QVERIFY(!f.prepare("bepinex-loader").ok);
    }

    void unrealProject()
    {
        Fixture f;
        QVERIFY(f.setup({"release/Extra.pak", "release/Extra.ucas", "release/Extra.utoc"}));
        QVERIFY(!f.prepare().ok);
        QVERIFY(Fixture::write(f.ctx.gameRoot, "Project/Content/Paks/base.pak"));
        QVERIFY(Fixture::write(f.ctx.gameRoot, "Engine/Content/Paks/base.pak"));
        QVERIFY(f.prepare().ok);
        QCOMPARE(f.input.target, "Project/Content/Paks/~mods");
        QCOMPARE(f.input.folder, f.temp.filePath("package/release"));
        QVERIFY(Fixture::write(f.ctx.gameRoot, "Other/Content/Paks/base.pak"));
        QVERIFY(!f.prepare("unreal").ok);
    }

    void unsafeInputs()
    {
        Fixture f;
        QVERIFY(f.setup({"data/example.txt"}));
        const QStringList invalid{"", "../escape", "C:drive", "a\\b", "bad\n", "NUL", QString(97, 'a')};
        for (const auto& id : invalid) {
            f.input.id = id;
            QVERIFY(!f.prepare("mods").ok);
        }
        f.input.id = "valid";
        QVERIFY(Fixture::write(f.input.folder, "bin/STEAM_API64.dll"));
        QVERIFY(!f.prepare("root").ok);
        f.input.folder = ".";
        QVERIFY(!f.prepare("mods").ok);
    }

#ifdef Q_OS_UNIX
    void rejectLinks()
    {
        Fixture f;
        QVERIFY(f.setup({"test.txt"}));
        QVERIFY(QDir().mkpath(f.ctx.dataRoot));
        QVERIFY(QFile::link(f.ctx.dataRoot, f.temp.filePath("game/mods")));
        QVERIFY(!f.prepare("mods").ok);
        QVERIFY(QFile::link(f.ctx.dataRoot, f.temp.filePath("package/link")));
        QVERIFY(!f.prepare("root").ok);
    }
#endif
};

QTEST_GUILESS_MAIN(ModPlacementTests)
#include "mod_placement_tests.moc"
