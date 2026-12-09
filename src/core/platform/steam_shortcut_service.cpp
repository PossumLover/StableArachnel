#include "steam_shortcut_service.h"

#include "game_launch_target.h"
#include "steam_shortcuts_vdf.h"

#include <QByteArray>
#include <QDateTime>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSettings>
#include <QUrl>
#include <QtEndian>

namespace arachnel::core {

namespace {

quint32 crc32Ieee(const QByteArray& data)
{
    static quint32 table[256];
    static bool ready = false;
    if (!ready) {
        for (quint32 i = 0; i < 256; ++i) {
            quint32 c = i;
            for (int k = 0; k < 8; ++k)
                c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            table[i] = c;
        }
        ready = true;
    }
    quint32 crc = 0xFFFFFFFFu;
    for (unsigned char b : data)
        crc = table[(crc ^ b) & 0xFFu] ^ (crc >> 8);
    return crc ^ 0xFFFFFFFFu;
}

quint32 steamShortcutAppId(const QString& exePath, const QString& appName)
{
    // Match common tooling: crc32("\"<exe>\"<AppName>") | 0x80000000
    const QString key = QStringLiteral("\"%1\"%2").arg(exePath, appName);
    return crc32Ieee(key.toUtf8()) | 0x80000000u;
}

QString quoteSteamPath(const QString& path)
{
    QString native = QDir::toNativeSeparators(path);
    if (native.startsWith(QLatin1Char('"')) && native.endsWith(QLatin1Char('"')))
        return native;
    return QLatin1Char('"') + native + QLatin1Char('"');
}

QString unquoteSteamPath(QString value)
{
    value = value.trimmed();
    if (value.size() >= 2 && value.startsWith(QLatin1Char('"')) && value.endsWith(QLatin1Char('"')))
        value = value.mid(1, value.size() - 2);
    return QDir::fromNativeSeparators(value);
}


bool downloadUrlToFile(const QString& url, const QString& path)
{
    if (url.isEmpty())
        return false;
    QNetworkAccessManager nam;
    QNetworkRequest request{QUrl(url)};
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Arachnel/0.1"));
    request.setTransferTimeout(20000);
    QNetworkReply* reply = nam.get(request);
    QEventLoop loop;
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    loop.exec();
    const bool ok = reply->error() == QNetworkReply::NoError
        && reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() < 400;
    const QByteArray payload = ok ? reply->readAll() : QByteArray{};
    reply->deleteLater();
    if (!ok || payload.isEmpty())
        return false;
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    file.write(payload);
    return true;
}

bool copyLocalFileUrl(const QString& fileUrl, const QString& destPath)
{
    QString path = fileUrl;
    if (path.startsWith(QStringLiteral("file:")))
        path = QUrl(path).toLocalFile();
    if (path.isEmpty() || !QFileInfo::exists(path))
        return false;
    QDir().mkpath(QFileInfo(destPath).absolutePath());
    QFile::remove(destPath);
    return QFile::copy(path, destPath);
}

void installGridArtwork(const QString& gridDir, quint32 appId, const QString& steamAppId,
                        const QString& coverFileUrl)
{
    QDir().mkpath(gridDir);
    const QString id = QString::number(appId);
    const QString portrait = gridDir + QLatin1Char('/') + id + QStringLiteral("p.jpg");
    const QString landscape = gridDir + QLatin1Char('/') + id + QStringLiteral(".jpg");
    const QString hero = gridDir + QLatin1Char('/') + id + QStringLiteral("_hero.jpg");

    bool gotPortrait = false;
    bool gotLandscape = false;
    bool gotHero = false;

    if (!steamAppId.isEmpty()) {
        const QString base =
            QStringLiteral("https://cdn.akamai.steamstatic.com/steam/apps/%1/").arg(steamAppId);
        gotPortrait = downloadUrlToFile(base + QStringLiteral("library_600x900.jpg"), portrait)
            || downloadUrlToFile(base + QStringLiteral("library_capsule.jpg"), portrait);
        gotLandscape = downloadUrlToFile(base + QStringLiteral("header.jpg"), landscape);
        gotHero = downloadUrlToFile(base + QStringLiteral("library_hero.jpg"), hero)
            || downloadUrlToFile(base + QStringLiteral("header.jpg"), hero);
    }

    if (!gotPortrait && !coverFileUrl.isEmpty())
        gotPortrait = copyLocalFileUrl(coverFileUrl, portrait);
    if (!gotLandscape && gotPortrait)
        QFile::copy(portrait, landscape);
    if (!gotHero && gotLandscape)
        QFile::copy(landscape, hero);
    else if (!gotHero && gotPortrait)
        QFile::copy(portrait, hero);
}

QString newestUserdataConfigDir(const QString& steamRoot)
{
    const QString userdata = steamRoot + QStringLiteral("/userdata");
    QDir dir(userdata);
    if (!dir.exists())
        return {};

    qint64 bestMtime = -1;
    QString bestConfig;
    const QFileInfoList users = dir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QFileInfo& user : users) {
        if (user.fileName() == QLatin1String("0") || user.fileName() == QLatin1String("ac"))
            continue;
        const QString config = user.absoluteFilePath() + QStringLiteral("/config");
        const QString shortcuts = config + QStringLiteral("/shortcuts.vdf");
        const QString local = config + QStringLiteral("/localconfig.vdf");
        qint64 mtime = 0;
        if (QFileInfo::exists(shortcuts))
            mtime = QFileInfo(shortcuts).lastModified().toMSecsSinceEpoch();
        else if (QFileInfo::exists(local))
            mtime = QFileInfo(local).lastModified().toMSecsSinceEpoch();
        else if (QDir(config).exists())
            mtime = QFileInfo(config).lastModified().toMSecsSinceEpoch();
        if (mtime > bestMtime) {
            bestMtime = mtime;
            bestConfig = config;
        }
    }
    return bestConfig;
}

} // namespace

