#include "uc_log_diagnostics.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>

namespace arachnel::core {
namespace {

constexpr qint64 kMaxPluginLogBytes = 4 * 1024 * 1024;

QString normalizeDllPath(QString path, const QString& compatDataPath)
{
    path.replace('\\', '/');
#ifndef Q_OS_WIN
    if (path.size() > 3 && path.at(1) == ':' && path.at(2) == '/') {
        const auto drive = path.first(1).toLower();
        const auto relative = path.mid(3);
        if (drive == "z") {
            path = '/' + relative;
        } else if (!compatDataPath.isEmpty()) {
            const QDir prefix(QDir(compatDataPath).filePath("pfx"));
            const auto target = QFileInfo(prefix.filePath("dosdevices/" + drive + ':')).canonicalFilePath();
            if (target.isEmpty())
                return {};
            path = QDir(target).filePath(relative);
        }
    }
#else
    Q_UNUSED(compatDataPath);
#endif
    return QDir::cleanPath(path);
}

bool matchesInstall(const QString& dllPath, const QString& installPath, const QString& compatDataPath)
{
    auto path = normalizeDllPath(dllPath, compatDataPath);
    if (path.isEmpty())
        return false;
    const auto canonical = QFileInfo(path).canonicalFilePath();
    if (!canonical.isEmpty())
        path = QDir::fromNativeSeparators(canonical);
    const auto root = QFileInfo(installPath).canonicalFilePath();
    const auto name = QFileInfo(path).fileName().toLower();
    if (root.isEmpty() || (name != "steam_api.dll" && name != "steam_api64.dll"))
        return false;
    const auto directory = QDir::fromNativeSeparators(root);
    const auto prefix = directory.endsWith('/') ? directory : directory + '/';
#ifdef Q_OS_WIN
    return path.startsWith(prefix, Qt::CaseInsensitive);
#else
    return path.startsWith(prefix);
#endif
}

void append(UcLogDiagnostics& result, const char* summary, bool failure = false)
{
    const auto line = QStringLiteral("UC-ONLINE2 [uc_online2.log] ") + QString::fromLatin1(summary);
    if (!result.messages.contains(line))
        result.messages.append(line);
    result.hasFailure = result.hasFailure || failure;
}

void photonLocalDiagnostic(UcLogDiagnostics& result, QStringView line)
{
    if (line.contains(QLatin1StringView("could not bind 127.0.0.1"))) {
        append(result, "Photon Local: local server port already unavailable (bind failed).", true);
    } else if (line.contains(QLatin1StringView("socket() failed"))) {
        append(result, "Photon Local: local server socket creation failed.", true);
    } else if (line.contains(QLatin1StringView("Steam transport unavailable"))) {
        append(result, "Photon Local: Steam transport unavailable; other players cannot join.", true);
    } else if (line.contains(QLatin1StringView("Steam send to")) && line.contains(QLatin1StringView("failed"))) {
        append(result, "Photon Local: Steam relay send failed.", true);
    } else if (line.contains(QLatin1StringView("accepted Steam connection")) && line.contains(QLatin1StringView("Steam said no"))) {
        append(result, "Photon Local: Steam refused an incoming connection.", true);
    } else if (line.contains(QLatin1StringView("could not make the room directory")) || line.contains(QLatin1StringView("no room directory"))) {
        append(result, "Photon Local: room directory unavailable; room lists may be limited.", true);
    } else if (line.contains(QLatin1StringView("key exchange failed")) || line.contains(QLatin1StringView("decrypt failed"))
               || line.contains(QLatin1StringView("datagram encryption requested -- not supported"))) {
        append(result, "Photon Local: encryption or key exchange failed.", true);
    } else if (line.contains(QLatin1StringView("lost its host"))) {
        append(result, "Photon Local: host migration requested.");
    } else if (line.contains(QLatin1StringView("bad room snapshot"))) {
        append(result, "Photon Local: received an invalid room snapshot.", true);
    } else if (line.contains(QLatin1StringView("lost contact with"))) {
        append(result, "Photon Local: peer disconnected.");
    } else if (line.contains(QLatin1StringView("Steam transport ready"))) {
        append(result, "Photon Local: Steam transport ready.");
    } else if (line.contains(QLatin1StringView("listening on 127.0.0.1"))) {
        append(result, "Photon Local: local server listening.");
    } else if (line.contains(QLatin1StringView("room directory ready"))) {
        append(result, "Photon Local: room directory ready.");
    } else if (line.contains(QLatin1StringView("published")) && line.contains(QLatin1StringView("room(s)"))) {
        append(result, "Photon Local: room list published.");
    } else if (line.contains(QLatin1StringView("room \"")) && line.contains(QLatin1StringView(" created (max"))) {
        append(result, "Photon Local: host room created.");
    } else if (line.contains(QLatin1StringView("is hosted by")) && line.contains(QLatin1StringView("relaying"))) {
        append(result, "Photon Local: joining a remote host over Steam.");
    } else if (line.contains(QLatin1StringView("remote player")) && line.contains(QLatin1StringView("connected"))) {
        append(result, "Photon Local: remote player connected.");
    } else if (line.contains(QLatin1StringView("actor ")) && line.contains(QLatin1StringView(" joined "))) {
        append(result, "Photon Local: player joined a room.");
    }
}

void boltDiagnostic(UcLogDiagnostics& result, QStringView line)
{
    if (line.contains(QLatin1StringView("LocalMode: punch-through NOT turned off"))) {
        append(result, "Photon Bolt: local relay hook could not disable direct connections.", true);
    } else if (line.contains(QLatin1StringView("connect state -> CreateRoomFailed"))) {
        append(result, "Photon Bolt: room creation failed (CreateRoomFailed).", true);
    } else if (line.contains(QLatin1StringView("connect state -> JoinRoomFailed"))) {
        append(result, "Photon Bolt: room join failed (JoinRoomFailed).", true);
    } else if (line.contains(QLatin1StringView("connect state -> RelayFailed"))) {
        append(result, "Photon Bolt: Steam relay connection failed (RelayFailed).", true);
    } else if (line.contains(QLatin1StringView("connect state -> Refused"))
               || line.contains(QLatin1StringView("connect attempt failed"))) {
        append(result, "Photon Bolt: connection attempt failed or was refused.", true);
    } else if (line.contains(QLatin1StringView("error code "))) {
        const auto index = line.indexOf(QLatin1StringView("error code "));
        bool ok = false;
        const auto code = line.sliced(index + 11).trimmed().toInt(&ok);
        if (ok) {
            const auto message = QStringLiteral("UC-ONLINE2 [uc_online2.log] Photon Bolt: connection error code %1.").arg(code);
            if (!result.messages.contains(message))
                result.messages.append(message);
        }
    } else if (line.contains(QLatin1StringView("Photon connection closed:")) && !line.contains(QLatin1StringView("None (0)"))
               && !line.contains(QLatin1StringView("DisconnectByClientLogic")) && !line.contains(QLatin1StringView("ApplicationQuit"))) {
        append(result, "Photon Bolt: connection closed with an error.", true);
    } else if (line.contains(QLatin1StringView("connect state -> Connected")) || line.contains(QLatin1StringView("connect state -> RelaySuccess"))) {
        append(result, "Photon Bolt: connection established.");
    } else if (line.contains(QLatin1StringView("connect state -> DirectFailed"))) {
        append(result, "Photon Bolt: direct connection failed; relay may still succeed.");
    }
}

void classify(UcLogDiagnostics& result, QStringView line)
{
    const bool universal = line.startsWith(QLatin1StringView("[Universal]"));
    const bool photon = universal || line.startsWith(QLatin1StringView("[Realtime"))
        || line.startsWith(QLatin1StringView("[Fusion")) || line.startsWith(QLatin1StringView("[PhotonLocal]")) || line.startsWith(QLatin1StringView("[Bolt]"));
    if (line.startsWith(QLatin1StringView("[UCOnline2]"))) {
        if (line.contains(QLatin1StringView("Plugin init returned 2:"))
            && line.contains(QLatin1StringView("photon_universal.dll"), Qt::CaseInsensitive))
            append(result, "Photon plugin API version mismatch.", true);
        else if (line.contains(QLatin1StringView("Plugin init returned 2:"))
                 && (line.contains(QLatin1StringView("EOS_custom.dll"), Qt::CaseInsensitive)
                     || line.contains(QLatin1StringView("unity_auth_bypass.dll"), Qt::CaseInsensitive)))
            append(result, "UC-ONLINE2 plugin API version mismatch.", true);
        else if ((line.contains(QLatin1StringView("Plugin init returned ")) || line.contains(QLatin1StringView("Failed to load plugin:")))
                 && line.contains(QLatin1StringView("photon_universal.dll"), Qt::CaseInsensitive))
            append(result, "Photon plugin failed to load or initialize.", true);
        return;
    }
    if (line.startsWith(QLatin1StringView("[EOSAuth]")) && line.contains(QLatin1StringView("CreateDeviceId FAILED"))) {
        append(result, "EOS Device ID creation failed.", true);
        return;
    }
    if (!photon)
        return;
    if (line.contains(QLatin1StringView("ConnectUsingSettings")) && (line.contains(QLatin1StringView("NOT found"))
        || line.contains(QLatin1StringView("method not found")) || line.contains(QLatin1StringView("hook create failed"))
        || line.contains(QLatin1StringView("hook enable failed")))) {
        append(result, "Photon Local: ConnectUsingSettings hook unavailable; the game may still use Photon Cloud.", true);
    } else if (universal && line.contains(QLatin1StringView("LocalMode: local Photon server FAILED to start"))) {
        append(result, "Photon Local: local server failed to start.", true);
    } else if (universal && line.contains(QLatin1StringView("LocalMode: host too old for the room directory"))) {
        append(result, "Photon Local: callback filter unavailable; UC-ONLINE2 host is too old for the room directory.", true);
    } else if (universal && line.contains(QLatin1StringView("LocalMode: solo only"))) {
        append(result, "Photon Local: Steam transport unavailable; other players cannot join.", true);
    } else if (universal && line.contains(QLatin1StringView("LocalMode: local Photon server started"))) {
        append(result, "Photon Local: local server started (no Photon app needed).");
    } else if (universal && line.contains(QLatin1StringView("LocalMode: Steam asks the game to join lobby"))) {
        append(result, "Photon Local: Steam delivered a lobby join request.");
    } else if (line.contains(QLatin1StringView("LocalMode: could not create strings")) || line.contains(QLatin1StringView("LocalMode: AppSettings."))) {
        append(result, "Photon Local: connection settings could not be fully redirected.", true);
    } else if (line.contains(QLatin1StringView("LocalMode: ConnectUsingSettings -> 127.0.0.1"))) {
        append(result, "Photon Local: game connection redirected to the local server.");
    } else if (line.contains(QLatin1StringView("FAILED -> ReturnCode"))) {
        if (line.contains(QLatin1StringView("PluginMismatch")))
            append(result, "Photon response rejected: PluginMismatch.", true);
        else if (line.contains(QLatin1StringView("InvalidAuthentication")) || line.contains(QLatin1StringView("CustomAuthenticationFailed"))
                 || line.contains(QLatin1StringView("AuthenticationTicketExpired")))
            append(result, "Photon app authentication failed.", true);
        else if (line.contains(QLatin1StringView("GameFull")) || line.contains(QLatin1StringView("GameClosed")) || line.contains(QLatin1StringView("GameDoesNotExist"))
                 || line.contains(QLatin1StringView("NoRandomMatchFound")) || line.contains(QLatin1StringView("JoinFailed")))
            append(result, "Photon room join rejected or no matching room found.", true);
        else if (line.contains(QLatin1StringView("MaxCcuReached")) || line.contains(QLatin1StringView("ServerFull")))
            append(result, "Photon app or server capacity reached.", true);
        else
            append(result, "Photon operation failed.", true);
    } else if (line.startsWith(QLatin1StringView("[PhotonLocal]"))) {
        photonLocalDiagnostic(result, line);
    } else if (line.startsWith(QLatin1StringView("[Bolt]"))) {
        boltDiagnostic(result, line);
    }
}

} // namespace

QStringList ucPluginLogCandidates(const QString& compatDataPath)
{
    QStringList paths{QDir::temp().filePath("uc_online2.log")};
#if defined(Q_OS_LINUX)
    if (!compatDataPath.isEmpty()) {
        const QDir drive(QDir(compatDataPath).filePath("pfx/drive_c"));
        const QDir users(drive.filePath("users"));
        for (const auto& user : users.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks)) {
            const QDir home(user.absoluteFilePath());
            paths.append(home.filePath("AppData/Local/Temp/uc_online2.log"));
            paths.append(home.filePath("Temp/uc_online2.log"));
        }
        paths.append(drive.filePath("windows/temp/uc_online2.log"));
    }
#else
    Q_UNUSED(compatDataPath);
#endif
    paths.removeDuplicates();
    return paths;
}

