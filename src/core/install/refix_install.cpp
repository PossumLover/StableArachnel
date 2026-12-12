#include "refix_install.h"

#include "game_detection.h"
#include "install_heuristics.h"
#include "library_model.h"
#include "steam_api_mode.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QSettings>

namespace arachnel::core {
namespace {

using Status = ReFixInstall::Status;

QString selectedExe(const LibraryGame& game, const QDir& root)
{
    if (!game.executableOverride.isEmpty())
        return root.absoluteFilePath(game.executableOverride);
    for (const auto& option : game.launchOptions) {
        const bool selected = game.selectedLaunchOptionId.isEmpty()
            ? option.isDefault || game.launchOptions.size() == 1
            : option.id == game.selectedLaunchOptionId;
        if (selected && !option.executable.isEmpty())
            return root.absoluteFilePath(option.executable);
    }
    return {};
}

bool gameExecutable(const QFileInfo& file)
{
    const auto name = file.fileName().toLower();
    return file.isFile() && !file.isSymLink() && name.endsWith(QStringLiteral(".exe"))
        && !name.startsWith(QStringLiteral("refix_")) && name != QStringLiteral("refixmod.exe")
        && !isExcludedGameExecutable(name);
}

QString singleGameExecutable(const QDir& folder)
{
    QString candidate;
    const auto files = folder.entryInfoList({QStringLiteral("*.exe")}, QDir::Files | QDir::NoSymLinks);
    for (const auto& file : files) {
        if (!gameExecutable(file))
            continue;
        if (!candidate.isEmpty())
            return {};
        candidate = file.absoluteFilePath();
    }
    return candidate;
}

bool hasConfig(const QDir& root, const QDir& folder)
{
    const QFileInfo ini(folder.filePath(QStringLiteral("ReFix.ini")));
    if (!ini.isFile() || ini.isSymLink())
        return false;
    const auto relative = root.relativeFilePath(ini.canonicalFilePath());
    return QDir::isRelativePath(relative) && !relative.startsWith(QStringLiteral("../"));
}

// Check the selected executable, the game root and standard Unreal layouts.
// Never search adjacent games or walk asset directories on the UI thread.
QString configFolder(const QDir& root, const QString& exe)
{
    if (!exe.isEmpty() && hasConfig(root, QFileInfo(exe).dir()))
        return QFileInfo(exe).dir().canonicalPath();
    if (hasConfig(root, root))
        return root.path();
    if (!root.exists(QStringLiteral("Engine/Binaries")))
        return {};
    const auto projects = root.entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks);
    for (const auto& project : projects) {
        for (const auto& path : {QStringLiteral("/Binaries/Win64"), QStringLiteral("/Binaries/Win32")}) {
            const QDir bin(root.filePath(project + path));
            if (hasConfig(root, bin))
                return bin.canonicalPath();
        }
    }
    return {};
}

bool hasOtherLayer(const QDir& dir)
{
    for (const auto name : {"OnlineFix.dll", "OnlineFix64.dll", "OnlineFix32.dll",
                            "SteamFix64.dll", "SteamFix32.dll", "unsteam.dll"}) {
        if (dir.exists(QString::fromLatin1(name)))
            return true;
    }
    return false;
}

bool matchesGame(const QSettings& ini, const LibraryGame& game)
{
    const QString id = ini.value(QStringLiteral("Steam/RealAppId")).toString().trimmed();
    QString expected = game.steamAppId.trimmed();
    if (expected.isEmpty() && game.id.startsWith(QStringLiteral("steam-")))
        expected = game.id.mid(6);
    return id.toUInt() != 0 && id == expected;
}

Status product(const QDir& root, const QDir& dir, const GameDetection& game, const QSettings& ini)
{
    const auto setting = ini.value(QStringLiteral("SteamLink/Enabled")).toString().trimmed().toLower();
    if (setting == "0" || setting == "false" || setting == "off" || setting == "no")
        return Status::Lan;
    const QString suffix = game.windowsBits == 64 ? QStringLiteral("64") : QString();
    QStringList paths{dir.path()};
    for (const auto& path : game.steamLibraries)
        paths << QFileInfo(root, path).absolutePath();
    for (const auto& path : paths) {
        const QDir folder(path);
        if (folder.exists(QStringLiteral("refix_steamhost%1.exe").arg(suffix))
            && folder.exists(QStringLiteral("refix_steamlink%1.dll").arg(suffix)))
            return Status::Mixed;
    }
    // Both Windows products can write Online/Mode=goldberg. Missing optional
    // components do not prove which product was installed.
    return Status::Unclear;
}

} // namespace

ReFixInstall inspectReFix(const LibraryGame& game)
{
    if (game.installPath.isEmpty())
        return {};
    const auto canonical = QFileInfo(game.installPath).canonicalFilePath();
    if (canonical.isEmpty())
        return {};
    const QDir root(canonical);
    auto exe = selectedExe(game, root);
    const auto path = configFolder(root, exe);
    if (path.isEmpty())
        return {};
    const QDir dir(path);
    const QFileInfo config(dir.filePath(QStringLiteral("ReFix.ini")));
    if (config.size() > 1024 * 1024 || !config.isReadable())
        return {Status::Incomplete, exe};
    QSettings ini(config.filePath(), QSettings::IniFormat);
    ini.setFallbacksEnabled(false);
    const auto mode = ini.value(QStringLiteral("Online/Mode")).toString().trimmed().toLower();
    if (mode.isEmpty())
        return {Status::Incomplete, exe};
    if (installedSteamApiMode(canonical) != SteamApiMode::Original || hasOtherLayer(root) || hasOtherLayer(dir))
        return {Status::Conflict, exe};
    if (mode != "goldberg" && mode != "lan" && mode != "mixed" && mode != "offline")
        return {Status::Unsupported, exe};
    if (!matchesGame(ini, game))
        return {Status::Conflict, exe};
    if (exe.isEmpty())
        exe = singleGameExecutable(dir);
    if (!gameExecutable(QFileInfo(exe)) || QFileInfo(exe).canonicalPath() != path)
        return {Status::Incomplete, exe};
    const auto details = detectGameComponents(canonical, exe);
    if (!details.windowsBits || details.steamLibraries.isEmpty() || ini.status() != QSettings::NoError)
        return {Status::Incomplete, exe};
    return {product(root, dir, details, ini), exe};
}

QString ReFixInstall::mode() const
{
    if (status == Status::Lan)
        return QStringLiteral("refix-lan");
    if (status == Status::Mixed)
        return QStringLiteral("refix-mixed");
    return present() ? QStringLiteral("refix") : QString();
}

QString ReFixInstall::issue() const
{
    if (status == Status::Conflict)
        return QCoreApplication::translate("ReFix", "ReFix conflicts with another compatibility mode or a different Steam game. Check the installation before playing.");
    if (status == Status::Incomplete)
        return QCoreApplication::translate("ReFix", "Check the game executable and ReFix installation. Sprout could not find matching game files.");
    if (status == Status::Unsupported)
        return QCoreApplication::translate("ReFix", "Sprout supports ReFix LAN and Mixed for Windows Steam games.");
    return {};
}

QString reFixRemovalNotice()
{
    return QCoreApplication::translate("ReFix", "Use the official ReFix uninstaller before changing modes, updating or verifying files.");
}

} // namespace arachnel::core
