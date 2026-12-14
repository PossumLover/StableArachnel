#include "mod_providers.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDeadlineTimer>
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QSaveFile>
#include <QScopedPointer>
#include <QTimer>

namespace arachnel::mods {
namespace {

struct Profile {
    QString appId, nexus, thunderstore, curseSlug;
};

const Profile profiles[] = {
    {"1167630", "teardown", {}, "teardown"},
    {"892970", "valheim", "valheim", "valheim"},
    {"1621690", "corekeeper", "core-keeper", "core-keeper"},
};

QString normalized(QString name)
{
    static const QRegularExpression separators("[-_ ]");
    return name.toLower().remove(separators);
}

QString gameFor(const ModContext& context, const QString& provider, const QVariantMap& options)
{
    const QString slug = options.value("gameSlug").toString().trimmed().toLower();
    if (!slug.isEmpty()) {
        static const QRegularExpression valid("\\A[a-z0-9][a-z0-9_-]{0,95}\\z");
        if (provider == "curseforge") {
            static const QRegularExpression numeric("\\A[0-9]{1,10}\\z");
            return numeric.match(slug).hasMatch() && slug.toUInt() ? QString::number(slug.toUInt()) : QString();
        }
        return valid.match(slug).hasMatch() ? slug : QString();
    }
    const QString id = normalized(context.gameId);
    for (const auto& profile : profiles) {
        if (context.appId != profile.appId && id != profile.appId && id != profile.nexus)
            continue;
        if (provider == "curseforge")
            return profile.curseSlug;
        return provider == "nexus" ? profile.nexus : profile.thunderstore;
    }
    return {};
}

QString manualDownload()
{
    return QCoreApplication::translate("Mods", "Download this mod manually from its provider page.");
}

QString invalidResponse()
{
    return QCoreApplication::translate("Mods", "The mod provider returned an invalid response.");
}

bool allowed(const QUrl& url, const QString& domain)
{
    return url.isValid() && url.scheme() == "https" && url.port(443) == 443
        && url.userInfo().isEmpty() && !url.hasFragment()
        && (url.host() == domain || url.host().endsWith("." + domain));
}

bool archiveHost(const QUrl& url, const QString& provider)
{
    if (provider == "thunderstore")
        return allowed(url, "thunderstore.io");
    if (provider == "nexus")
        return allowed(url, "nexusmods.com");
    return allowed(url, "forgecdn.net") || allowed(url, "curseforge.com");
}

QString httpError(int status, bool resolving)
{
    if (resolving && (status == 403 || status == 404 || status == 410))
        return manualDownload();
    if (status == 401 || status == 403)
        return QCoreApplication::translate("Mods", "Access denied. Check the provider API key and permissions.");
    if (status == 429)
        return QCoreApplication::translate("Mods", "The mod provider rate limit was reached. Try again later.");
    if (status)
        return QCoreApplication::translate("Mods", "Mod provider request failed (HTTP %1).").arg(status);
    return QCoreApplication::translate("Mods", "Could not connect to the mod provider.");
}

struct ResponseSink {
    QSaveFile* file;
    QByteArray bytes;
    qint64 size = 0;

