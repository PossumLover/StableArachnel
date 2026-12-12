// Pins the hand-written file parsers: Steam's binary shortcuts.vdf, installscript.vdf text, the
// streaming JSON row scanner and emulator achievement files. Each table row is a case the parser
// has a branch for, so a refactor that changes any outcome fails here.
#include "achievement_files.h"
#include "installscript_vdf.h"
#include "json_row_scanner.h"
#include "steam_shortcuts_vdf.h"

#include <QFile>
#include <QTemporaryDir>
#include <QtEndian>
#include <QtTest>

#include <algorithm>

using namespace arachnel::core;

namespace {

// Builders for binary VDF: 0x00 object, 0x01 string, 0x02 int32, 0x08 end.
QByteArray cstr(const QByteArray& s) { return s + '\0'; }
QByteArray obj(const QByteArray& key) { return '\x00' + cstr(key); }
QByteArray str(const QByteArray& key, const QByteArray& value) { return '\x01' + cstr(key) + cstr(value); }
QByteArray i32(const QByteArray& key, qint32 value)
{
    char le[4];
    qToLittleEndian(value, le);
    return '\x02' + cstr(key) + QByteArray(le, 4);
}
const QByteArray end("\x08", 1);
QByteArray file(const QByteArray& shortcuts) { return obj("shortcuts") + shortcuts + end + end; }

QString describe(const ShortcutEntry& e)
{
    return QStringLiteral("%1|%2|%3|%4|%5|%6|%7|%8|%9")
        .arg(e.appId).arg(e.appName, e.exe, e.startDir, e.icon, e.shortcutPath, e.launchOptions,
                          e.flatpakAppId, e.devkitGameId)
        + QStringLiteral("|%1,%2,%3,%4,%5,%6,%7|")
              .arg(e.isHidden).arg(e.allowDesktopConfig).arg(e.allowOverlay).arg(e.openVr).arg(e.devkit)
              .arg(e.devkitOverrideAppId).arg(e.lastPlayTime)
        + e.tags.join(QLatin1Char(','));
}

QStringList describeAll(const QVector<ShortcutEntry>& entries)
{
    QStringList out;
    for (const auto& e : entries)
        out << describe(e);
    return out;
}

QString describeRegistry(const QVector<InstallScriptRegistryValue>& values)
{
    QStringList out;
    for (const auto& v : values)
        out << QStringLiteral("%1|%2|%3|%4").arg(v.rootKey, v.subKey, v.valueName,
                                               v.isDword ? QStringLiteral("dword:%1").arg(v.dwordValue)
                                                         : QStringLiteral("sz:") + v.stringValue);
    return out.join(QLatin1Char('\n'));
}

QString describeUnlocks(const QHash<QString, qint64>& unlocks)
{
    QStringList out;
    for (auto it = unlocks.cbegin(); it != unlocks.cend(); ++it)
        out << QStringLiteral("%1=%2").arg(it.key()).arg(it.value());
    std::sort(out.begin(), out.end());
    return out.join(QLatin1Char(';'));
}

} // namespace

class ParserTests : public QObject {
    Q_OBJECT

private slots:
    void runKeyInWineRegistry()
    {
        // Wine doubles every backslash in its registry files.
        QTemporaryDir prefix;
        QVERIFY(prefix.isValid());
        QFile reg(prefix.filePath("system.reg"));
        QVERIFY(reg.open(QIODevice::WriteOnly));
        reg.write("WINE REGISTRY Version 2\n\n[Software\\\\Valve\\\\Steam\\\\Apps\\\\CommonRedist\\\\OpenAL] 1700000000\n"
                  "\"2.0.7.0\"=dword:00000001\n");
        reg.close();
        const auto steps = parseInstallScriptRunProcess(
            "\"Run Process\" { \"OpenAL\" { \"HasRunKey\" \"HKEY_LOCAL_MACHINE\\\\Software\\\\Valve\\\\Steam"
            "\\\\Apps\\\\CommonRedist\\\\OpenAL\" \"process 1\" \"%INSTALLDIR%\\\\oalinst.exe\" } }");
        QCOMPARE(steps.size(), 1);
        QVERIFY(prefixHasRunKey(prefix.path(), steps.first().hasRunKey));
        QVERIFY(prefixHasRunKey(prefix.path(), steps.first().hasRunKey.toUpper()));
        QVERIFY(!prefixHasRunKey(prefix.path(), QString(steps.first().hasRunKey).replace("OpenAL", "XNA")));
        QVERIFY(!prefixHasRunKey(prefix.path(), QString()));
        // Only the whole key: not the start of a longer name, and not its parent.
        QVERIFY(!prefixHasRunKey(prefix.path(), QString(steps.first().hasRunKey).replace("OpenAL", "Open")));
        QVERIFY(!prefixHasRunKey(prefix.path(), QString(steps.first().hasRunKey).remove("\\OpenAL")));
    }

