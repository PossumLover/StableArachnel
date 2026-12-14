#include "mod_store.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

#include <filesystem>

using namespace arachnel::mods;

namespace {

bool put(const QString& path, const QByteArray& bytes)
{
    QFile file(path);
    return QDir().mkpath(QFileInfo(path).absolutePath())
        && file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.flush();
}

QByteArray readBytes(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

struct Fixture {
    QTemporaryDir temp;
    ModContext ctx{"game-id", "app", temp.filePath("game"), temp.filePath("data")};

    bool init() const { return temp.isValid() && QDir().mkpath(ctx.gameRoot); }
    QString game(const QString& path) const { return QDir(ctx.gameRoot).filePath(path); }
    QString data(const QString& path) const { return QDir(ctx.dataRoot).filePath(path); }
    ModInput package(const QString& id, const QString& target = {}) const
    {
        return {id, id + " name", "1", "local", "123", temp.filePath("sources/" + id), target, {}};
    }
};

} // namespace

class ModStoreTests : public QObject {
    Q_OBJECT

private slots:
    void originalSurvivesUpdatesAndDisabledRemoval()
    {
        Fixture f;
        QVERIFY(f.init());
        const auto path = f.game("Plugins/nested/file.txt");
        auto mod = f.package("example", "Plugins");
        QVERIFY(put(path, "original"));
        QVERIFY(put(f.game("Plugins/user.ini"), "user"));
        QVERIFY(put(mod.folder + "/nested/file.txt", "v1"));
        QVERIFY(put(mod.folder + "/old.bin", ""));
        QVERIFY(installMods(f.ctx, {mod}).ok);
        QCOMPARE(readBytes(path), "v1");
        QVERIFY(QFileInfo::exists(f.game("Plugins/old.bin")));
        const auto payload = modPayload(f.ctx, mod.id);
        QVERIFY(QDir::isAbsolutePath(payload));
        QCOMPARE(readBytes(payload + "/nested/file.txt"), "v1");
        QVERIFY(put(mod.folder + "/nested/file.txt", "v2"));
        QVERIFY(QFile::remove(mod.folder + "/old.bin"));
        mod.version = "2";
        QVERIFY(installMods(f.ctx, {mod}).ok);
        QCOMPARE(readBytes(path), "v2");
        QVERIFY(!QFileInfo::exists(f.game("Plugins/old.bin")));
        const auto installed = installedMods(f.ctx);
        QCOMPARE(installed.size(), 1);
        const auto row = installed.constFirst().toMap();
        QCOMPARE(row.value("version").toString(), "2");
        QCOMPARE(row.value("sourceId").toString(), mod.sourceId);
        QCOMPARE(row.value("files").toStringList(), QStringList{"Plugins/nested/file.txt"});
        QVERIFY(setModEnabled(f.ctx, mod.id, false).ok);
        QCOMPARE(readBytes(path), "original");
        QVERIFY(put(mod.folder + "/nested/file.txt", "v3"));
        QVERIFY(installMods(f.ctx, {mod}).ok);
        QCOMPARE(readBytes(path), "original");
        const auto updated = installedMods(f.ctx);
        QCOMPARE(updated.size(), 1);
        QVERIFY(!updated.constFirst().toMap().value("enabled").toBool());
        QVERIFY(QDir(mod.folder).removeRecursively());
        QVERIFY(setModEnabled(f.ctx, mod.id, true).ok);
        QCOMPARE(readBytes(path), "v3");
        QVERIFY(setModEnabled(f.ctx, mod.id, false).ok);
        QVERIFY(removeMod(f.ctx, mod.id).ok);
        QCOMPARE(readBytes(path), "original");
        QCOMPARE(readBytes(f.game("Plugins/user.ini")), "user");
        QVERIFY(installedMods(f.ctx).isEmpty());
        QVERIFY(modPayload(f.ctx, mod.id).isEmpty());
    }

