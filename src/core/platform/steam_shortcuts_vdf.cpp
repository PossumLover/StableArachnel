#include "steam_shortcuts_vdf.h"

#include <QtEndian>

#include <utility>

namespace arachnel::core {

namespace {

bool readCString(const QByteArray& data, int& pos, QByteArray* out)
{
    const int end = data.indexOf('\0', pos);
    if (end < 0)
        return false;
    if (out)
        *out = data.mid(pos, end - pos);
    pos = end + 1;
    return true;
}

bool skipInt32(const QByteArray& data, int& pos)
{
    if (pos + 4 > data.size())
        return false;
    pos += 4;
    return true;
}

// Skips an object nested inside another nested object; Steam itself never writes these.
bool skipNestedObject(const QByteArray& data, int& pos)
{
    int depth = 1;
    while (pos < data.size() && depth > 0) {
        const char type = data.at(pos++);
        if (type == '\x08') {
            --depth;
            continue;
        }
        if (!readCString(data, pos, nullptr))
            return false;
        if (type == '\x01' && !readCString(data, pos, nullptr))
            return false;
        if (type == '\x02' && !skipInt32(data, pos))
            return false;
        if (type == '\x00')
            ++depth;
    }
    return true;
}

// Reads a nested object such as "tags", keeping its string values in order.
bool readNestedStrings(const QByteArray& data, int& pos, QStringList* values)
{
    while (pos < data.size()) {
        const char type = data.at(pos++);
        if (type == '\x08')
            return true;
        if (!readCString(data, pos, nullptr))
            return false;
        QByteArray value;
        if (type == '\x01') {
            if (!readCString(data, pos, &value))
                return false;
            values->append(QString::fromUtf8(value));
        } else if (type == '\x02') {
            if (!skipInt32(data, pos))
                return false;
        } else if (type != '\x00' || !skipNestedObject(data, pos)) {
            return false;
        }
    }
    return true;
}

void setStringField(ShortcutEntry* entry, const QString& key, const QString& value)
{
    if (key.compare(QLatin1String("icon"), Qt::CaseInsensitive) == 0) {
        entry->icon = value;
        return;
    }
    static const std::pair<QLatin1String, QString ShortcutEntry::*> fields[] = {
        {QLatin1String("AppName"), &ShortcutEntry::appName},
        {QLatin1String("Exe"), &ShortcutEntry::exe},
        {QLatin1String("StartDir"), &ShortcutEntry::startDir},
        {QLatin1String("ShortcutPath"), &ShortcutEntry::shortcutPath},
        {QLatin1String("LaunchOptions"), &ShortcutEntry::launchOptions},
        {QLatin1String("FlatpakAppID"), &ShortcutEntry::flatpakAppId},
        {QLatin1String("DevkitGameID"), &ShortcutEntry::devkitGameId},
    };
    for (const auto& [name, member] : fields) {
        if (key == name)
            entry->*member = value;
    }
}

void setIntField(ShortcutEntry* entry, const QString& key, qint32 value)
{
    if (key.compare(QLatin1String("appid"), Qt::CaseInsensitive) == 0) {
        entry->appId = static_cast<quint32>(value);
        return;
    }
    static const std::pair<QLatin1String, qint32 ShortcutEntry::*> fields[] = {
        {QLatin1String("IsHidden"), &ShortcutEntry::isHidden},
        {QLatin1String("AllowDesktopConfig"), &ShortcutEntry::allowDesktopConfig},
        {QLatin1String("AllowOverlay"), &ShortcutEntry::allowOverlay},
        {QLatin1String("OpenVR"), &ShortcutEntry::openVr},
        {QLatin1String("Devkit"), &ShortcutEntry::devkit},
        {QLatin1String("DevkitOverrideAppID"), &ShortcutEntry::devkitOverrideAppId},
        {QLatin1String("LastPlayTime"), &ShortcutEntry::lastPlayTime},
    };
    for (const auto& [name, member] : fields) {
        if (key == name)
            entry->*member = value;
    }
}

bool parseShortcutObject(const QByteArray& data, int& pos, ShortcutEntry* entry)
{
    while (pos < data.size()) {
        const char type = data.at(pos++);
        if (type == '\x08')
            return true;
        QByteArray key;
        if (!readCString(data, pos, &key))
            return false;
        const QString keyStr = QString::fromUtf8(key);
        if (type == '\x00') {
            QStringList tags;
            if (!readNestedStrings(data, pos, &tags))
                return false;
            if (keyStr.compare(QStringLiteral("tags"), Qt::CaseInsensitive) == 0)
                entry->tags = tags;
        } else if (type == '\x01') {
            QByteArray value;
            if (!readCString(data, pos, &value))
                return false;
            setStringField(entry, keyStr, QString::fromUtf8(value));
        } else if (type == '\x02') {
            if (pos + 4 > data.size())
                return false;
            setIntField(entry, keyStr,
                        qFromLittleEndian<qint32>(reinterpret_cast<const uchar*>(data.constData() + pos)));
            pos += 4;
        } else {
            return false;
        }
    }
    return false;
}

void writeCString(QByteArray* out, const QByteArray& s)
{
    out->append(s);
    out->append('\0');
}

void writeStringField(QByteArray* out, const char* key, const QString& value)
{
    out->append('\x01');
    writeCString(out, key);
    writeCString(out, value.toUtf8());
}

void writeIntField(QByteArray* out, const char* key, qint32 value)
{
    out->append('\x02');
    writeCString(out, key);
    char le[4];
    qToLittleEndian(value, le);
    out->append(le, 4);
}

} // namespace

QVector<ShortcutEntry> parseShortcutsVdf(const QByteArray& data)
{
    QVector<ShortcutEntry> out;
    if (data.size() < 12)
        return out;

    int pos = 0;
    if (data.at(pos) != '\x00')
        return out;
    ++pos;
    QByteArray root;
    if (!readCString(data, pos, &root) || root != "shortcuts")
        return out;

    while (pos < data.size()) {
        const char type = data.at(pos++);
        if (type == '\x08')
            break;
        if (type != '\x00')
            return {};
        QByteArray indexKey;
        if (!readCString(data, pos, &indexKey))
            return {};
        ShortcutEntry entry;
        if (!parseShortcutObject(data, pos, &entry))
            return {};
        out.append(entry);
    }
    return out;
}

QByteArray serializeShortcutsVdf(const QVector<ShortcutEntry>& entries)
{
    QByteArray out;
    out.append('\x00');
    writeCString(&out, "shortcuts");
    for (int i = 0; i < entries.size(); ++i) {
        const ShortcutEntry& e = entries.at(i);
        out.append('\x00');
        writeCString(&out, QByteArray::number(i));

        writeIntField(&out, "appid", static_cast<qint32>(e.appId));
        writeStringField(&out, "AppName", e.appName);
        writeStringField(&out, "Exe", e.exe);
        writeStringField(&out, "StartDir", e.startDir);
        writeStringField(&out, "icon", e.icon);
        writeStringField(&out, "ShortcutPath", e.shortcutPath);
        writeStringField(&out, "LaunchOptions", e.launchOptions);
        writeIntField(&out, "IsHidden", e.isHidden);
        writeIntField(&out, "AllowDesktopConfig", e.allowDesktopConfig);
        writeIntField(&out, "AllowOverlay", e.allowOverlay);
        writeIntField(&out, "OpenVR", e.openVr);
        writeIntField(&out, "Devkit", e.devkit);
        writeStringField(&out, "DevkitGameID", e.devkitGameId);
        writeIntField(&out, "DevkitOverrideAppID", e.devkitOverrideAppId);
        writeIntField(&out, "LastPlayTime", e.lastPlayTime);
        writeStringField(&out, "FlatpakAppID", e.flatpakAppId);

        out.append('\x00');
        writeCString(&out, "tags");
        for (int t = 0; t < e.tags.size(); ++t) {
            out.append('\x01');
            writeCString(&out, QByteArray::number(t));
            writeCString(&out, e.tags.at(t).toUtf8());
        }
        out.append('\x08'); // end tags
        out.append('\x08'); // end shortcut
    }
    out.append('\x08'); // end shortcuts map
    out.append('\x08'); // end root map (Steam resets shortcuts.vdf if this is missing)
    return out;
}

} // namespace arachnel::core