    void shortcutsRoundTrip()
    {
        ShortcutEntry a;
        a.appId = 0x80001234u;
        a.appName = QStringLiteral("Café Game");
        a.exe = QStringLiteral("\"C:\\Games\\café\\game.exe\"");
        a.startDir = QStringLiteral("\"C:\\Games\\café\"");
        a.icon = QStringLiteral("C:\\Games\\café\\game.exe");
        a.shortcutPath = QStringLiteral("x.lnk");
        a.launchOptions = QStringLiteral("-dx11 --name \"a b\"");
        a.flatpakAppId = QStringLiteral("org.x");
        a.devkitGameId = QStringLiteral("dk");
        a.isHidden = 1;
        a.allowDesktopConfig = 0;
        a.allowOverlay = 0;
        a.openVr = 1;
        a.devkit = 1;
        a.devkitOverrideAppId = -5;
        a.lastPlayTime = 1700000000;
        a.tags = {QStringLiteral("Arachnel"), QStringLiteral("favorite")};
        ShortcutEntry b;
        b.appName = QStringLiteral("Second");
        const auto parsed = parseShortcutsVdf(serializeShortcutsVdf({a, b}));
        QCOMPARE(describeAll(parsed), describeAll({a, b}));
        QCOMPARE(parseShortcutsVdf(serializeShortcutsVdf({})).size(), 0);
    }