    void dependenciesAndProfilesAreAtomic()
    {
        Fixture f;
        QVERIFY(f.init());
        auto base = f.package("base");
        auto child = f.package("child");
        child.dependencies = {base.id};
        QVERIFY(put(base.folder + "/a", "base"));
        QVERIFY(put(child.folder + "/b", "child"));
        QVERIFY(!installMods(f.ctx, {child}).ok);
        base.dependencies = {child.id};
        QVERIFY(!installMods(f.ctx, {child, base}).ok);
        QVERIFY(!QFileInfo::exists(f.game("a")));
        base.dependencies.clear();
        QVERIFY(installMods(f.ctx, {child, base}).ok);
        QVERIFY(!removeMod(f.ctx, base.id).ok);
        QVERIFY(!setModEnabled(f.ctx, base.id, false).ok);
        QVERIFY(!applyProfile(f.ctx, {"child"}).ok);
        QVERIFY(!applyProfile(f.ctx, {"unknown"}).ok);
        QCOMPARE(readBytes(f.game("a")), "base");
        QCOMPARE(readBytes(f.game("b")), "child");
        QVERIFY(applyProfile(f.ctx, {}).ok);
        QVERIFY(!QFileInfo::exists(f.game("a")));
        QVERIFY(!QFileInfo::exists(f.game("b")));
        QVERIFY(!setModEnabled(f.ctx, child.id, true).ok);
        QVERIFY(!removeMod(f.ctx, base.id).ok);
        QVERIFY(applyProfile(f.ctx, {"base", "child"}).ok);
        QCOMPARE(readBytes(f.game("b")), "child");
        QVERIFY(removeMod(f.ctx, child.id).ok);
        QVERIFY(removeMod(f.ctx, base.id).ok);
    }

#ifdef Q_OS_WIN
    void caseOnlyUpdateRestoresOriginal()
    {
        Fixture f;
        QVERIFY(f.init());
        auto mod = f.package("one");
        const auto path = f.game("Item.dat");
        QVERIFY(put(path, "original"));
        QVERIFY(put(mod.folder + "/Item.dat", "first"));
        QVERIFY(installMods(f.ctx, {mod}).ok);
        mod.folder = f.package("updated").folder;
        QVERIFY(put(mod.folder + "/item.dat", "second"));
        QVERIFY(installMods(f.ctx, {mod}).ok);
        QCOMPARE(readBytes(path), "second");
        QVERIFY(removeMod(f.ctx, mod.id).ok);
        QCOMPARE(readBytes(path), "original");
    }
#endif

    void refuseEditsAndCorruptCache()
    {
        Fixture f;
        QVERIFY(f.init());
        auto mod = f.package("one");
        const auto path = f.game("item");
        QVERIFY(put(path, "old"));
        QVERIFY(put(mod.folder + "/item", "new"));
        QVERIFY(installMods(f.ctx, {mod}).ok);
        QVERIFY(put(path, "user edit"));
        auto other = f.package("two");
        QVERIFY(put(other.folder + "/unrelated", "other"));
        QVERIFY(installMods(f.ctx, {other}).ok);
        QVERIFY(setModEnabled(f.ctx, other.id, false).ok);
        QVERIFY(removeMod(f.ctx, other.id).ok);
        QVERIFY(!removeMod(f.ctx, mod.id).ok);
        QVERIFY(!installMods(f.ctx, {mod}).ok);
        QVERIFY(!applyProfile(f.ctx, {}).ok);
        QCOMPARE(readBytes(path), "user edit");
        QVERIFY(put(path, "new"));
        QVERIFY(setModEnabled(f.ctx, mod.id, false).ok);
        QVERIFY(put(path, "game update"));
        QVERIFY(!setModEnabled(f.ctx, mod.id, true).ok);
        QCOMPARE(readBytes(path), "game update");
        QVERIFY(put(path, "old"));
        const auto payload = modPayload(f.ctx, mod.id);
        QVERIFY(!payload.isEmpty());
        QVERIFY(put(payload + "/item", "bad"));
        QVERIFY(modPayload(f.ctx, mod.id).isEmpty());
        QVERIFY(!setModEnabled(f.ctx, mod.id, true).ok);
        QCOMPARE(readBytes(path), "old");
        QVERIFY(put(payload + "/item", "new"));
        QVERIFY(setModEnabled(f.ctx, mod.id, true).ok);
        QVERIFY(put(QFileInfo(payload).absolutePath() + "/original/item", "bad"));
        QVERIFY(!removeMod(f.ctx, mod.id).ok);
        QCOMPARE(readBytes(path), "new");
    }

    void conflictsAndFailedBatchPreserveState()
    {
        Fixture f;
        QVERIFY(f.init());
        auto one = f.package("one", "Data");
        auto two = f.package("two", "Data");
        QVERIFY(put(one.folder + "/file", "first"));
        QVERIFY(put(two.folder + "/file", "second"));
        QVERIFY(!installMods(f.ctx, {one, two}).ok);
        QVERIFY(installMods(f.ctx, {one}).ok);
        QVERIFY(setModEnabled(f.ctx, one.id, false).ok);
        QVERIFY(!installMods(f.ctx, {two}).ok);
        two.target = "data";
        QVERIFY(!installMods(f.ctx, {two}).ok);
        QVERIFY(setModEnabled(f.ctx, one.id, true).ok);
        QVERIFY(put(one.folder + "/file", "update"));
        two.target = "Z/blocked";
        QVERIFY(put(f.game("Z/blocked"), "unmanaged"));
        const auto ledger = readBytes(f.data("mods.json"));
        QVERIFY(!installMods(f.ctx, {one, two}).ok);
        QCOMPARE(readBytes(f.game("Data/file")), "first");
        QCOMPARE(readBytes(f.game("Z/blocked")), "unmanaged");
        QCOMPARE(readBytes(f.data("mods.json")), ledger);
        const auto payload = modPayload(f.ctx, one.id);
        QVERIFY(!payload.isEmpty());
        QCOMPARE(readBytes(payload + "/file"), "first");
    }

