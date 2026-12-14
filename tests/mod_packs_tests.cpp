#include "mod_archive.h"
#include "mod_packs.h"
#include "mod_store.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QtTest>

#include <algorithm>

using namespace arachnel::mods;

namespace {

bool put(const QString& path, const QByteArray& data)
{
    QFile file(path);
    return QDir().mkpath(QFileInfo(path).absolutePath()) && file.open(QIODevice::WriteOnly)
        && file.write(data) == data.size() && file.flush();
}

QByteArray get(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
}

struct Fixture {
    QTemporaryDir tmp;
    ModContext ctx{"game", "123", tmp.filePath("game"), tmp.filePath("data")};
    QString zip = tmp.filePath("pack.zip");

    bool setup()
    {
        if (!tmp.isValid() || !QDir().mkpath(ctx.gameRoot))
            return false;
        const ModInput base{"base", "Base", "1", "local", {}, tmp.filePath("first"), {}, {}};
        const ModInput addon{"addon", "Add-on", "2", "catalog", "42", tmp.filePath("second"),
                             "Mods/Extra", {"base"}};
        const ModInput off{"off", "Disabled", "3", "local", {}, tmp.filePath("third"), {}, {}};
        return put(base.folder + "/base.txt", "base data")
            && put(addon.folder + "/nested/addon.txt", "addon data")
            && put(off.folder + "/disabled.txt", "off")
            && installMods(ctx, {addon, base, off}).ok
            && applyProfile(ctx, {"base", "addon"}).ok;
    }
};

} // namespace

class ModPacksTests : public QObject
{
    Q_OBJECT

private slots:
    void profileSwitch()
    {
        Fixture f;
        QVERIFY(f.setup());
        const auto& ctx = f.ctx;
        QVERIFY(saveProfile(ctx, "Full set").ok);
        QVERIFY(applyProfile(ctx, {}).ok);
        QVERIFY(saveProfile(ctx, "Empty").ok);
        QCOMPARE(profileNames(ctx), (QStringList{"Empty", "Full set"}));
        QVERIFY(activateProfile(ctx, "Full set").ok);
        QCOMPARE(get(ctx.gameRoot + "/Mods/Extra/nested/addon.txt"), QByteArray("addon data"));
        QVERIFY(!QFileInfo::exists(ctx.gameRoot + "/disabled.txt"));
        QVERIFY(activateProfile(ctx, "Empty").ok);
        QVERIFY(!QFileInfo::exists(ctx.gameRoot + "/base.txt"));
        QVERIFY(!activateProfile(ctx, "Missing").ok);
        QVERIFY(!saveProfile(ctx, "../outside").ok);
        QVERIFY(!saveProfile(ctx, "  ").ok);
        QVERIFY(deleteProfile(ctx, "Empty").ok);
        QCOMPARE(profileNames(ctx), QStringList{"Full set"});
        QVERIFY(removeMod(ctx, "addon").ok);
        QVERIFY(!activateProfile(ctx, "Full set").ok);
        QVERIFY(!QFileInfo::exists(ctx.gameRoot + "/base.txt"));
    }

    void damagedProfiles()
    {
        Fixture f;
        QVERIFY(f.setup());
        const auto file = f.ctx.dataRoot + "/profiles.json";
        QVERIFY(put(file, "broken"));
        QVERIFY(!saveProfile(f.ctx, "Test").ok);
        QVERIFY(!activateProfile(f.ctx, "Test").ok);
        QCOMPARE(get(file), QByteArray("broken"));
        QVERIFY(QFileInfo::exists(f.ctx.gameRoot + "/base.txt"));
    }

    void packRoundTrip_data()
    {
        QTest::addColumn<bool>("config");
        QTest::newRow("mods") << false;
        QTest::newRow("mods-and-config") << true;
    }

    void packRoundTrip()
    {
        QFETCH(bool, config);
        Fixture f;
        QVERIFY(f.setup());
        const QString settings = "/BepInEx/config/sub/example.cfg";
        QVERIFY(put(f.ctx.gameRoot + settings, "configuration"));
        QVERIFY(put(f.ctx.gameRoot + "/BepInEx/other.txt", "excluded"));
        QVERIFY(exportPack(f.ctx, f.zip, config).ok);
        ModContext target{"other-local-id", "123", f.tmp.filePath("new"), f.tmp.filePath("new-data")};
        QVERIFY(QDir().mkpath(target.gameRoot));
        QList<ModInput> mods;
        const auto result = preparePack(target, f.zip, f.tmp.filePath("review"), mods);
        QVERIFY2(result.ok, qPrintable(result.error));
        QCOMPARE(mods.size(), config ? 3 : 2);
        QVERIFY(QDir(target.gameRoot).isEmpty());
        const auto addon = std::find_if(mods.cbegin(), mods.cend(),
                                        [](const ModInput& mod) { return mod.id == "addon"; });
        QVERIFY(addon != mods.cend());
        QCOMPARE(addon->dependencies, QStringList{"base"});
        QCOMPARE(addon->target, QString("Mods/Extra"));
        QCOMPARE(addon->sourceId, QString("42"));
        QCOMPARE(get(addon->folder + "/nested/addon.txt"), QByteArray("addon data"));
        const auto installed = installMods(target, mods);
        QVERIFY2(installed.ok, qPrintable(installed.error));
        QCOMPARE(get(target.gameRoot + "/base.txt"), QByteArray("base data"));
        QCOMPARE(QFileInfo::exists(target.gameRoot + settings), config);
        QVERIFY(!QFileInfo::exists(target.gameRoot + "/BepInEx/other.txt"));
        QVERIFY(!QFileInfo::exists(target.gameRoot + "/disabled.txt"));
    }