    void shortcutsParse_data()
    {
        QTest::addColumn<QByteArray>("data");
        QTest::addColumn<QStringList>("expected");
        const QString defaults = QStringLiteral("|0,1,1,0,0,0,0|");
        const auto only = [&](const QString& head, const QString& tags = {}) {
            return QStringList{head + defaults + tags};
        };

        QTest::newRow("string fields by exact name")
            << file(obj("0") + str("AppName", "A") + str("Exe", "e") + str("StartDir", "s")
                    + str("ShortcutPath", "p") + str("LaunchOptions", "l") + str("FlatpakAppID", "f")
                    + str("DevkitGameID", "d") + end)
            << only(QStringLiteral("0|A|e|s||p|l|f|d"));
        QTest::newRow("icon and appid ignore case")
            << file(obj("0") + str("ICON", "i") + i32("AppID", -1) + end)
            << only(QStringLiteral("4294967295||||i||||"));
        QTest::newRow("other names are case-sensitive")
            << file(obj("0") + str("appname", "x") + str("exe", "y") + i32("ishidden", 1) + str("Unknown", "z") + end)
            << only(QStringLiteral("0||||||||"));
        QTest::newRow("int fields")
            << file(obj("0") + i32("IsHidden", 1) + i32("AllowDesktopConfig", 0) + i32("AllowOverlay", 0)
                    + i32("OpenVR", 1) + i32("Devkit", 2) + i32("DevkitOverrideAppID", 3) + i32("LastPlayTime", 4)
                    + i32("Other", 9) + end)
            << QStringList{QStringLiteral("0|||||||||1,0,0,1,2,3,4|")};
        QTest::newRow("tags, key ignores case")
            << file(obj("0") + obj("Tags") + str("0", "one") + str("1", "two") + end + end)
            << only(QStringLiteral("0||||||||"), QStringLiteral("one,two"));
        QTest::newRow("other nested objects are read but not kept as tags")
            << file(obj("0") + obj("extra") + str("0", "x") + i32("n", 1) + end + end)
            << only(QStringLiteral("0||||||||"));
        QTest::newRow("deeper nesting inside a nested object is skipped")
            << file(obj("0") + obj("tags") + str("0", "kept") + obj("deep") + str("a", "b") + i32("c", 1)
                    + obj("deeper") + end + end + str("1", "also") + end + str("AppName", "N") + end)
            << only(QStringLiteral("0|N|||||||"), QStringLiteral("kept,also"));
        QTest::newRow("int inside tags is skipped")
            << file(obj("0") + obj("tags") + i32("x", 5) + str("0", "t") + end + end)
            << only(QStringLiteral("0||||||||"), QStringLiteral("t"));
        QTest::newRow("later tags object replaces earlier")
            << file(obj("0") + obj("tags") + str("0", "a") + end + obj("tags") + str("0", "b") + end + end)
            << only(QStringLiteral("0||||||||"), QStringLiteral("b"));
        QTest::newRow("two shortcuts, any index key")
            << file(obj("7") + str("AppName", "A") + end + obj("x") + str("AppName", "B") + end)
            << QStringList{QStringLiteral("0|A|||||||") + defaults, QStringLiteral("0|B|||||||") + defaults};
        QTest::newRow("missing final root end still parses")
            << QByteArray(obj("shortcuts") + obj("0") + str("AppName", "A") + end + end)
            << only(QStringLiteral("0|A|||||||"));
        QTest::newRow("shortcuts map ends at end of data")
            << QByteArray(obj("shortcuts") + obj("0") + str("AppName", "A") + end)
            << only(QStringLiteral("0|A|||||||"));

        const QStringList none;
        QTest::newRow("shorter than 12 bytes") << QByteArray(obj("shortcuts")) << none;
        QTest::newRow("does not start with an object") << QByteArray('\x01' + cstr("shortcuts") + end + end + end) << none;
        QTest::newRow("root is not shortcuts") << file(obj("0") + end).replace("shortcuts", "shortcutz") << none;
        QTest::newRow("root name unterminated") << QByteArray("\x00shortcuts-and-more", 19) << none;
        QTest::newRow("entry is not an object") << file(str("0", "x")) << none;
        QTest::newRow("entry key unterminated") << QByteArray(obj("shortcuts") + '\x00' + "0123456789") << none;
        QTest::newRow("entry without end") << QByteArray(obj("shortcuts") + obj("0") + str("AppName", "A")) << none;
        QTest::newRow("unknown field type") << file(obj("0") + '\x03' + cstr("x") + end) << none;
        QTest::newRow("field key unterminated") << QByteArray(obj("shortcuts") + obj("0") + '\x01' + "AppName") << none;
        QTest::newRow("string value unterminated")
            << QByteArray(obj("shortcuts") + obj("0") + '\x01' + cstr("AppName") + "Abc") << none;
        QTest::newRow("int truncated") << QByteArray(obj("shortcuts") + obj("0") + '\x02' + cstr("IsHidden") + "\x01\x00")
                                       << none;
        QTest::newRow("bad shortcut drops the good ones")
            << file(obj("0") + str("AppName", "A") + end + obj("1") + '\x03' + cstr("x") + end) << none;
        QTest::newRow("unknown type inside tags") << file(obj("0") + obj("tags") + '\x05' + cstr("x") + end + end) << none;
        QTest::newRow("tags key unterminated")
            << QByteArray(obj("shortcuts") + obj("0") + obj("tags") + '\x01' + "abc") << none;
        QTest::newRow("tags value unterminated")
            << QByteArray(obj("shortcuts") + obj("0") + obj("tags") + '\x01' + cstr("0") + "abc") << none;
        QTest::newRow("tags int truncated")
            << QByteArray(obj("shortcuts") + obj("0") + obj("tags") + '\x02' + cstr("0") + "ab") << none;
        QTest::newRow("deep key unterminated")
            << QByteArray(obj("shortcuts") + obj("0") + obj("tags") + obj("d") + '\x01' + "abc") << none;
        QTest::newRow("deep value unterminated")
            << QByteArray(obj("shortcuts") + obj("0") + obj("tags") + obj("d") + '\x01' + cstr("k") + "abc") << none;
        QTest::newRow("deep int truncated")
            << QByteArray(obj("shortcuts") + obj("0") + obj("tags") + obj("d") + '\x02' + cstr("k") + "ab") << none;
        QTest::newRow("deep unknown types are skipped by name")
            << file(obj("0") + obj("tags") + obj("d") + '\x07' + cstr("k") + end + str("0", "t") + end + end)
            << only(QStringLiteral("0||||||||"), QStringLiteral("t"));
        // An int whose bytes look like end markers must still be stepped over as data.
        QTest::newRow("deep int bytes are skipped, not read")
            << file(obj("0") + obj("tags") + obj("d") + i32("k", 0x08080808) + end + str("0", "t") + end + end)
            << only(QStringLiteral("0||||||||"), QStringLiteral("t"));
        QTest::newRow("tags run to end of data")
            << QByteArray(obj("shortcuts") + obj("0") + obj("tags") + str("0", "t") + str("1", "u")) << none;
    }