QString findSteamInstallPath()
{
#if defined(Q_OS_WIN)
    const QStringList keys = {
        QStringLiteral("HKEY_CURRENT_USER\\Software\\Valve\\Steam"),
        QStringLiteral("HKEY_LOCAL_MACHINE\\Software\\Valve\\Steam"),
        QStringLiteral("HKEY_LOCAL_MACHINE\\Software\\WOW6432Node\\Valve\\Steam"),
    };
    for (const QString& key : keys) {
        QSettings settings(key, QSettings::NativeFormat);
        const QString path = settings.value(QStringLiteral("SteamPath")).toString();
        if (!path.isEmpty() && QDir(path).exists())
            return QDir::fromNativeSeparators(path);
    }
#endif
    const QStringList fallbacks = {
        QDir::homePath() + QStringLiteral("/.steam/steam"),
        QDir::homePath() + QStringLiteral("/.steam/root"),
        QDir::homePath() + QStringLiteral("/.steam/debian-installation"),
        QDir::homePath() + QStringLiteral("/.local/share/Steam"),
        QDir::homePath()
            + QStringLiteral("/.var/app/com.valvesoftware.Steam/.local/share/Steam"),
        QDir::homePath() + QStringLiteral("/.var/app/com.valvesoftware.Steam/data/Steam"),
    };
    for (const QString& path : fallbacks) {
        if (QDir(path).exists()
            && (QFileInfo::exists(path + QStringLiteral("/steam.sh"))
                || QDir(path + QStringLiteral("/userdata")).exists()
                || QDir(path + QStringLiteral("/steamapps")).exists())) {
            return path;
        }
    }
    return {};
}

QString findSteamShortcutsVdfPath()
{
    const QString steam = findSteamInstallPath();
    if (steam.isEmpty())
        return {};
    const QString config = newestUserdataConfigDir(steam);
    if (config.isEmpty())
        return {};
    return config + QStringLiteral("/shortcuts.vdf");
}