    QString drain(QNetworkReply& reply)
    {
        while (reply.bytesAvailable() > 0) {
            const auto chunk = reply.read(128 * 1024);
            if (chunk.isEmpty())
                break;
            if (reply.attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200)
                continue;
            size += chunk.size();
            if (size > (file ? 2048LL : 128LL) * 1024 * 1024)
                return QCoreApplication::translate("Mods", "The mod provider response is too large.");
            if (!file) {
                bytes.append(chunk);
                continue;
            }
            if (file->write(chunk) != chunk.size())
                return QCoreApplication::translate("Mods", "Could not write the mod archive.");
            if (bytes.size() < 4)
                bytes.append(chunk.first(qMin<qsizetype>(4 - bytes.size(), chunk.size())));
        }
        return {};
    }
};

// Never include reply text, request URLs or headers in errors.
QString receive(QNetworkReply& reply, QDeadlineTimer deadline, ResponseSink& sink, QUrl* redirect = nullptr)
{
    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);
    QString error;
    const auto drain = [&] {
        if (error.isEmpty())
            error = sink.drain(reply);
        if (!error.isEmpty() && !reply.isFinished())
            reply.abort();
    };
    reply.setReadBufferSize(512 * 1024);
    QObject::connect(&reply, &QNetworkReply::readyRead, &loop, drain);
    QObject::connect(&reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QObject::connect(&timer, &QTimer::timeout, &loop, [&] {
        error = QCoreApplication::translate("Mods", "The mod provider request timed out.");
        reply.abort();
        loop.quit();
    });
    timer.start(int(deadline.remainingTime()));
    if (!reply.isFinished())
        loop.exec();
    drain();
    if (!error.isEmpty())
        return error;
    const int status = reply.attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (redirect && status >= 300 && status < 400 && reply.error() == QNetworkReply::NoError) {
        const auto target = reply.attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl();
        if (target.isEmpty())
            return invalidResponse();
        *redirect = reply.url().resolved(target);
        return {};
    }
    if (status != 200)
        return httpError(status, redirect || reply.url().path().endsWith("/download-link")
                                     || reply.url().path().endsWith("/download-url"));
    if (reply.error() != QNetworkReply::NoError)
        return httpError(0, false);
    return {};
}

QNetworkRequest requestFor(const QUrl& url)
{
    QNetworkRequest request(url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setRawHeader("User-Agent", "Sprout/1.0");
    return request;
}

struct Client {
    QNetworkAccessManager& network;
    QString provider;
    QString game;
    QByteArray key;
    QDeadlineTimer deadline;
    QString error;

    Client(QNetworkAccessManager& manager, const ModContext& context, const QString& source,
           const QVariantMap& options, int timeout)
        : network(manager), provider(source), game(gameFor(context, source, options)), deadline(timeout)
    {
        if (source != "thunderstore" && source != "curseforge" && source != "nexus")
            error = QCoreApplication::translate("Mods", "Unknown mod provider.");
        else if (game.isEmpty())
            error = QCoreApplication::translate("Mods", "No game mapping for this provider. Check the game override.");
        else if (source != "thunderstore") {
            key = options.value("apiKey").toString().trimmed().toUtf8();
            if (key.isEmpty() || key.contains('\r') || key.contains('\n') || key.contains('\0'))
                error = QCoreApplication::translate("Mods", "Enter a valid API key for this provider.");
        }
    }

    QJsonValue api(const QString& path, const QJsonObject& body = {})
    {
        if (!error.isEmpty())
            return {};
        const QString base = provider == "nexus" ? "https://api.nexusmods.com"
            : provider == "curseforge" ? "https://api.curseforge.com" : "https://thunderstore.io";
        auto request = requestFor(QUrl(base + path));
        request.setRawHeader("Accept", "application/json");
        if (provider == "nexus") {
            request.setRawHeader("apikey", key);
            request.setRawHeader("Application-Name", "Sprout");
            request.setRawHeader("Application-Version", "1.0");
        } else if (provider == "curseforge") {
            request.setRawHeader("x-api-key", key);
        }
        if (!body.isEmpty())
            request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
        QScopedPointer<QNetworkReply> reply(body.isEmpty() ? network.get(request)
            : network.post(request, QJsonDocument(body).toJson(QJsonDocument::Compact)));
        ResponseSink sink{nullptr, {}};
        error = receive(*reply, deadline, sink);
        if (!error.isEmpty())
            return {};
        const auto doc = QJsonDocument::fromJson(sink.bytes);
        if (doc.isNull() || doc.object().contains("errors"))
            error = invalidResponse();
        return doc.isArray() ? QJsonValue(doc.array()) : QJsonValue(doc.object());
    }

    QJsonArray array(const QJsonValue& value)
    {
        if (!value.isArray() && error.isEmpty())
            error = invalidResponse();
        return value.toArray();
    }

    ModResult save(QUrl url, const QString& outputPath)
    {
        QSaveFile file(outputPath);
        if (!file.open(QIODevice::WriteOnly))
            return {false, QCoreApplication::translate("Mods", "Could not open the mod archive for writing.")};
        for (int hop = 0; hop <= 5 && archiveHost(url, provider); ++hop) {
            // Fresh requests: no API headers on downloads or their redirects.
            QScopedPointer<QNetworkReply> reply(network.get(requestFor(url)));
            ResponseSink sink{&file, {}};
            QUrl next;
            error = receive(*reply, deadline, sink, &next);
            if (!error.isEmpty())
                return {false, error};
            if (!next.isEmpty()) {
                url = next;
                continue;
            }
            if (sink.bytes != "PK\x03\x04" || sink.size < 22)
                return {false, QCoreApplication::translate("Mods", "The download is not a ZIP archive.")};
            if (!file.commit())
                return {false, QCoreApplication::translate("Mods", "Could not save the mod archive.")};
            return {true, {}};
        }
        return {false, manualDownload()};
    }
};

QString canonical(const QString& provider, const QString& id)
{
    const QString value = provider + "-" + id;
    if (value.size() <= 96)
        return value;
    return provider + "-" + QString::fromLatin1(
        QCryptographicHash::hash(id.toUtf8(), QCryptographicHash::Sha256).toHex());
}

QVariantMap itemFor(const Client& client, const QString& id, const QString& name,
                    const QString& version, const QString& summary, const QString& page,
                    QStringList dependencies, bool downloadable)
{
    dependencies.removeDuplicates();
    return {{"source", client.provider}, {"sourceId", id}, {"id", canonical(client.provider, id)},
            {"name", name}, {"version", version}, {"summary", summary}, {"url", page},
            {"dependencies", dependencies}, {"downloadable", downloadable}, {"gameSlug", client.game}};
}

QString number(const QJsonValue& value)
{
    const auto id = value.toVariant().toString().toUInt();
    return id ? QString::number(id) : QString();
}

bool packageId(const QString& id)
{
    static const QRegularExpression valid("\\A[A-Za-z0-9_]{1,128}-[A-Za-z0-9_]{1,128}\\z");
    return valid.match(id).hasMatch();
}

QStringList thunderDependencies(const QJsonArray& entries)
{
    QStringList result;
    for (const QJsonValue entry : entries) {
        const QString id = entry.toString().section('-', 0, -2);
        if (!packageId(id))
            continue;
        const auto name = id.section('-', 1).toLower();
        if (name == "bepinexpack" || name.startsWith("bepinexpack_"))
            result << "bepinex";
        else
            result << canonical("thunderstore", id);
    }
    return result;
}

bool thunderLink(const QUrl& url, const QString& id, const QString& version)
{
    static const QRegularExpression validVersion("\\A[0-9]+\\.[0-9]+\\.[0-9]+\\z");
    const QString path = "/package/download/" + QString(id).replace('-', '/') + "/" + version + "/";
    return packageId(id) && validVersion.match(version).hasMatch() && allowed(url, "thunderstore.io")
        && url.path() == path && !url.hasQuery();
}

QVariantList thunderSearch(Client& client, const QString& query)
{
    // The community v1 JSON listing includes release dependencies and download URLs.
    const QString community = "/c/" + client.game;
    const auto packages = client.array(client.api(community + "/api/v1/package/"));
    QVariantList results;
    for (const QJsonValue package : packages) {
        const auto id = package["full_name"].toString();
        if (!packageId(id) || package["is_deprecated"].toBool())
            continue;
        for (const QJsonValue release : package["versions"].toArray()) {
            if (!release["is_active"].toBool(true))
                continue;
            const auto summary = release["description"].toString();
            if (!id.contains(query, Qt::CaseInsensitive) && !summary.contains(query, Qt::CaseInsensitive))
                break;
            const QString parts = QString(id).replace('-', '/');
            const QString page = "https://thunderstore.io" + community + "/p/" + parts + "/";
            const QString version = release["version_number"].toString();
            const auto url = QUrl(release["download_url"].toString());
            const bool direct = thunderLink(url, id, version);
            auto item = itemFor(client, id, id.section('-', 1), version, summary, page,
                                thunderDependencies(release["dependencies"].toArray()), direct);
            if (direct)
                item["downloadUrl"] = url.toString();
            results << item;
            break;
        }
        if (results.size() == 100)
            break;
    }
    return results;
}

QString curseGame(Client& client)
{
    if (client.game.toUInt())
        return client.game;
    // Games visible to a key can differ. Match an exact normalized slug/name.
    for (int index = 0; index < 10000; index += 50) {
        const auto page = client.api("/v1/games?pageSize=50&index=" + QString::number(index));
        const auto games = client.array(page["data"]);
        for (const QJsonValue game : games) {
            if (normalized(game["slug"].toString()) == normalized(client.game)
                || normalized(game["name"].toString()) == normalized(client.game))
                return number(game["id"]);
        }
        if (games.size() < 50 || index + 50 >= page["pagination"]["totalCount"].toInt(10000))
            break;
    }
    if (client.error.isEmpty())
        client.error = QCoreApplication::translate("Mods", "This game is unavailable for the supplied CurseForge key.");
    return {};
}

QStringList curseDependencies(const QJsonArray& entries)
{
    QStringList result;
    for (const QJsonValue entry : entries) {
        const auto id = number(entry["modId"]);
        if (entry["relationType"].toInt() == 3 && !id.isEmpty())
            result << canonical("curseforge", id);
    }
    return result;
}

QVariantList curseSearch(Client& client, const QString& query)
{
    const QString gameId = curseGame(client);
    if (gameId.isEmpty())
        return {};
    const auto page = client.api("/v1/mods/search?gameId=" + gameId + "&pageSize=50&searchFilter="
                                 + QString::fromLatin1(QUrl::toPercentEncoding(query)));
    QVariantList results;
    for (const QJsonValue mod : client.array(page["data"])) {
        const QString id = number(mod["id"]);
        const QUrl url(mod["links"]["websiteUrl"].toString());
        if (id.isEmpty() || number(mod["gameId"]) != gameId || !allowed(url, "curseforge.com"))
            continue;
        const QString fileId = number(mod["mainFileId"]);
        QJsonValue file;
        for (const QJsonValue candidate : mod["latestFiles"].toArray()) {
            if (number(candidate["id"]) == fileId && number(candidate["modId"]) == id) {
                file = candidate;
                break;
            }
        }
        const bool direct = mod["allowModDistribution"].toBool(true) && mod["isAvailable"].toBool()
            && file["isAvailable"].toBool() && !file["isEarlyAccessContent"].toBool()
            && file["fileName"].toString().endsWith(".zip", Qt::CaseInsensitive)
            && !file["downloadUrl"].isNull() && !fileId.isEmpty();
        auto item = itemFor(client, id, mod["name"].toString(), file["displayName"].toString(fileId),
                            mod["summary"].toString(), url.toString(QUrl::RemoveQuery),
                            curseDependencies(file["dependencies"].toArray()), direct);
        item["fileId"] = fileId;
        results << item;
    }
    return results;
}

QStringList nexusDependencies(const QJsonValue& mod)
{
    QStringList result;
    const auto entries = mod["modRequirements"]["nexusRequirements"]["nodes"].toArray();
    for (const QJsonValue entry : entries) {
        const auto id = number(entry["modId"]);
        if (!entry["externalRequirement"].toBool() && !id.isEmpty()
            && number(entry["gameId"]) == number(mod["gameId"]))
            result << canonical("nexus", id);
    }
    return result;
}

QVariantList nexusSearch(Client& client, const QString& query)
{
    const auto account = client.api("/v1/users/validate.json");
    const bool premium = account["is_premium"].toBool();
    const QString operation = R"(
        query Browse($filter: ModsFilter!) {
          mods(filter: $filter, count: 20, viewUploaderHidden: false) {
            nodes {
              modId gameId name version summary directDownloadEnabled
              modRequirements { nexusRequirements(count: 50) {
                nodes { modId gameId externalRequirement }
              } }
            }
          }
        })";
    QJsonObject filter{{"op", "AND"}, {"gameDomainName", QJsonArray{
        QJsonObject{{"op", "EQUALS"}, {"value", client.game}}}}};
    if (!query.isEmpty())
        filter["nameStemmed"] = QJsonArray{QJsonObject{{"op", "WILDCARD"}, {"value", query}}};
    const auto response = client.api("/v2/graphql", {{"query", operation},
        {"variables", QJsonObject{{"filter", filter}}}});
    QVariantList results;
    for (const QJsonValue mod : client.array(response["data"]["mods"]["nodes"])) {
        const QString id = number(mod["modId"]);
        if (id.isEmpty() || number(mod["gameId"]).isEmpty())
            continue;
        const auto page = "https://www.nexusmods.com/" + client.game + "/mods/" + id + "?tab=files";
        auto item = itemFor(client, id, mod["name"].toString(), mod["version"].toString(),
                            mod["summary"].toString(), page, nexusDependencies(mod),
                            premium || mod["directDownloadEnabled"].toBool());
        item["gameId"] = number(mod["gameId"]);
        results << item;
    }
    return results;
}

QUrl nexusLink(Client& client, const QVariantMap& item)
{
    const QString operation = R"(
        query Files($game: ID!, $mod: ID!) {
          modFiles(gameId: $game, modId: $mod) {
            fileId category primary detectedFileExtension version
          }
        })";
    const QJsonObject variables{{"game", item.value("gameId").toString()},
                                {"mod", item.value("sourceId").toString()}};
    const auto response = client.api("/v2/graphql", {{"query", operation}, {"variables", variables}});
    QString fileId;
    int candidates = 0;
    for (const QJsonValue file : client.array(response["data"]["modFiles"])) {
        if (file["category"].toString() != "MAIN"
            || file["detectedFileExtension"].toString().toLower() != "zip"
            || file["version"].toString() != item.value("version").toString())
            continue;
        fileId = number(file["fileId"]);
        ++candidates;
        if (file["primary"].toInt() == 1) {
            candidates = 1;
            break;
        }
    }
    if (candidates != 1 || fileId.isEmpty())
        return {};
    const auto links = client.api("/v3/games/" + client.game + "/mod-file-versions/" + fileId
                                  + "/download-link");
    return QUrl(links["data"]["links"][0]["url"].toString());
}

QUrl resolve(Client& client, const QVariantMap& item)
{
    const auto id = item.value("sourceId").toString();
    if (!item.value("downloadable").toBool() || item.value("gameSlug").toString() != client.game
        || item.value("id").toString() != canonical(client.provider, id))
        return {};
    if (client.provider == "thunderstore") {
        const QUrl url(item.value("downloadUrl").toString());
        return thunderLink(url, id, item.value("version").toString()) ? url : QUrl();
    }
    if (!id.toUInt() || QString::number(id.toUInt()) != id)
        return {};
    if (client.provider == "nexus")
        return nexusLink(client, item);
    const auto fileId = item.value("fileId").toUInt();
    if (!fileId)
        return {};
    const auto response = client.api("/v1/mods/" + id + "/files/" + QString::number(fileId) + "/download-url");
    return QUrl(response["data"].toString());
}

} // namespace