    void shortcutsParse()
    {
        QFETCH(QByteArray, data);
        QFETCH(QStringList, expected);
        QCOMPARE(describeAll(parseShortcutsVdf(data)), expected);
    }

    void installScriptRegistry_data()
    {
        QTest::addColumn<QString>("vdf");
        QTest::addColumn<QString>("expected");
        QTest::newRow("quoted, escapes, locale block and dword")
            << QStringLiteral(
                   "\"InstallScript\"\r\n{\r\n  // a comment { \"not\" }\r\n  \"Registry\"\n  {\n"
                   "    \"HKEY_LOCAL_MACHINE\\\\Software\\\\Game\"\n    {\n"
                   "      \"string\" { \"english\" { \"Language\" \"en\" \"inner\" { \"x\" \"y\" } }"
                   " \"Path\" \"%INSTALLDIR%\\\\bin \\\"q\\\" \\n\" }\n"
                   "      \"DWORD\" { \"Installed\" \"1\" \"Bad\" \"x\" \"Nested\" { } }\n"
                   "      \"binary\" { \"B\" \"00\" }\n    }\n  }\n}\n")
            << QStringLiteral("HKEY_LOCAL_MACHINE|Software\\Game|Language|sz:en\n"
                              "HKEY_LOCAL_MACHINE|Software\\Game|Path|sz:%INSTALLDIR%\\bin \"q\" \\n\n"
                              "HKEY_LOCAL_MACHINE|Software\\Game|Installed|dword:1\n"
                              "HKEY_LOCAL_MACHINE|Software\\Game|Bad|dword:0");
        QTest::newRow("unquoted words, braces touching, forward slash")
            << QStringLiteral("registry{HKCU/Software/X{dword{V 7}} plain value}")
            << QStringLiteral("HKCU|Software/X|V|dword:7");
        QTest::newRow("first separator of either kind splits root")
            << QStringLiteral("Registry { \" HKCU/a\\\\b \" { string { n v } } \"NoSub\" { string { m w } } \"\\\\lead\" { string { o p } } }")
            << QStringLiteral("HKCU|a\\b|n|sz:v\nNoSub||m|sz:w\n\\lead||o|sz:p");
        QTest::newRow("registry found nested anywhere, first one wins")
            << QStringLiteral("a { b { REGISTRY { K { string { x 1 } } } } } registry { L { string { y 2 } } }")
            << QStringLiteral("K||x|sz:1");
        QTest::newRow("registry as a plain value is still the node")
            << QStringLiteral("registry nope other { registry { K { string { x 1 } } } }")
            << QString();
        QTest::newRow("unterminated string runs to end")
            << QStringLiteral("registry { K { string { name \"open value") << QStringLiteral("K||name|sz:open value");
        QTest::newRow("trailing key without value is dropped")
            << QStringLiteral("registry { K { string { a 1 dangling") << QStringLiteral("K||a|sz:1");
        // The key is dropped and the brace closes "string", so b lands beside it, not in it.
        QTest::newRow("key directly before a close brace ends its block")
            << QStringLiteral("registry { K { string { a } b 2 } }") << QString();
        QTest::newRow("comment to end of text and CR line end")
            << QStringLiteral("registry { K { string { a 1 // tail\r b 2 } } } // end")
            << QStringLiteral("K||a|sz:1\nK||b|sz:2");
        QTest::newRow("single slash is a word") << QStringLiteral("registry { K { string { a /x } } }")
                                                << QStringLiteral("K||a|sz:/x");
        QTest::newRow("backslash not before quote or backslash is kept")
            << QStringLiteral("registry { K { string { a \"x\\ty\\\\\" } } }") << QStringLiteral("K||a|sz:x\\ty\\");
        QTest::newRow("backslash at end of text") << QStringLiteral("registry { K { string { a \"x\\") << QStringLiteral("K||a|sz:x\\");
        QTest::newRow("no registry") << QStringLiteral("InstallScript { Run { a b } }") << QString();
        QTest::newRow("empty text") << QString() << QString();
        QTest::newRow("whitespace only") << QStringLiteral(" \t\r\n ") << QString();
    }