    void wrongGameOrDestination()
    {
        Fixture f;
        QVERIFY(f.setup());
        QVERIFY(!exportPack(f.ctx, f.ctx.gameRoot + "/inside.zip", false).ok);
        QVERIFY(exportPack(f.ctx, f.zip, false).ok);
        QList<ModInput> mods;
        QVERIFY(!preparePack(f.ctx, f.zip, f.ctx.gameRoot + "/extract", mods).ok);
        QVERIFY(!QFileInfo::exists(f.ctx.gameRoot + "/extract"));
        f.ctx.appId = "456";
        QVERIFY(!preparePack(f.ctx, f.zip, f.tmp.filePath("review"), mods).ok);
        QVERIFY(mods.isEmpty());
    }

    void configAlreadyProvidedByMod()
    {
        Fixture f;
        QVERIFY(f.setup());
        const ModInput packaged{"defaults", "Defaults", "1", "local", {}, f.tmp.filePath("defaults"),
                                "BepInEx/config", {}};
        QVERIFY(put(packaged.folder + "/defaults.cfg", "from package"));
        QVERIFY(installMods(f.ctx, {packaged}).ok);
        QVERIFY(put(f.ctx.gameRoot + "/BepInEx/config/user.cfg", "from game"));
        QVERIFY(exportPack(f.ctx, f.zip, true).ok);
        QList<ModInput> mods;
        QVERIFY(preparePack(f.ctx, f.zip, f.tmp.filePath("review"), mods).ok);
        QCOMPARE(mods.size(), 4);
        const auto& config = mods.constLast();
        QCOMPARE(config.target, QString("BepInEx/config"));
        QCOMPARE(get(config.folder + "/user.cfg"), QByteArray("from game"));
        QVERIFY(!QFileInfo::exists(config.folder + "/defaults.cfg"));
    }

    void invalidPack_data()
    {
        QTest::addColumn<QString>("change");
        for (const char* change : {"version", "id", "duplicate", "dependency", "cycle", "traversal",
                                   "device", "internal", "modified", "extra", "missing"})
            QTest::newRow(change) << QString::fromLatin1(change);
    }

    void invalidPack()
    {
        QFETCH(QString, change);
        Fixture f;
        QVERIFY(f.setup());
        QVERIFY(exportPack(f.ctx, f.zip, false).ok);
        const auto edit = f.tmp.filePath("edit");
        QVERIFY(extractModArchive(f.zip, edit).ok);
        const auto path = edit + "/manifest.json";
        auto manifest = QJsonDocument::fromJson(get(path)).object();
        auto entries = manifest.value("packages").toArray();
        auto first = entries.at(0).toObject();
        const auto payload = edit + "/payloads/mod-base/base.txt";
        if (change == "version")
            manifest["version"] = 2;
        if (change == "id")
            first["id"] = "../mod";
        if (change == "duplicate")
            entries.append(first);
        if (change == "dependency")
            first["dependencies"] = QJsonArray{"absent"};
        if (change == "cycle")
            first["dependencies"] = QJsonArray{first.value("id")};
        if (change == "traversal")
            first["target"] = "../outside";
        if (change == "device")
            first["target"] = "Mods/CON.txt";
        if (change == "internal")
            first["target"] = ".Sprout-private";
        if (change == "modified")
            QVERIFY(put(payload, "other data"));
        if (change == "extra")
            QVERIFY(put(payload + ".extra", "extra"));
        if (change == "missing")
            QVERIFY(QFile::remove(payload));
        entries.replace(0, first);
        manifest["packages"] = entries;
        QVERIFY(put(path, QJsonDocument(manifest).toJson()));
        const auto changed = f.tmp.filePath("changed.zip");
        QVERIFY(writeModZip(edit, changed).ok);
        QList<ModInput> mods{ModInput{}};
        QVERIFY(!preparePack(f.ctx, changed, f.tmp.filePath("review"), mods).ok);
        QVERIFY(mods.isEmpty());
    }
};

QTEST_GUILESS_MAIN(ModPacksTests)
#include "mod_packs_tests.moc"
