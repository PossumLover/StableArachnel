#include "uc_workshop.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QTest>

using namespace arachnel::core;

class UcWorkshopTests : public QObject {
    Q_OBJECT

    QString game, ini, payload;
    QTemporaryDir temp;
    QByteArray read(const QString& path)
    {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }
    void put(const QString& path, const QByteArray& bytes = "data")
    {
        QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(bytes), bytes.size());
    }
    UcWorkshopItem mod() const { return {"42", "Test cursor", "1700000000", payload, {}}; }

private slots:
    void init()
    {
        game = temp.filePath(QString::fromLatin1(QTest::currentTestFunction()));
        ini = game + "/Game/Binaries/Win64/union-crax.ini";
        payload = temp.filePath("payload");
    }
    void exportsDocumentedLayout()
    {
        put(ini, "[Settings]\nAppId=480\n\n[Workshop]\n999=Existing item\n");
        put(payload + "/maps/forest.dat", "trees");
        QVERIFY(writeUcWorkshop(game, ini, {mod()}));
        const auto text = QString::fromUtf8(read(ini));
        QVERIFY(text.contains("[Settings]\nAppId=480\n"));
        QVERIFY(text.contains("Folder=../../../mods/workshop\n"));
        QVERIFY(text.contains("42=Test cursor\n"));
        QVERIFY(text.contains("999=Existing item\n"));
        QVERIFY(!text.contains("ItemIds="));
        QCOMPARE(read(game + "/mods/workshop/42/maps/forest.dat"), QByteArray("trees"));
        QCOMPARE(read(game + "/mods/workshop/42.ini"),
                 QByteArray("[Item]\nTitle=Test cursor\nUpdated=1700000000\n"));
        QVERIFY(read(game + "/mods/workshop/.sprout-uc-workshop.json").contains("sha256") == false);
        QVERIFY(writeUcWorkshop(game, ini, {mod()})); // Idempotent reconciliation.
    }
    void updateDisableAndPreserveEdits()
    {
        put(ini); put(payload + "/file.txt", "version one");
        QVERIFY(writeUcWorkshop(game, ini, {mod()}));
        QVERIFY(read(ini).contains("42=Test cursor"));
        QCOMPARE(read(game + "/mods/workshop/42/file.txt"), QByteArray("version one"));
        QVERIFY(writeUcWorkshop(game, ini, {mod()}));
        QVERIFY(writeUcWorkshop(game, ini, {}));
        QVERIFY(!read(ini).contains("42=Test cursor"));
        QVERIFY(!QFileInfo::exists(game + "/mods/workshop/42/file.txt"));
        QVERIFY(writeUcWorkshop(game, ini, {mod()}));
        put(game + "/mods/workshop/42/file.txt", "user changed");
        QVERIFY(writeUcWorkshop(game, ini, {}));
        QVERIFY(!read(ini).contains("42=Test cursor"));
        QCOMPARE(read(game + "/mods/workshop/42/file.txt"), QByteArray("user changed"));
        QVERIFY(!writeUcWorkshop(game, ini, {mod()})); // Never replace an edited export.
        QCOMPARE(read(game + "/mods/workshop/42/file.txt"), QByteArray("user changed"));
    }
    void previewAndExternalItems()
    {
        put(ini, "[Workshop]\n999=Untouched\n");
        put(payload + "/file.txt", "two");
        auto input = mod();
        input.thumbnail = temp.filePath(QString::fromLatin1(QTest::currentTestFunction()) + "-image.jpg");
        put(input.thumbnail, "jpeg");
        QVERIFY(writeUcWorkshop(game, ini, {input}));
        QVERIFY(read(ini).contains("999=Untouched"));
        QCOMPARE(read(game + "/mods/workshop/42.preview"), QByteArray("jpeg"));
        put(game + "/mods/workshop/42.preview", "user preview");
        QVERIFY(writeUcWorkshop(game, ini, {input}));
        QCOMPARE(read(game + "/mods/workshop/42.preview"), QByteArray("user preview"));
        QVERIFY(writeUcWorkshop(game, ini, {}));
        QCOMPARE(read(game + "/mods/workshop/42.preview"), QByteArray("user preview"));
        QVERIFY(!read(ini).contains("42=Test cursor"));
    }
};

QTEST_GUILESS_MAIN(UcWorkshopTests)
#include "uc_workshop_tests.moc"