    void installScriptRegistry()
    {
        QFETCH(QString, vdf);
        QFETCH(QString, expected);
        QCOMPARE(describeRegistry(parseInstallScriptRegistry(vdf)), expected);
    }

    void jsonSkipValue_data()
    {
        QTest::addColumn<QByteArray>("json");
        QTest::addColumn<int>("start");
        QTest::addColumn<int>("expected");
        QTest::newRow("past end") << QByteArray("1") << 1 << -1;
        QTest::newRow("empty") << QByteArray() << 0 << -1;
        QTest::newRow("string") << QByteArray("\"ab\",") << 0 << 4;
        QTest::newRow("string with escaped quote") << QByteArray("\"a\\\"b\"x") << 0 << 6;
        QTest::newRow("string with escaped backslash") << QByteArray("\"a\\\\\"x") << 0 << 5;
        QTest::newRow("string unterminated") << QByteArray("\"abc") << 0 << -1;
        QTest::newRow("string ending in backslash") << QByteArray("\"a\\") << 0 << -1;
        QTest::newRow("object") << QByteArray("{\"a\":1} ") << 0 << 7;
        QTest::newRow("nested mixed") << QByteArray("[{\"a\":[1,{}]},2]x") << 0 << 16;
        QTest::newRow("braces inside strings") << QByteArray("{\"a\":\"}]\\\"{\"}x") << 0 << 13;
        QTest::newRow("array unterminated") << QByteArray("[1,[2]") << 0 << -1;
        QTest::newRow("mismatched closer still counts") << QByteArray("{]") << 0 << 2;
        QTest::newRow("escape inside nested string") << QByteArray("[\"\\\\\"]") << 0 << 6;
        QTest::newRow("from the middle") << QByteArray("[1,{\"b\":2}]") << 3 << 10;
        QTest::newRow("number to comma") << QByteArray("123,4") << 0 << 3;
        QTest::newRow("literal to bracket") << QByteArray("true]") << 0 << 4;
        QTest::newRow("literal to brace") << QByteArray("null}") << 0 << 4;
        QTest::newRow("literal to space") << QByteArray("false x") << 0 << 5;
        QTest::newRow("literal to newline") << QByteArray("1\n") << 0 << 1;
        QTest::newRow("literal to CR") << QByteArray("1\r") << 0 << 1;
        QTest::newRow("literal to tab") << QByteArray("1\t") << 0 << 1;
        QTest::newRow("literal to end") << QByteArray("-1.5e3") << 0 << 6;
        QTest::newRow("delimiter first") << QByteArray(",") << 0 << 0;
    }

    void jsonSkipValue()
    {
        QFETCH(QByteArray, json);
        QFETCH(int, start);
        QFETCH(int, expected);
        QCOMPARE(jsonrows::skipValue(json.constData(), json.size(), start), qsizetype(expected));
    }