QVariantList detail::searchModsWithNetwork(QNetworkAccessManager& network, const ModContext& context,
                                           const QString& provider, const QString& query,
                                           const QVariantMap& options, QString* error)
{
    Client client(network, context, provider, options, 60000);
    QVariantList results;
    if (client.error.isEmpty()) {
        if (provider == "thunderstore")
            results = thunderSearch(client, query.trimmed());
        else if (provider == "nexus")
            results = nexusSearch(client, query.trimmed());
        else
            results = curseSearch(client, query.trimmed());
    }
    if (error)
        *error = client.error;
    return client.error.isEmpty() ? results : QVariantList{};
}

ModResult detail::downloadModWithNetwork(QNetworkAccessManager& network, const ModContext& context,
                                         const QVariantMap& item, const QVariantMap& options,
                                         const QString& outputPath)
{
    Client client(network, context, item.value("source").toString(), options, 300000);
    if (!client.error.isEmpty())
        return {false, client.error};
    const QUrl url = resolve(client, item);
    if (!client.error.isEmpty())
        return {false, client.error};
    if (!archiveHost(url, client.provider))
        return {false, manualDownload()};
    return client.save(url, outputPath);
}

QVariantList searchMods(const ModContext& context, const QString& provider, const QString& query,
                        const QVariantMap& options, QString* error)
{
    QNetworkAccessManager network;
    return detail::searchModsWithNetwork(network, context, provider, query, options, error);
}

ModResult downloadMod(const ModContext& context, const QVariantMap& item, const QVariantMap& options,
                      const QString& outputPath)
{
    QNetworkAccessManager network;
    return detail::downloadModWithNetwork(network, context, item, options, outputPath);
}

} // namespace arachnel::mods