    void recoverInterruptedProfileWithoutOverwritingEdits()
    {
        Fixture f;
        QVERIFY(f.init());
        const auto mod = f.package("one");
        QVERIFY(put(mod.folder + "/a", "A"));
        QVERIFY(put(mod.folder + "/b", "B"));
        QVERIFY(installMods(f.ctx, {mod}).ok);
        const auto before = readBytes(f.data("mods.json"));
        QVERIFY(applyProfile(f.ctx, {}).ok);
        // Replay a crash after game writes, before the ledger rename.
        QVERIFY(QFile::rename(f.data("mods.json"), f.data("mods.pending")));
        QVERIFY(put(f.data("mods.json"), before));
        QVERIFY(put(f.game("b"), "edited"));
        QString error;
        QVERIFY(installedMods(f.ctx, &error).isEmpty());
        QVERIFY(!error.isEmpty());
        QCOMPARE(readBytes(f.game("b")), "edited");
        QCOMPARE(readBytes(f.game("a")), "A");
        QVERIFY(QFileInfo::exists(f.data("mods.pending")));
        QVERIFY(QFile::remove(f.game("b")));
        QCOMPARE(installedMods(f.ctx, &error).size(), 1);
        QVERIFY(error.isEmpty());
        QCOMPARE(readBytes(f.game("b")), "B");
        QVERIFY(!QFileInfo::exists(f.data("mods.pending")));
        QCOMPARE(readBytes(f.data("mods.json")), before);
    }

    void unsafePathsAndInvalidLedger()
    {
        Fixture f;
        QVERIFY(f.init());
        auto mod = f.package("ok");
        QVERIFY(put(mod.folder + "/file", "x"));
        for (const auto& target : QStringList{"../escape", "/absolute", "a//b", "a\\..\\b",
                                              "C:/test", "AUX.txt", "a.", "name:stream"}) {
            mod.target = target;
            QVERIFY2(!installMods(f.ctx, {mod}).ok, qPrintable(target));
        }
        mod.target.clear();
        for (const auto& id : QStringList{"", "bad/id", "a.b", QString(97, 'x')}) {
            mod.id = id;
            QVERIFY(!installMods(f.ctx, {mod}).ok);
        }
        mod.id = "ok";
        auto invalid = f.ctx;
        invalid.dataRoot = f.game("data");
        QVERIFY(!installMods(invalid, {mod}).ok);
        QVERIFY(installMods(f.ctx, {mod}).ok);
        QVERIFY(put(f.data("mods.json"), "{}"));
        QString error;
        QVERIFY(installedMods(f.ctx, &error).isEmpty());
        QVERIFY(!error.isEmpty());
        QVERIFY(!installMods(f.ctx, {mod}).ok);
        QCOMPARE(readBytes(f.game("file")), "x");
    }

    void rejectHardLinks()
    {
        Fixture f;
        QVERIFY(f.init());
        const auto mod = f.package("links");
        QVERIFY(put(mod.folder + "/file", "new"));
        const auto outside = f.temp.filePath("outside");
        QVERIFY(put(outside, "original"));
        std::error_code ec;
        std::filesystem::create_hard_link(QFileInfo(outside).filesystemFilePath(),
                                          QFileInfo(f.game("file")).filesystemFilePath(), ec);
        if (ec)
            QSKIP("Hard links unavailable on this filesystem");
        QVERIFY(!installMods(f.ctx, {mod}).ok);
        QCOMPARE(readBytes(outside), "original");
    }

    void rejectDirectoryLinks()
    {
        Fixture f;
        QVERIFY(f.init());
        const auto mod = f.package("links", "target");
        QVERIFY(put(mod.folder + "/file", "new"));
        const auto outside = f.temp.filePath("outside");
        QVERIFY(put(outside + "/file", "original"));
        std::error_code ec;
        std::filesystem::create_directory_symlink(QFileInfo(outside).filesystemFilePath(),
                                                 QFileInfo(f.game("target")).filesystemFilePath(), ec);
        if (ec)
            QSKIP("Directory links unavailable on this filesystem");
        QVERIFY(!installMods(f.ctx, {mod}).ok);
        QCOMPARE(readBytes(outside + "/file"), "original");
    }
};

QTEST_GUILESS_MAIN(ModStoreTests)
#include "mod_store_tests.moc"