    void achievementUnlocks_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<QByteArray>("content");
        QTest::addColumn<bool>("valid");
        QTest::addColumn<QString>("unlocks");
        QTest::newRow("json object")
            << "achievements.json"
            << QByteArray(R"({"A":{"earned":true,"earned_time":1700000000},"B":{"earned":1,"earned_time":"5"},)"
                          R"("C":{"earned":false,"earned_time":1},"D":{"earned":2},"E":{"earned":true,"earned_time":-4},)"
                          R"("F":{"earned":true,"earned_time":100000000000},"G":{"earned":true,"earned_time":99999999999}})")
            << true << "A=1700000000000;B=5000;E=0;F=0;G=99999999999000";
        QTest::newRow("json object without earned anywhere") << "a.JSON" << QByteArray(R"({"A":{"x":1}})") << false << "";
        QTest::newRow("json object entry that is not an object") << "a.json" << QByteArray(R"({"A":3,"B":{"earned":true}})")
                                                                 << true << "B=0";
        QTest::newRow("json empty object") << "a.json" << QByteArray("{}") << true << "";
        QTest::newRow("json empty array") << "a.json" << QByteArray("[]") << true << "";
        QTest::newRow("json array")
            << "a.json"
            << QByteArray(R"([{"name":"A","earned":true,"earned_time":2},{"earned":true},{"name":"C","earned":0},5])")
            << true << "A=2000";
        QTest::newRow("json array with no names") << "a.json" << QByteArray(R"([{"earned":true}])") << false << "";
        QTest::newRow("json scalar") << "a.json" << QByteArray("3") << false << "";
        QTest::newRow("json broken") << "a.json" << QByteArray("{") << false << "";
        QTest::newRow("ini")
            << "achievements.ini"
            << QByteArray("\xEF\xBB\xBF; comment\n# also\n[Ach1]\nAchieved=1\nTimestamp = 10\n\n[Ach2]\r\n"
                          "achieved=TRUE\r\nTimeUnlocked=20\r\n[Ach3]\nAchieved=1\nUnlockTime=30\n"
                          "[Ach4]\nAchieved=0\nTimestamp=40\n[Ach5]\nAchieved=1\n[Ach6]\nAchieved=1\nTimestamp=\nunlocktime=60\n"
                          "[Ach7]\nAchieved=yes\n[NoAch]\nTimestamp=5\n[Ach8]\nAchieved = 1 \n =x\nTimestamp=abc\n")
            << true << "Ach1=10000;Ach2=20000;Ach3=30000;Ach5=0;Ach6=60000;Ach8=0";
        QTest::newRow("ini timestamp beats the other time keys")
            << "a.ini" << QByteArray("[A]\nAchieved=1\nUnlockTime=30\nTimeUnlocked=20\nTimestamp=10\n[B]\nAchieved=1\nUnlockTime=30\nTimeUnlocked=20\n")
            << true << "A=10000;B=20000";
        QTest::newRow("ini keys before any section are ignored") << "a.ini" << QByteArray("Achieved=1\n[A]\nx=1\n") << false << "";
        QTest::newRow("ini all locked is still valid") << "a.ini" << QByteArray("[A]\nAchieved=0\n") << true << "";
        QTest::newRow("ini bracket line needs both ends") << "a.ini" << QByteArray("[A\nAchieved=1\n") << false << "";
        QTest::newRow("ini last value for a key wins")
            << "a.ini" << QByteArray("[A]\nAchieved=1\nAchieved=0\n[B]\nAchieved=0\n[B]\nAchieved=1\n") << true << "B=0";
        QTest::newRow("other suffix is read as ini") << "Stats.txt" << QByteArray("[A]\nachieved=true\n") << true << "A=0";
        QTest::newRow("empty file") << "a.ini" << QByteArray() << false << "";
    }

    void achievementUnlocks()
    {
        QFETCH(QString, name);
        QFETCH(QByteArray, content);
        QFETCH(bool, valid);
        QFETCH(QString, unlocks);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QFile out(dir.filePath(name));
        QVERIFY(out.open(QIODevice::WriteOnly));
        out.write(content);
        out.close();
        bool readValid = !valid;
        QCOMPARE(describeUnlocks(readAchievementUnlocks(out.fileName(), &readValid)), unlocks);
        QCOMPARE(readValid, valid);
    }

    void achievementUnlocksRefusesMissingAndHugeFiles()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        bool valid = true;
        QVERIFY(readAchievementUnlocks(dir.filePath("missing.ini"), &valid).isEmpty());
        QVERIFY(!valid);
        QFile big(dir.filePath("big.ini"));
        QVERIFY(big.open(QIODevice::WriteOnly));
        const QByteArray head("[A]\nAchieved=1\n");
        big.write(head + QByteArray(4 * 1024 * 1024 - head.size(), ' '));
        big.close();
        valid = false;
        QCOMPARE(describeUnlocks(readAchievementUnlocks(big.fileName(), &valid)), QString("A=0"));
        QVERIFY(valid);
        QVERIFY(big.open(QIODevice::Append));
        big.write(" ");
        big.close();
        valid = true;
        QVERIFY(readAchievementUnlocks(big.fileName(), &valid).isEmpty());
        QVERIFY(!valid);
    }
};

QTEST_GUILESS_MAIN(ParserTests)
#include "parser_tests.moc"
