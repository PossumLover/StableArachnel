#include "offline_mode.h"

#include "file_utils.h"
#include "online_fix_overlay.h"
#include "unsteam_overlay.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QRegularExpression>
#include <QSaveFile>

namespace arachnel::core {
namespace {

constexpr auto kState = ".sprout-offline.json";
constexpr auto kBackup = ".sprout-offline-original";
constexpr auto kAppId = "steam_appid.txt";

QString message(const char* text)
{
    return QCoreApplication::translate("OfflineMode", text);
}

QJsonObject readState(const QDir& root)
{
    QFile file(root.filePath(QString::fromLatin1(kState)));
    if (QFileInfo(file).isSymLink() || !file.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}

QString safeDllPath(const QDir& root, const QString& relative)
{
    if (relative.isEmpty() || QDir::isAbsolutePath(relative)
        || QDir::cleanPath(relative) != relative || relative.startsWith(QStringLiteral("../")))
        return {};
    const QFileInfo file(root.filePath(relative));
    const QString name = file.fileName().toLower();
    if (name != QStringLiteral("steam_api64.dll") && name != QStringLiteral("steam_api.dll"))
        return {};
    const QString canonicalParent = file.dir().canonicalPath();
    if (canonicalParent != file.absolutePath() || file.isSymLink()
        || QFileInfo(file.filePath() + QLatin1String(kBackup)).isSymLink())
        return {};
    return file.absoluteFilePath();
}

QByteArray fileData(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > 32 * 1024 * 1024)
        return {};
    const QByteArray data = file.readAll();
    return file.error() == QFileDevice::NoError ? data : QByteArray();
}

bool save(const QString& path, const QByteArray& data)
{
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.commit();
}

QString digest(const QByteArray& data)
{
    return QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
}

QString dllName(int bits)
{
    return bits == 64 ? QStringLiteral("steam_api64.dll") : QStringLiteral("steam_api.dll");
}

/** The Steam API DLL the game loads: beside its executable, else the one nearest the top of the
 *  install. Unity keeps it in <Game>_Data/Plugins and Unreal under Engine/Binaries/ThirdParty. */
QString findSteamApiDll(const QDir& root, const QFileInfo& exe, int bits)
{
    const QFileInfo beside(exe.canonicalPath() + u'/' + dllName(bits));
    if (beside.isFile())
        return beside.absoluteFilePath();
    // Name filters ignore case, as Windows does.
    QString best;
    qsizetype bestDepth = 0;
    QDirIterator it(root.path(), {dllName(bits)}, QDir::Files | QDir::NoSymLinks,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        const qsizetype depth = root.relativeFilePath(path).count(u'/');
        if (best.isEmpty() || depth < bestDepth || (depth == bestDepth && path < best)) {
            best = path;
            bestDepth = depth;
        }
    }
    return best;
}

/** Offline Mode's DLL and app ID file, from its saved state; empty when either is unsafe. */
struct ActiveFiles {
    QString dll;
    QString appId;
};

ActiveFiles activeFiles(const QString& installPath)
{
    if (!offlineModeEnabled(installPath))
        return {};
    const QDir root(QFileInfo(installPath).canonicalFilePath());
    const QString dll = safeDllPath(root, readState(root).value(QStringLiteral("dll")).toString());
    if (dll.isEmpty())
        return {};
    const QString appId = QFileInfo(dll).dir().filePath(QLatin1String(kAppId));
    if (QFileInfo(appId).isSymLink())
        return {};
    return {dll, appId};
}

QString restore(const QDir& root, const QString& statePath, const QJsonObject& state)
{
    const QString dll = safeDllPath(root, state.value(QStringLiteral("dll")).toString());
    if (dll.isEmpty())
        return message("The original Steam API DLL backup is unavailable.");
    const auto original = fileData(dll + QLatin1String(kBackup));
    if (original.isEmpty())
        return message("The original Steam API DLL backup is unavailable.");
    const auto current = fileData(dll);
    const bool usingReplacement = digest(current) == state.value(QStringLiteral("replacement")).toString();
    // A repair or update can replace the offline DLL. Keep the newer game file.
    if ((usingReplacement || !QFileInfo::exists(dll)) && !save(dll, original))
        return message("Could not restore the original Steam API DLL.");

    const QString appIdPath = QFileInfo(dll).dir().filePath(QLatin1String(kAppId));
    if (QFileInfo(appIdPath).isSymLink())
        return message("Could not restore the previous Steam app ID file.");
    if (state.value(QStringLiteral("onlineFix")).toBool()) {
        if (fileData(appIdPath) == state.value(QStringLiteral("appId")).toString().toLatin1()
            && !QFile::remove(appIdPath))
            return message("Could not restore the previous Steam app ID file.");
        QString error;
        if (!setOnlineFixOverlayEnabled(root.path(), true, &error))
            return error;
    }
    if (state.contains(QStringLiteral("originalAppId"))) {
        const auto previous = QByteArray::fromBase64(state.value(QStringLiteral("originalAppId")).toString().toLatin1());
        if (!save(appIdPath, previous))
            return message("Could not restore the previous Steam app ID file.");
    } else if (!state.value(QStringLiteral("onlineFix")).toBool()
               && QFileInfo::exists(appIdPath) && !QFile::remove(appIdPath)) {
        return message("Could not remove the Offline Mode Steam app ID file.");
    }

    if (!QFile::remove(statePath))
        return message("Could not clear the Offline Mode settings.");
    QFile::remove(dll + QLatin1String(kBackup));
    return {};
}

QString enableOfflineMode(const QDir& root, const QString& statePath, const QString& executable,
                          const QString& appId, const QString& replacement)
{
    static const QRegularExpression steamId(QStringLiteral("^[1-9][0-9]{0,9}$"));
    const QFileInfo exe(executable);
    const int bits = peImageBits(executable);
    if (!steamId.match(appId).hasMatch() || (bits != 32 && bits != 64)
        || peImageBits(replacement) != bits)
        return message("Choose a Steam API DLL that matches the game's Windows executable.");
    if (detectUnsteamOverlay(root.path()).enabled)
        return message("Turn off Unsteam before enabling Offline Mode.");

    const QString found = findSteamApiDll(root, exe, bits);
    if (found.isEmpty()) {
        return QCoreApplication::translate("OfflineMode", "This game has no %1 for Offline Mode to replace.")
            .arg(dllName(bits));
    }
    const QString relative = root.relativeFilePath(found);
    const QString dll = safeDllPath(root, relative);
    if (dll.isEmpty())
        return message("Could not safely back up the game's existing Steam API files.");
    const QString backup = dll + QLatin1String(kBackup);
    // The emulator reads the app ID from beside its DLL, which restore() also expects.
    const QString appIdPath = QFileInfo(dll).dir().filePath(QLatin1String(kAppId));
    const QByteArray original = fileData(dll);
    const QByteArray incoming = fileData(replacement);
    if (original.isEmpty() || incoming.isEmpty() || QFileInfo(appIdPath).isSymLink())
        return message("Could not safely back up the game's existing Steam API files.");
    // An interruption after writing the backup but before saving state leaves an
    // orphan backup. Reuse it only if the original file is still intact.
    const bool backedUp = QFileInfo::exists(backup);
    if (backedUp && fileData(backup) != original)
        return message("Could not safely back up the game's existing Steam API files.");

    const bool online = detectOnlineFixOverlay(root.path()).enabled;
    QJsonObject state{{QStringLiteral("dll"), relative}, {QStringLiteral("replacement"), digest(incoming)},
                      {QStringLiteral("appId"), appId}, {QStringLiteral("onlineFix"), online}};
    if (QFileInfo::exists(appIdPath))
        state.insert(QStringLiteral("originalAppId"), QString::fromLatin1(fileData(appIdPath).toBase64()));
    if (!backedUp && !save(backup, original))
        return message("Could not back up the original Steam API DLL.");
    if (!save(statePath, QJsonDocument(state).toJson())) {
        if (!backedUp)
            QFile::remove(backup);
        return message("Could not save the Offline Mode settings.");
    }

    QString error;
    if ((!online || setOnlineFixOverlayEnabled(root.path(), false, &error))
        && save(dll, incoming) && save(appIdPath, appId.toLatin1()))
        return {};
    const QString restoreError = restore(root, statePath, state);
    if (!restoreError.isEmpty())
        return restoreError;
    return error.isEmpty() ? message("Could not install the Offline Mode DLL.") : error;
}

} // namespace

QString bundledOfflineDll(const QString& executable)
{
    switch (peImageBits(executable)) {
    case 32:
        return QStringLiteral(":/offline-mode/x86/steam_api.dll");
    case 64:
        return QStringLiteral(":/offline-mode/x64/steam_api64.dll");
    default:
        return {};
    }
}

bool offlineModeEnabled(const QString& installPath)
{
    return !installPath.isEmpty() && QFileInfo::exists(QDir(installPath).filePath(QLatin1String(kState)));
}

QString activeOfflineDll(const QString& installPath)
{
    const ActiveFiles files = activeFiles(installPath);
    if (files.dll.isEmpty())
        return {};
    const QDir root(QFileInfo(installPath).canonicalFilePath());
    const auto state = readState(root);
    if (fileData(files.appId) != state.value(QStringLiteral("appId")).toString().toLatin1()
        || digest(fileData(files.dll)) != state.value(QStringLiteral("replacement")).toString())
        return {};
    return files.dll;
}

QString offlineModeAppIdFile(const QString& installPath)
{
    return activeFiles(installPath).appId;
}

QString changeOfflineMode(const QString& installPath, const QString& executable,
                          const QString& appId, const QString& replacement)
{
    const QString canonical = QFileInfo(installPath).canonicalFilePath();
    if (canonical.isEmpty() || !QFileInfo(canonical).isDir())
        return message("The game installation is unavailable.");
    const QDir root(canonical);
    const QString statePath = root.filePath(QLatin1String(kState));
    QLockFile lock(statePath + QStringLiteral(".lock"));
    if (!lock.tryLock())
        return message("Offline Mode is already being changed for this game.");
    if (replacement.isEmpty())
        return offlineModeEnabled(canonical) ? restore(root, statePath, readState(root)) : QString();
    if (QFileInfo(statePath).exists() || QFileInfo(statePath).isSymLink())
        return message("Turn off Offline Mode before choosing another DLL.");

    return enableOfflineMode(root, statePath, executable, appId, replacement);
}

} // namespace arachnel::core
