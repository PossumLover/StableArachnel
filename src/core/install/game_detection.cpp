#include "game_detection.h"

#include "file_utils.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QList>
#include <QSet>

namespace arachnel::core {
namespace {

int elfBits(const QString& executable)
{
    QFile file(executable);
    if (!file.open(QIODevice::ReadOnly))
        return 0;
    const auto header = file.read(6);
    if (header.size() != 6 || !header.startsWith("\x7f" "ELF") || (header[5] != 1 && header[5] != 2))
        return 0;
    return header[4] == 1 ? 32 : header[4] == 2 ? 64 : 0;
}

bool inside(const QDir& root, const QFileInfo& file)
{
    if (file.isSymLink())
        return false;
    const auto path = file.canonicalFilePath();
    const auto relative = root.relativeFilePath(path);
    return !path.isEmpty() && QDir::isRelativePath(relative)
        && relative != QStringLiteral("..") && !relative.startsWith(QStringLiteral("../"));
}

QSet<QString> unityAssemblies(const QDir& data)
{
    QSet<QString> names;
    const QFileInfo managed(data.filePath(QStringLiteral("Managed")));
    if (managed.isDir() && inside(data, managed)) {
        const auto files = QDir(managed.filePath()).entryList({QStringLiteral("*.dll")},
                                                             QDir::Files | QDir::NoSymLinks, QDir::NoSort);
        for (const auto& file : files)
            names.insert(file.toLower());
    }

    // IL2CPP builds may retain the assembly list without a Managed directory.
    QFile manifest(data.filePath(QStringLiteral("ScriptingAssemblies.json")));
    constexpr int maxBytes = 1024 * 1024;
    if (QFileInfo(manifest).isFile() && !QFileInfo(manifest).isSymLink()
        && manifest.size() <= maxBytes && manifest.open(QIODevice::ReadOnly)) {
        const auto list = QJsonDocument::fromJson(manifest.read(maxBytes)).object()
                              .value(QStringLiteral("names")).toArray();
        for (const auto& value : list)
            names.insert(value.toString().toLower());
    }
    return names;
}

bool containsText(const QString& path, const QByteArray& needle)
{
    const QFileInfo file(path);
    if (!file.isFile() || file.isSymLink() || file.size() <= 0
        || file.size() > 1024LL * 1024 * 1024)
        return false;
    QFile input(path);
    if (!input.open(QIODevice::ReadOnly))
        return false;
    QByteArray carry;
    while (!input.atEnd()) {
        const QByteArray chunk = input.read(1024 * 1024);
        if (chunk.isEmpty())
            break;
        QByteArray data = carry;
        data += chunk;
        if (data.contains(needle))
            return true;
        carry = data.right(needle.size() - 1);
    }
    return false;
}

QSet<QByteArray> findTexts(const QString& path, const QList<QByteArray>& needles)
{
    QSet<QByteArray> found;
    const QFileInfo file(path);
    if (!file.isFile() || file.isSymLink() || file.size() <= 0
        || file.size() > 1024LL * 1024 * 1024)
        return found;
    QFile input(path);
    if (!input.open(QIODevice::ReadOnly))
        return found;
    qsizetype carrySize = 0;
    for (const auto& needle : needles)
        carrySize = qMax(carrySize, needle.size() - 1);
    QByteArray carry;
    while (!input.atEnd() && found.size() < needles.size()) {
        const QByteArray chunk = input.read(1024 * 1024);
        if (chunk.isEmpty())
            break;
        QByteArray data = carry;
        data += chunk;
        for (const auto& needle : needles) {
            if (!found.contains(needle) && data.contains(needle))
                found.insert(needle);
        }
        carry = carrySize > 0 ? data.right(carrySize) : QByteArray();
    }
    return found;
}

bool hasUnityGamingServices(const QDir& root, const QDir& folder, const QDir& data,
                            const QSet<QString>& names)
{
    for (const auto& name : names) {
        if (name.startsWith(QStringLiteral("unity.services.authentication")))
            return true;
    }
    const QByteArray needle("Unity.Services.Authentication");
    const QFileInfo metadata(data.filePath(QStringLiteral("il2cpp_data/Metadata/global-metadata.dat")));
    if (inside(root, metadata) && containsText(metadata.filePath(), needle))
        return true;
    const QFileInfo assembly(folder.filePath(QStringLiteral("GameAssembly.dll")));
    return inside(root, assembly) && containsText(assembly.filePath(), needle);
}

void appendPhoton(GameDetection& result, const QString& label)
{
    if (!result.photon.contains(label))
        result.photon << label;
}

void identifyPhoton(GameDetection& result, const QSet<QString>& names)
{
    const auto has = [&](const char* name) { return names.contains(QString::fromLatin1(name)); };
    if (has("photonunitynetworking.dll") || has("photon.pun.dll"))
        appendPhoton(result, QStringLiteral("PUN"));
    else if (has("photonrealtime.dll") || has("photon.realtime.dll"))
        appendPhoton(result, QStringLiteral("Realtime"));
    if (has("fusion.runtime.dll") || has("fusion.realtime.dll") || has("photonfusion.dll"))
        appendPhoton(result, QStringLiteral("Fusion"));
    if (has("photonvoice.dll") || has("photonvoice.api.dll") || has("photonvoice.pun.dll")
        || has("photonvoice.unity.dll"))
        appendPhoton(result, QStringLiteral("Voice"));
}

void identifyPhotonMetadata(GameDetection& result, const QDir& root, const QDir& data)
{
    const QFileInfo metadata(data.filePath(QStringLiteral("il2cpp_data/Metadata/global-metadata.dat")));
    if (!inside(root, metadata) || !metadata.isFile() || metadata.isSymLink())
        return;
    const QList<QByteArray> needles{"PhotonNetwork", "LoadBalancingClient", "NetworkRunner",
                                    "PhotonVoice"};
    const auto found = findTexts(metadata.filePath(), needles);
    if (found.contains("PhotonNetwork"))
        appendPhoton(result, QStringLiteral("PUN"));
    else if (found.contains("LoadBalancingClient"))
        appendPhoton(result, QStringLiteral("Realtime"));
    if (found.contains("NetworkRunner"))
        appendPhoton(result, QStringLiteral("Fusion"));
    if (found.contains("PhotonVoice"))
        appendPhoton(result, QStringLiteral("Voice"));
}

void identifyServices(GameDetection& result, const QSet<QString>& names)
{
    identifyPhoton(result, names);
    const auto has = [&](const char* name) { return names.contains(QString::fromLatin1(name)); };
    if (!result.steamLibraries.isEmpty() || has("steamworks.net.dll")
        || has("com.rlabrecque.steamworks.net.dll") || has("facepunch.steamworks.win64.dll")
        || has("facepunch.steamworks.win32.dll") || has("facepunch.steamworks.posix.dll"))
        result.services << QStringLiteral("Steamworks");
    if (result.eosSdk)
        result.services << QStringLiteral("Epic Online Services");
    if (result.unityGamingServices)
        result.services << QStringLiteral("Unity Gaming Services");
    if (!result.photon.isEmpty())
        result.services << QStringLiteral("Photon (%1)").arg(result.photon.join(QStringLiteral(", ")));
    if (has("playfabsdk.dll") || has("playfabclientapi.dll") || has("playfab.dll"))
        result.services << QStringLiteral("PlayFab");
    if (has("coherence.sdk.dll") || has("coherence.toolkit.dll") || has("coherence.core.dll"))
        result.services << QStringLiteral("coherence");
    if (has("unity.netcode.runtime.dll") || has("unity.netcode.gameobjects.dll"))
        result.services << QStringLiteral("Unity Netcode");
    if (has("mirror.dll"))
        result.services << QStringLiteral("Mirror");
}

void collectSteam(GameDetection& result, const QDir& root, const QDir& folder)
{
    const auto name = result.windowsBits == 64 ? QStringLiteral("steam_api64.dll")
                    : result.windowsBits == 32 ? QStringLiteral("steam_api.dll")
                                               : QStringLiteral("libsteam_api.so");
    const QFileInfo file(folder.filePath(name));
    if (!file.isFile() || !inside(root, file))
        return;
    if (result.windowsBits && peImageBits(file.filePath()) != result.windowsBits)
        return;
    if (!result.windowsBits && (!result.elfBits || elfBits(file.filePath()) != result.elfBits))
        return;
    const auto relative = root.relativeFilePath(file.canonicalFilePath());
    if (!result.steamLibraries.contains(relative))
        result.steamLibraries.append(relative);
}

QSet<QString> inspectUnity(GameDetection& result, const QDir& root, const QDir& folder, const QDir& data)
{
    result.engine = QStringLiteral("Unity");
    const auto names = unityAssemblies(data);
    if (folder.exists(QStringLiteral("GameAssembly.dll")) || folder.exists(QStringLiteral("GameAssembly.so"))
        || data.exists(QStringLiteral("il2cpp_data/Metadata/global-metadata.dat")))
        result.runtime = QStringLiteral("IL2CPP");
    else if (data.exists(QStringLiteral("Managed/Assembly-CSharp.dll"))
             || folder.exists(QStringLiteral("MonoBleedingEdge")))
        result.runtime = QStringLiteral("Mono");
    result.unityGamingServices = hasUnityGamingServices(root, folder, data, names);
    collectSteam(result, root, QDir(data.filePath(QStringLiteral("Plugins"))));
    const auto bits = result.windowsBits ? result.windowsBits : result.elfBits;
    collectSteam(result, root, QDir(data.filePath(bits == 64 ? QStringLiteral("Plugins/x86_64")
                                                            : QStringLiteral("Plugins/x86"))));
    return names;
}

bool hasEosSdk(const QDir& root, const QDir& folder, const QDir& data,
               const QSet<QString>& names, int bits)
{
    if (names.contains(QStringLiteral("epic.onlineservices.dll"))
        || names.contains(QStringLiteral("eossdk.dll")))
        return true;
    if (bits != 32 && bits != 64)
        return false;
    const auto platform = QStringLiteral("Win%1").arg(bits);
    const auto dll = QStringLiteral("EOSSDK-%1-Shipping.dll").arg(platform);
    QStringList paths{folder.filePath(dll), root.filePath("Engine/Binaries/" + platform + '/' + dll),
                      root.filePath("Engine/Binaries/ThirdParty/EOSSDK/" + platform + '/' + dll)};
    if (data.exists() && inside(root, QFileInfo(data.path()))) {
        paths << data.filePath("Plugins/" + dll)
              << data.filePath((bits == 64 ? QStringLiteral("Plugins/x86_64/") : QStringLiteral("Plugins/x86/")) + dll);
    }
    for (const auto& path : paths) {
        const QFileInfo file(path);
        if (file.isFile() && inside(root, file) && peImageBits(path) == bits)
            return true;
    }
    return false;
}

void inspectUnreal(GameDetection& result, const QDir& root)
{
    const QDir steam(root.filePath(QStringLiteral("Engine/Binaries/ThirdParty/Steamworks")));
    if (!inside(root, QFileInfo(steam.path())))
        return;
    const auto versions = steam.entryList({QStringLiteral("Steamv*")}, QDir::Dirs | QDir::NoSymLinks);
    const auto platform = result.windowsBits == 64 ? QStringLiteral("Win64")
                        : result.windowsBits == 32 ? QStringLiteral("Win32")
                                                   : QStringLiteral("Linux");
    for (const auto& version : versions)
        collectSteam(result, root, QDir(steam.filePath(version + u'/' + platform)));
}

} // namespace

GameDetection detectGameComponents(const QString& installPath, const QString& executable)
{
    GameDetection result;
    const auto base = QFileInfo(installPath).canonicalFilePath();
    if (installPath.isEmpty() || executable.isEmpty() || base.isEmpty())
        return result;
    const QDir root(base);
    const QFileInfo exe(root, executable);
    if (!exe.isFile() || !inside(root, exe))
        return result;
    result.windowsBits = peImageBits(exe.filePath());
    if (!result.windowsBits)
        result.elfBits = elfBits(exe.filePath());

    const QDir folder(exe.canonicalPath());
    collectSteam(result, root, folder);
    QSet<QString> names;
    const QDir data(folder.filePath(exe.completeBaseName() + QStringLiteral("_Data")));
    if (data.exists() && inside(root, QFileInfo(data.path()))) {
        names = inspectUnity(result, root, folder, data);
        identifyPhotonMetadata(result, root, data);
    } else if (root.exists(QStringLiteral("Engine/Binaries"))
               || (exe.completeBaseName().endsWith(QStringLiteral("-Shipping"), Qt::CaseInsensitive)
                   && folder.dirName().startsWith(QStringLiteral("Win"))
                   && QFileInfo(folder.path()).dir().dirName() == QStringLiteral("Binaries"))) {
        result.engine = QStringLiteral("Unreal Engine");
        inspectUnreal(result, root);
    } else if (folder.exists(QStringLiteral("UnityPlayer.dll")) || folder.exists(QStringLiteral("UnityPlayer.so"))) {
        result.engine = QStringLiteral("Unity");
    } else {
        QFile pack(folder.filePath(exe.completeBaseName() + QStringLiteral(".pck")));
        if (inside(root, QFileInfo(pack)) && QFileInfo(pack).isFile()
            && pack.open(QIODevice::ReadOnly) && pack.read(4) == "GDPC")
            result.engine = QStringLiteral("Godot");
    }
    result.eosSdk = hasEosSdk(root, folder, data, names, result.windowsBits);
    identifyServices(result, names);
    return result;
}

} // namespace arachnel::core
