#include "library_health.h"

#include "install_heuristics.h"
#include "library_model.h"
#include "steam_api_mode.h"
#include "online_fix_overlay.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QVariantMap>
#include <QtEndian>

#if defined(Q_OS_WIN)
#include <filesystem>
#endif

namespace arachnel::core {
namespace {

constexpr int kDirectoryBudget = 4000;
constexpr int kSizeBudget = 100000;
constexpr int kPakHits = 3;
constexpr qint64 kInventoryBytes = 32 * 1024 * 1024;
constexpr qint64 kLaunchMarkerBytes = 1024 * 1024;

QJsonObject readObject(const QString& path, qint64 limit)
{
    const QFileInfo info(path);
    if (!info.isFile() || info.isSymLink() || info.size() > limit)
        return {};
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    const QByteArray bytes = file.read(limit + 1);
    return bytes.size() <= limit ? QJsonDocument::fromJson(bytes).object() : QJsonObject{};
}

QString launchExecutable(const LibraryHealthInput& input, const QString& markerPath)
{
    const QDir root(input.installPath);
    const auto usablePath = [&root](const QString& path) -> QString {
        if (path.trimmed().isEmpty())
            return {};
        const QFileInfo info(root.absoluteFilePath(path.trimmed()));
        if (!info.isFile() || isExcludedGameExecutable(info.fileName()))
            return {};
        return info.absoluteFilePath();
    };
    const QString override = usablePath(input.executableOverride);
    if (!override.isEmpty())
        return override;

    // launchInfo can repair the install. The recorded launch targets let this check stay read-only.
    const QJsonObject marker = readObject(markerPath, kLaunchMarkerBytes);
    auto recordedOptions = input.launchOptions;
    const QJsonArray markerOptions = recordedOptions.isEmpty()
        ? marker.value(QStringLiteral("launchOptions")).toArray() : QJsonArray{};
    for (const QJsonValue& entry : markerOptions) {
        const QJsonObject option = entry.toObject();
        QString path = option.value(QStringLiteral("path")).toString();
        if (path.isEmpty())
            path = option.value(QStringLiteral("executable")).toString();
        recordedOptions.append({option.value(QStringLiteral("id")).toString(), path,
                                option.value(QStringLiteral("isDefault")).toBool()});
    }
    QString firstOption;
    QString defaultOption;
    for (const auto& option : recordedOptions) {
        const QString path = usablePath(option.executable);
        if (path.isEmpty())
            continue;
        if (!input.launchOptionId.isEmpty() && option.id == input.launchOptionId)
            return path;
        if (firstOption.isEmpty())
            firstOption = path;
        if (defaultOption.isEmpty() && option.isDefault)
            defaultOption = path;
    }
    const QJsonObject launch = marker.value(QStringLiteral("launch")).toObject();
    const QString launchType = launch.value(QStringLiteral("type")).toString();
    if (launchType != QStringLiteral("steam") && launchType != QStringLiteral("missing")) {
        const QString path = usablePath(launch.value(QStringLiteral("path")).toString());
        if (!path.isEmpty())
            return path;
    }
    if (!defaultOption.isEmpty())
        return defaultOption;
    if (!firstOption.isEmpty())
        return firstOption;
    return findGameExecutableInTree(input.installPath, input.title, kDirectoryBudget);
}

bool isPeExecutable(const QString& path)
{
    if (!path.endsWith(QStringLiteral(".exe"), Qt::CaseInsensitive))
        return false;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    const QByteArray header = file.read(64);
    if (header.size() != 64 || !header.startsWith("MZ"))
        return false;
    const quint32 offset = qFromLittleEndian<quint32>(header.constData() + 0x3c);
    return offset >= 64 && offset <= file.size() - 4 && file.seek(offset)
        && file.read(4) == QByteArray("PE\0\0", 4);
}

bool isElfBinary(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    const QByteArray header = file.read(18);
    if (header.size() != 18 || !header.startsWith("\x7f" "ELF")
        || (header[4] != 1 && header[4] != 2) || (header[5] != 1 && header[5] != 2))
        return false;
    const auto* type = header.constData() + 16;
    const quint16 value = header[5] == 1 ? qFromLittleEndian<quint16>(type)
                                        : qFromBigEndian<quint16>(type);
    return value == 2 || value == 3;  // ET_EXEC or ET_DYN
}

// A macOS bundle is self-contained, and engines can ship sibling DLLs and
// shared objects. Look for competing game launchers sharing the same files.
bool hasMixedLaunchers(const QList<QFileInfo>& entries)
{
    QSet<QString> windowsStems;
    for (const QFileInfo& entry : entries) {
        if (entry.fileName().endsWith(QStringLiteral(".exe"), Qt::CaseInsensitive) && entry.isFile())
            windowsStems.insert(entry.completeBaseName().toCaseFolded());
    }
    if (windowsStems.isEmpty())
        return false;

    for (const QFileInfo& entry : entries) {
        const QString name = entry.fileName().toCaseFolded();
        const QString suffix = entry.suffix().toLower();
        const bool linuxSuffix = suffix == QStringLiteral("x86_64") || suffix == QStringLiteral("x86")
            || suffix == QStringLiteral("bin") || suffix == QStringLiteral("amd64");
        if ((windowsStems.contains(name)
             || (linuxSuffix && windowsStems.contains(entry.completeBaseName().toCaseFolded())))
            && entry.isFile() && isElfBinary(entry.absoluteFilePath()))
            return true;
    }
    return false;
}

QList<QFileInfo> listEntries(const QString& directory, int& budget)
{
    QList<QFileInfo> entries;
    QDirIterator it(directory, QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot
                                   | QDir::Hidden | QDir::NoSymLinks);
    while (budget > 0 && it.hasNext()) {
        it.next();
        entries.append(it.fileInfo());
        --budget;
    }
    return entries;
}

QString inventoryPath(const QJsonObject& entry)
{
    const QString path = entry.value(QStringLiteral("path")).toString();
    // The inventory only names files inside the install, even on Windows.
    if (path.isEmpty() || QDir::isAbsolutePath(path) || path.contains(QLatin1Char(':'))
        || path.contains(QLatin1Char('\\')) || path.contains(QChar::Null)
        || QDir::cleanPath(path) != path || path == QStringLiteral(".")
        || path == QStringLiteral("..") || path.startsWith(QStringLiteral("../")))
        return {};
    return path;
}

bool isPackageFile(const QString& path)
{
    return path.endsWith(QStringLiteral(".pak"), Qt::CaseInsensitive)
        || path.endsWith(QStringLiteral(".ucas"), Qt::CaseInsensitive)
        || path.endsWith(QStringLiteral(".utoc"), Qt::CaseInsensitive);
}

// Steamless replaces a SteamStub-wrapped executable and keeps the shipped file next to it.
// Sprout names the backup ".steamstub.bak"; the Steamidra plugin uses ".steamstub-bak".
bool hasSteamStubBackup(const QString& path, qint64 expected)
{
    for (const QString& suffix : {QStringLiteral(".steamstub.bak"), QStringLiteral(".steamstub-bak")}) {
        const QFileInfo backup(path + suffix);
        if (backup.isFile() && !backup.isSymLink() && backup.size() == expected)
            return true;
    }
    return false;
}

void addIssue(QVariantList& issues, const QString& code, bool verify = true,
              int count = 0, bool minimum = false)
{
    issues.append(QVariantMap{{QStringLiteral("code"), code},
                              {QStringLiteral("count"), count},
                              {QStringLiteral("minimum"), minimum},
                              {QStringLiteral("verify"), verify}});
}

QStringList inspectInstallDirectories(const QString& installPath, bool windows, bool hasInventory,
                                      QVariantList& issues)
{
    int budget = kDirectoryBudget;
    const auto rootEntries = windows || hasInventory ? listEntries(installPath, budget)
                                                     : QList<QFileInfo>{};
    bool mixed = windows && hasMixedLaunchers(rootEntries);
    QStringList pakDirs;
    for (const QFileInfo& entry : rootEntries) {
        if (!entry.isDir())
            continue;
        if (windows && !mixed && budget > 0)
            mixed = hasMixedLaunchers(listEntries(entry.absoluteFilePath(), budget));
        if (hasInventory) {
            const QString paks = entry.absoluteFilePath() + QStringLiteral("/Content/Paks");
            if (QFileInfo(paks).isDir())
                pakDirs.append(paks);
        }
    }
    if (mixed)
        addIssue(issues, QStringLiteral("mixed-os"));
    return pakDirs;
}

struct InventoryScan {
    QSet<QString> shipped;
#if defined(Q_OS_WIN)
    QMultiHash<QString, QString> shippedPaksByCase;
#endif
    bool wrongSize = false;
};

InventoryScan scanInventory(const QDir& root, const QJsonValue& depots, const QStringList& pakDirs,
                            const QString& offlineDll)
{
    InventoryScan scan;
    int sizesLeft = kSizeBudget;
    for (const QJsonValue& depot : depots.toArray()) {
        const auto files = depot.toObject().value(QStringLiteral("files")).toArray();
        for (const QJsonValue& value : files) {
            const QJsonObject entry = value.toObject();
            const QString path = inventoryPath(entry);
            if (path.isEmpty() || entry.value(QStringLiteral("dir")).toBool())
                continue;
            if (!pakDirs.isEmpty()) {
                scan.shipped.insert(path);
#if defined(Q_OS_WIN)
                if (isPackageFile(path))
                    scan.shippedPaksByCase.insert(path.toCaseFolded(), path);
#endif
            }
            const qint64 expected = entry.value(QStringLiteral("size")).toInteger(-1);
            if (!scan.wrongSize && expected >= 0 && sizesLeft > 0) {
                --sizesLeft;
                // A listed file that is absent is not reported: the inventory keeps
                // depots the user deselected (DLC) and files Online Fix removes on purpose.
                const QFileInfo actual(root.filePath(path));
                scan.wrongSize = actual.isFile() && !actual.isSymLink() && actual.size() != expected
                    && !hasSteamStubBackup(actual.filePath(), expected)
                    && (offlineDll.isEmpty() || actual.canonicalFilePath() != offlineDll);
            }
            if (pakDirs.isEmpty() && (scan.wrongSize || sizesLeft == 0))
                break;
        }
        if (pakDirs.isEmpty() && (scan.wrongSize || sizesLeft == 0))
            break;
    }
    return scan;
}

bool isShippedPackage(const QDir& root, const InventoryScan& inventory, const QFileInfo& entry)
{
    const QString path = root.relativeFilePath(entry.absoluteFilePath());
    if (inventory.shipped.contains(path))
        return true;
#if defined(Q_OS_WIN)
    // Windows directories can opt into case-sensitive lookup. Ask the filesystem
    // whether a case-only mismatch actually resolves to the enumerated file.
    const QString key = path.toCaseFolded();
    const auto end = inventory.shippedPaksByCase.constEnd();
    for (auto it = inventory.shippedPaksByCase.constFind(key); it != end && it.key() == key; ++it) {
        std::error_code error;
        if (std::filesystem::equivalent(std::filesystem::path(root.filePath(it.value()).toStdWString()),
                                        std::filesystem::path(entry.absoluteFilePath().toStdWString()),
                                        error))
            return true;
    }
#endif
    return false;
}

void checkStalePackages(const QDir& root, const QStringList& pakDirs, const InventoryScan& inventory,
                        QVariantList& issues)
{
    int stale = 0;
    int pakBudget = kDirectoryBudget;
    for (const QString& dir : pakDirs) {
        QDirIterator it(dir, QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot
                                 | QDir::NoSymLinks | QDir::Hidden);
        while (pakBudget > 0 && stale < kPakHits && it.hasNext()) {
            const QFileInfo entry(it.next());
            --pakBudget;
            if (isPackageFile(entry.fileName()) && entry.isFile()
                && !isShippedPackage(root, inventory, entry))
                ++stale;
        }
        if (pakBudget == 0 || stale == kPakHits)
            break;
    }
    if (stale > 0)
        addIssue(issues, QStringLiteral("stale-paks"), true, stale,
                 stale == kPakHits || pakBudget == 0);
}

} // namespace

void queueLibraryHealthSync(const QList<LibraryGame>& games,
                            QHash<QString, LibraryHealthCheckMode>& pending)
{
    // In-place writes and changes in nested directories may leave the cache stamps unchanged.
    for (const auto& game : games) {
        if (!game.installPath.isEmpty())
            pending.insert(game.id, LibraryHealthCheckMode::Refresh);
    }
}

LibraryHealthResult checkLibraryHealth(const LibraryHealthInput& input,
                                       const LibraryHealthResult& cached, LibraryHealthCheckMode mode)
{
    LibraryHealthResult result;
    result.input = input;
    if (input.installPath.isEmpty() || !QFileInfo(input.installPath).isDir())
        return result;

    const QDir root(input.installPath);
    const QString inventory = root.filePath(QStringLiteral(".arachnel-steamidra-files"));
    const QString marker = root.filePath(QStringLiteral(".arachnel-steamidra"));
    result.installMtime = QFileInfo(input.installPath).lastModified();
    result.inventoryMtime = QFileInfo(inventory).lastModified();
    result.launchMarkerMtime = QFileInfo(marker).lastModified();
    if (mode == LibraryHealthCheckMode::UseCache && result.input == cached.input
        && result.installMtime.isValid()
        && result.installMtime == cached.installMtime && result.inventoryMtime == cached.inventoryMtime
        && result.launchMarkerMtime == cached.launchMarkerMtime)
        return cached;

    const QString executable = launchExecutable(input, marker);
    const bool windows = isPeExecutable(executable);
    const QJsonObject manifest = readObject(inventory, kInventoryBytes);
    const QJsonValue depots = manifest.value(QStringLiteral("depots"));
    const bool hasInventory = manifest.value(QStringLiteral("version")).toInt() == 1
        && depots.isArray();

    const QStringList pakDirs = inspectInstallDirectories(input.installPath, windows, hasInventory,
                                                          result.issues);
    if (!root.exists(QStringLiteral("ReFix.ini"))
        && !QFileInfo(executable).dir().exists(QStringLiteral("ReFix.ini"))
        && installedSteamApiMode(input.installPath) == SteamApiMode::Original
        && !steamFixKitAvailable()
        && onlineFixMissingLoader(scanFixLayout(input.installPath, kDirectoryBudget), executable))
        addIssue(result.issues, QStringLiteral("online-fix-no-loader"), false);
    if (!hasInventory)
        return result;

    const auto scanned = scanInventory(root, depots, pakDirs, activeSteamApiDll(input.installPath, executable));
    if (scanned.wrongSize)
        addIssue(result.issues, QStringLiteral("wrong-size"));
    checkStalePackages(root, pakDirs, scanned, result.issues);
    return result;
}

} // namespace arachnel::core