SteamShortcutResult addOrUpdateSteamShortcut(const SteamShortcutRequest& request)
{
    SteamShortcutResult result;
    if (request.target.executable.isEmpty() || !QFileInfo::exists(request.target.executable)) {
        result.error = QStringLiteral("Executable not found");
        return result;
    }

    const QString vdfPath = findSteamShortcutsVdfPath();
    if (vdfPath.isEmpty()) {
        result.error = QStringLiteral("Steam userdata not found");
        return result;
    }

    QVector<ShortcutEntry> entries;
    QFile existing(vdfPath);
    if (existing.exists()) {
        if (!existing.open(QIODevice::ReadOnly)) {
            result.error = QStringLiteral("Could not read shortcuts.vdf");
            return result;
        }
        entries = parseShortcutsVdf(existing.readAll());
        existing.close();
        // If parse failed on non-empty file, refuse to overwrite user data.
        if (entries.isEmpty() && QFileInfo(vdfPath).size() > 16) {
            result.error = QStringLiteral("Could not parse shortcuts.vdf");
            return result;
        }
    }

    const QString exeQuoted = quoteSteamPath(request.target.executable);
    const QString startQuoted = quoteSteamPath(request.target.workingDirectory.isEmpty()
                                                   ? QFileInfo(request.target.executable).absolutePath()
                                                   : request.target.workingDirectory);
    const QString appName = request.target.title;
    const quint32 appId = steamShortcutAppId(unquoteSteamPath(exeQuoted), appName);

    int found = -1;
    for (int i = 0; i < entries.size(); ++i) {
        if (unquoteSteamPath(entries.at(i).exe)
                .compare(request.target.executable, Qt::CaseInsensitive)
            == 0) {
            found = i;
            break;
        }
    }

    ShortcutEntry entry = found >= 0 ? entries.at(found) : ShortcutEntry{};
    entry.appId = appId;
    entry.appName = appName;
    entry.exe = exeQuoted;
    entry.startDir = startQuoted;
    entry.icon = QDir::toNativeSeparators(request.target.executable);
    entry.launchOptions = joinLaunchArguments(request.target.arguments);
    entry.allowDesktopConfig = 1;
    entry.allowOverlay = 1;
    entry.openVr = request.openVr ? 1 : 0;
    if (!entry.tags.contains(QStringLiteral("Arachnel")))
        entry.tags.append(QStringLiteral("Arachnel"));
    if (found >= 0)
        entries[found] = entry;
    else
        entries.append(entry);

    const QString backup = vdfPath + QStringLiteral(".arachnel.bak");
    if (QFileInfo::exists(vdfPath)) {
        QFile::remove(backup);
        QFile::copy(vdfPath, backup);
    }

    QDir().mkpath(QFileInfo(vdfPath).absolutePath());
    // Atomic replace: a truncated/partial shortcuts.vdf makes Steam clear every non-Steam shortcut.
    const QString tmpPath = vdfPath + QStringLiteral(".arachnel.tmp");
    QFile out(tmpPath);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        result.error = QStringLiteral("Could not write shortcuts.vdf");
        return result;
    }
    const QByteArray bytes = serializeShortcutsVdf(entries);
    const bool written = out.write(bytes) == bytes.size() && out.flush();
    out.close();
    if (!written || out.error() != QFileDevice::NoError) {
        // A short write (full disk) would otherwise be renamed over Steam's database.
        QFile::remove(tmpPath);
        result.error = QStringLiteral("Could not write shortcuts.vdf");
        return result;
    }

    QFile::remove(vdfPath);
    if (!QFile::rename(tmpPath, vdfPath)) {
        QFile::remove(tmpPath);
        if (QFileInfo::exists(backup))
            QFile::copy(backup, vdfPath);
        result.error = QStringLiteral("Could not write shortcuts.vdf");
        return result;
    }

    const QString gridDir = QFileInfo(vdfPath).absolutePath() + QStringLiteral("/grid");
    installGridArtwork(gridDir, appId, request.steamAppId, request.coverFileUrl);

    result.ok = true;
    result.shortcutsPath = vdfPath;
    result.gridAppId = appId;
    return result;
}

} // namespace arachnel::core