UcLogDiagnostics readUcPluginDiagnostics(const QString& path, const QString& installPath,
                                         const QDateTime& started, const QString& compatDataPath)
{
    UcLogDiagnostics result;
    const QFileInfo info(path);
    if (!started.isValid() || !info.isFile() || info.isSymLink() || info.lastModified() < started)
        return result;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return result;
    const auto end = file.size();
    if (end > kMaxPluginLogBytes) {
        if (!file.seek(end - kMaxPluginLogBytes))
            return result;
        file.readLine(4096); // Drop a possible partial line in the bounded tail.
    }
    const auto now = QDateTime::currentDateTime();
    const QString pathMarker = QStringLiteral("[UCOnline2] DLL Path: ");
    bool belongs = false;
    while (file.pos() < end && !file.atEnd()) {
        const auto raw = file.readLine(qMin<qint64>(4096, end - file.pos() + 1));
        if (!raw.endsWith('\n'))
            continue;
        const auto line = QString::fromUtf8(raw).trimmed();
        if (line.size() <= 26 || line.at(0) != '[' || line.at(24) != ']')
            continue;
        const auto stamp = QDateTime::fromString(line.first(25), QStringLiteral("[yyyy-MM-dd HH:mm:ss.zzz]"));
        if (!stamp.isValid() || stamp < started || stamp > now)
            continue;
        const auto body = QStringView(line).sliced(25).trimmed();
        // Each DLL announces itself on attachment. Never attribute a later
        // unrelated install's messages in the shared append-only temp log.
        if (body.startsWith(QLatin1StringView("[UCOnline2] DllMain -> DLL_PROCESS_ATTACH"))
            || body.startsWith(QLatin1StringView("[UCOnline2] DllMain -> DLL_PROCESS_DETACH"))) {
            belongs = false;
        } else if (body.startsWith(pathMarker)) {
            belongs = matchesInstall(body.sliced(pathMarker.size()).toString(), installPath, compatDataPath);
        } else if (belongs) {
            classify(result, body);
        }
    }
    return result;
}

} // namespace arachnel::core
