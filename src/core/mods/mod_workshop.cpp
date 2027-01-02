#include "mod_workshop.h"
#include "mod_archive.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QLockFile>
#include <QStandardPaths>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrlQuery>

#include <filesystem>

namespace arachnel::mods {
namespace {

constexpr qint64 maxPayload = 1024LL * 1024 * 1024;

QString unavailable()
{
    return QCoreApplication::translate("Mods", "Subscribe to this item in Steam, wait for it to finish downloading, then refresh installed Workshop items.");
}

QVariantList fail(QString* error, const QString& message)
{
    if (error)
        *error = message;
    return {};
}

bool validId(const QString& id)
{
    const auto number = id.toULongLong();
    return number && QString::number(number) == id;
}

bool validApp(const QString& id)
{
    return validId(id) && id.toUInt() != 0;
}

} // namespace

QString workshop_detail::itemId(const QString& query)
{
    if (validId(query))
        return query;
    const QUrl url(query, QUrl::StrictMode);
    if (!url.isValid() || (url.scheme() != "https" && url.scheme() != "http")
        || (url.host() != "steamcommunity.com" && url.host() != "www.steamcommunity.com")
        || !url.userInfo().isEmpty() || url.port() != -1)
        return {};
    const QString path = url.adjusted(QUrl::StripTrailingSlash).path();
    if (path != "/sharedfiles/filedetails" && path != "/workshop/filedetails")
        return {};
    const auto ids = QUrlQuery(url).allQueryItemValues("id");
    return ids.size() == 1 && validId(ids.first()) ? ids.first() : QString();
}

namespace {

QVariantMap makeItem(const QString& app, const QString& id, const QString& version)
{
    return {{"id", "workshop-" + id}, {"source", "workshop"}, {"sourceId", id},
            {"appId", app}, {"version", version}, {"dependencies", QStringList{}},
            {"name", QCoreApplication::translate("Mods", "Workshop item %1").arg(id)},
            {"summary", QString()}, {"downloadable", true}, {"cached", false},
            {"cacheStatus", "missing"},
            {"url", "https://steamcommunity.com/sharedfiles/filedetails/?id=" + id}};
}

bool automaticSteamCmd()
{
#if defined(Q_OS_WIN) || (defined(Q_OS_LINUX) && defined(Q_PROCESSOR_X86))
    return true;
#else
    return false;
#endif
}

QString steamCmd(const QVariantMap& options)
{
    const QFileInfo file(options.value("steamCmd").toString());
#ifdef Q_OS_WIN
    const bool named = file.fileName().compare("steamcmd.exe", Qt::CaseInsensitive) == 0;
#else
    const bool named = file.fileName() == "steamcmd" || file.fileName() == "steamcmd.sh";
#endif
    return named && file.isAbsolute() && file.isFile() && file.isExecutable()
        ? file.absoluteFilePath() : QString();
}

QStringList libraries(const QVariantMap& options)
{
    const QString specified = options.value("steamLibrary").toString().trimmed();
    if (!specified.isEmpty())
        return QFileInfo(specified).isAbsolute() ? QStringList{specified} : QStringList{};
#ifdef Q_OS_WIN
    QStringList roots{"C:/Program Files (x86)/Steam", "C:/Program Files/Steam"};
    for (const auto& drive : QDir::drives())
        roots.append(drive.absoluteFilePath() + "SteamLibrary");
#else
    const QString home = QDir::homePath();
    QStringList roots{home + "/.local/share/Steam", home + "/.steam/steam",
                      home + "/.var/app/com.valvesoftware.Steam/.local/share/Steam",
                      home + "/.var/app/com.valvesoftware.Steam/data/Steam"};
#endif
    QStringList result = roots;
    static const QRegularExpression path(R"vdf("path"\s+"([^"]+)")vdf");
    for (const auto& root : roots) {
        QFile file(root + "/steamapps/libraryfolders.vdf");
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString text = QString::fromUtf8(file.read(1024 * 1024));
        auto matches = path.globalMatch(text);
        while (matches.hasNext()) {
            const QString lib = matches.next().captured(1).replace("\\\\", "\\");
            if (QFileInfo(lib).isAbsolute())
                result.append(lib);
        }
    }
    result.removeDuplicates();
    return result;
}

bool plain(const QFileInfo& entry)
{
    return !entry.isSymLink() && !entry.isJunction() && !entry.isShortcut() && entry.isReadable();
}

bool safeDirectory(QString path);

QString contentRoot(const QString& library, const QString& app)
{
    const QFileInfo base(library);
    if (!base.isDir() || !safeDirectory(library) || base.canonicalFilePath().isEmpty())
        return {};
    QDir dir(base.canonicalFilePath());
    QStringList parts{"workshop", "content", app};
    if (QDir(library).dirName().compare("steamapps", Qt::CaseInsensitive) != 0)
        parts.prepend("steamapps");
    for (const auto& part : parts) {
        if (!plain(QFileInfo(dir.filePath(part))) || !dir.cd(part))
            return {};
    }
    return dir.absolutePath();
}

constexpr auto entries = QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot;

QString localVersion(const QDir& root);

QVariantList installed(const QString& app, const QVariantMap& options, const QSet<QString>& ids = {})
{
    QVariantList result;
    QSet<QString> seen;
    for (const auto& lib : libraries(options)) {
        const QString root = contentRoot(lib, app);
        if (root.isEmpty())
            continue;
        for (const auto& folder : QDir(root).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot)) {
            const QString id = folder.fileName();
            if (!validId(id) || (!ids.isEmpty() && !ids.contains(id)) || seen.contains(id) || !plain(folder)
                || QDir(folder.absoluteFilePath()).isEmpty(entries))
                continue;
            auto item = makeItem(app, id, localVersion(QDir(folder.absoluteFilePath())));
            item.insert("downloadable", !item.value("version").toString().isEmpty());
            seen.insert(id);
            item.insert("installed", true);
            result.append(item);
        }
    }
    return result;
}

// Only consume Valve-hosted UGC. Never follow a redirect with a key or
// accept a download location from the UI.
QUrl publicFile(const QString& value)
{
    QUrl url(value, QUrl::StrictMode);
    if (!url.isValid() || !url.userInfo().isEmpty() || url.port() != -1
        || (url.scheme() != "http" && url.scheme() != "https"))
        return {};
    const QString host = url.host();
    if (host != "steamusercontent.com" && !host.endsWith(".steamusercontent.com")
        && !host.endsWith(".steamuserimages-a.akamaihd.net")
        && host != "steamuserimages-a.akamaihd.net"
        && host != "cloud.steampowered.com" && host != "steamcdn-a.akamaihd.net")
        return {};
    url.setScheme("https");
    return url;
}

QStringList dependencies(const QJsonArray& children, const QString& self)
{
    QStringList result;
    for (const auto& child : children) {
        const auto obj = child.toObject();
        QString id = obj.value("publishedfileid").toVariant().toString();
        if (id.isEmpty())
            id = obj.value("publishedfile_id").toVariant().toString();
        if (validId(id) && id != self)
            result.append("workshop-" + id);
    }
    result.removeDuplicates();
    return result;
}

QVariantMap remoteItem(const QJsonObject& obj, const QString& app, const QString& id,
                       bool hasSteamCmd)
{
    auto item = makeItem(app, id, obj.value("time_updated").toVariant().toString());
    const QString title = obj.value("title").toString().trimmed();
    if (!title.isEmpty())
        item.insert("name", title);
    item.insert("summary", obj.value("description").toString(obj.value("short_description").toString()));
    item.insert("dependencies", dependencies(obj.value("children").toArray(), id));
    const bool isPublic = obj.value("visibility").toInt(-1) == 0
        && obj.value("file_type").toInt() != 2;
    item.insert("public", isPublic);
    const auto preview = publicFile(obj.value("preview_url").toString());
    if (isPublic && !preview.isEmpty())
        item.insert("thumbnail", preview.toString());
    const auto url = isPublic ? publicFile(obj.value("file_url").toString()) : QUrl();
    item.insert("fileUrl", url);
    item.insert("filename", obj.value("filename").toString());
    item.insert("size", obj.value("file_size").toVariant().toLongLong());
    item.insert("downloadable", isPublic && (hasSteamCmd || !url.isEmpty()));
    return item;
}

} // namespace

QVariantList workshop_detail::parseDetails(const QByteArray& json, const QString& appId,
                                           const QString& requestedId, bool hasSteamCmd,
                                           QString* error)
{
    if (error)
        error->clear();
    const auto response = QJsonDocument::fromJson(json).object().value("response").toObject();
    const auto details = response.value("publishedfiledetails");
    if (!details.isArray() && !(requestedId.isEmpty() && response.value("total").toInt(-1) == 0))
        return fail(error, QCoreApplication::translate("Mods", "Steam returned an invalid Workshop response."));
    QVariantList result;
    QSet<QString> seen;
    const auto rows = details.toArray();
    for (const auto& row : rows) {
        const auto obj = row.toObject();
        const QString id = obj.value("publishedfileid").toVariant().toString();
        if (!validId(id) || seen.contains(id) || (!requestedId.isEmpty() && requestedId != id)
            || obj.value("result").toInt() != 1 || obj.value("banned").toVariant().toBool())
            continue;
        // GetPublishedFileDetails and QueryFiles use different field names.
        const auto consumer = obj.contains("consumer_app_id")
            ? obj.value("consumer_app_id") : obj.value("consumer_appid");
        if (consumer.toVariant().toString() != appId || !validApp(appId)) {
            if (!requestedId.isEmpty())
                return fail(error, QCoreApplication::translate("Mods", "This Workshop item does not match the selected Steam app ID."));
            continue;
        }
        seen.insert(id);
        result.append(remoteItem(obj, appId, id, hasSteamCmd));
    }
    if (!requestedId.isEmpty() && result.isEmpty())
        return fail(error, unavailable());
    return result;
}

namespace {

bool transfer(QNetworkRequest request, const QByteArray& post, QIODevice& output,
              qint64 limit, int timeoutMs, bool* offline = nullptr)
{
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    QNetworkAccessManager manager;
    auto* reply = post.isEmpty() ? manager.get(request) : manager.post(request, post);
    reply->setReadBufferSize(256 * 1024);
    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);
    QObject::connect(&timer, &QTimer::timeout, reply, &QNetworkReply::abort);
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    bool ok = true;
    auto drain = [&] {
        while (ok && reply->bytesAvailable()) {
            const auto block = reply->read(128 * 1024);
            limit -= block.size();
            ok = !block.isEmpty() && limit >= 0 && output.write(block) == block.size();
            if (!ok)
                reply->abort();
        }
    };
    QObject::connect(reply, &QNetworkReply::readyRead, &loop, drain);
    timer.start(timeoutMs);
    if (!reply->isFinished())
        loop.exec();
    drain();
    const auto status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (offline)
        *offline = ok && (status == 0 || status >= 500
                          || (status == 200 && reply->error() != QNetworkReply::NoError));
    return ok && reply->error() == QNetworkReply::NoError && status == 200;
}

QVariantList lookup(const QString& app, const QString& id, const QString& text,
                    const QVariantMap& options, QString* error, bool& offline)
{
    offline = options.value("offline").toBool();
    if (offline)
        return fail(error, QCoreApplication::translate("Mods", "Steam Workshop is offline."));
    QNetworkRequest request;
    QByteArray post;
    if (!id.isEmpty()) {
        request.setUrl(QUrl("https://api.steampowered.com/ISteamRemoteStorage/GetPublishedFileDetails/v1/"));
        request.setHeader(QNetworkRequest::ContentTypeHeader, "application/x-www-form-urlencoded");
        post = "itemcount=1&publishedfileids%5B0%5D=" + id.toLatin1();
    } else {
        QUrl url("https://api.steampowered.com/IPublishedFileService/QueryFiles/v1/");
        QUrlQuery params;
        params.addQueryItem("appid", app);
        params.addQueryItem("query_type", "12");
        params.addQueryItem("search_text", QString::fromLatin1(QUrl::toPercentEncoding(text)));
        params.addQueryItem("return_metadata", "true");
        params.addQueryItem("return_children", "true");
        params.addQueryItem("return_short_description", "true");
        params.addQueryItem("numperpage", "50");
        url.setQuery(params);
        request.setUrl(url);
        request.setRawHeader("x-webapi-key", options.value("apiKey").toString().trimmed().toLatin1());
    }
    QBuffer buffer;
    buffer.open(QIODevice::WriteOnly);
    if (!transfer(request, post, buffer, 8 * 1024 * 1024, 20000, &offline)) {
        return fail(error, QCoreApplication::translate("Mods", "Steam Workshop request failed. Check your connection and, for text search, your Steam Web API key.") + " " + unavailable());
    }
    return workshop_detail::parseDetails(buffer.data(), app, id, automaticSteamCmd() || !steamCmd(options).isEmpty(), error);
}

QVariantList localResults(const ModContext& context, const QVariantMap& options,
                          const QString& id = {}, const QString& filter = {});
void matchAvailable(const ModContext& context, const QVariantMap& options, QVariantList& results);

} // namespace

QVariantList searchWorkshop(const ModContext& context, const QString& query,
                            const QVariantMap& options, QString* error)
{
    if (error)
        error->clear();
    if (!validApp(context.appId))
        return fail(error, QCoreApplication::translate("Mods", "A valid Steam app ID is required."));
    const QString text = query.trimmed();
    if (text.isEmpty())
        return localResults(context, options);
    const QString id = workshop_detail::itemId(text);
    static const QRegularExpression numeric("^[0-9]+$");
    if (id.isEmpty() && (numeric.match(text).hasMatch() || text.contains("://")))
        return fail(error, QCoreApplication::translate("Mods", "Enter a valid Steam Workshop item URL or published ID."));
    if (id.isEmpty()) {
        const auto key = options.value("apiKey").toString().trimmed();
        static const QRegularExpression validKey("^[A-Za-z0-9]+$");
        if (!validKey.match(key).hasMatch()) {
            const auto local = localResults(context, options, {}, text);
            if (!local.isEmpty())
                return local;
            return fail(error, QCoreApplication::translate("Mods", "Provide a Steam Web API key for text search, paste an item URL or ID, or clear the search to list installed items."));
        }
    }
    bool offline = false;
    auto results = lookup(context.appId, id, text, options, error, offline);
    if (offline && !id.isEmpty()) {
        results = localResults(context, options, id);
        if (!results.isEmpty() && error)
            error->clear();
        return results;
    }
    if (!results.isEmpty())
        matchAvailable(context, options, results);
    return results;
}

namespace {

bool safeName(const QString& name)
{
    static const QRegularExpression invalid(R"([\\/:*?"<>|\x00-\x1f])");
    static const QRegularExpression device(R"(^(con|prn|aux|nul|conin\$|conout\$|(?:com|lpt)[0-9¹²³]) *(\.|$))",
                                            QRegularExpression::CaseInsensitiveOption);
    return !name.isEmpty() && !name.endsWith('.') && !name.endsWith(' ')
        && !invalid.match(name).hasMatch() && !device.match(name).hasMatch();
}

bool regularFile(const QFileInfo& file)
{
    std::error_code error;
    return plain(file) && file.isFile()
        && std::filesystem::hard_link_count(file.filesystemFilePath(), error) == 1 && !error;
}

// Validate every existing component before creating anything. Reject aliases
// even when the final directory itself is a normal directory.
bool safeDirectory(QString path)
{
    path = QDir::fromNativeSeparators(path);
    if (!QDir::isAbsolutePath(path) || path.startsWith("//") || path.startsWith(':'))
        return false;
#ifdef Q_OS_WIN
    if (path.mid(1, 2) != ":/")
        return false;
    QDir dir(path.left(3));
#else
    QDir dir("/");
#endif
    const auto parts = path.mid(dir.absolutePath().size()).split('/', Qt::SkipEmptyParts);
    if (parts.isEmpty())
        return false;
    for (const auto& part : parts) {
        if (!safeName(part))
            return false;
        const QFileInfo node(dir, part);
        if (node.isSymLink() || node.isJunction() || node.isShortcut()
            || (node.exists() && (!node.isDir() || !plain(node))))
            return false;
        dir.setPath(node.absoluteFilePath());
    }
    return true;
}

bool overlaps(const QString& first, const QString& second)
{
    const auto key = [](const QString& path) {
        const QFileInfo info(path);
        const QString full = info.exists() ? info.canonicalFilePath() : info.absoluteFilePath();
        return full.normalized(QString::NormalizationForm_C).toCaseFolded() + '/';
    };
    const auto a = key(first);
    const auto b = key(second);
    return a.startsWith(b) || b.startsWith(a);
}

bool verifiedCopy(const QFileInfo& source, const QString& target)
{
    QFile input(source.absoluteFilePath());
    if (!QFile::copy(source.absoluteFilePath(), target))
        return false;
    QFile output(target);
    if (!input.open(QIODevice::ReadOnly) || !output.open(QIODevice::ReadOnly)
        || input.size() != source.size() || output.size() != source.size())
        return false;
    while (!input.atEnd()) {
        const auto bytes = input.read(256 * 1024);
        if (bytes.isEmpty() || output.read(bytes.size()) != bytes)
            return false;
    }
    return output.atEnd() && input.error() == QFile::NoError && output.error() == QFile::NoError;
}

struct CopyPlan {
    QStringList directories;
    QStringList files;
    qint64 remaining = maxPayload;
};

bool scanFolder(const QDir& root, const QString& relative, CopyPlan& plan, int depth)
{
    if (depth > 64)
        return false;
    const QDir dir(root.filePath(relative));
    QSet<QString> names;
    for (const auto& entry : dir.entryInfoList(entries, QDir::Name)) {
        const auto key = entry.fileName().normalized(QString::NormalizationForm_C).toCaseFolded();
        if (!plain(entry) || !safeName(entry.fileName())
            || names.contains(key) || plan.files.size() + plan.directories.size() >= 50000)
            return false;
        names.insert(key);
        const QString path = root.relativeFilePath(entry.absoluteFilePath());
        if (entry.isDir()) {
            plan.directories.append(path);
            if (!scanFolder(root, path, plan, depth + 1))
                return false;
        } else if (regularFile(entry) && entry.size() >= 0 && entry.size() <= plan.remaining) {
            plan.remaining -= entry.size();
            plan.files.append(path);
        } else {
            return false;
        }
    }
    return true;
}

// Frame names and sizes so a change of file boundaries cannot preserve the
// digest. Timestamps belong to the Steam-local identity, not the copied tree.
QString treeHash(const QDir& root, QString* version = nullptr)
{
    CopyPlan plan;
    if (!root.exists() || !plain(QFileInfo(root.path()))
        || !scanFolder(root, {}, plan, 0) || plan.files.isEmpty())
        return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    QCryptographicHash timestamps(QCryptographicHash::Sha256);
    for (const auto& path : plan.directories)
        hash.addData("D" + path.toUtf8() + '\0');
    for (const auto& path : plan.files) {
        const QFileInfo info(root, path);
        QFile file(info.absoluteFilePath());
        if (!regularFile(info) || !file.open(QIODevice::ReadOnly))
            return {};
        hash.addData("F" + path.toUtf8() + '\0' + QByteArray::number(file.size()) + ':');
        if (version)
            timestamps.addData(QByteArray::number(info.lastModified().toMSecsSinceEpoch()) + ':');
        if (!hash.addData(&file) || file.error() != QFile::NoError || file.pos() != info.size())
            return {};
    }
    const auto digest = hash.result();
    if (version) {
        timestamps.addData(digest);
        *version = "local-" + QString::fromLatin1(timestamps.result().toHex());
    }
    return QString::fromLatin1(digest.toHex());
}

QString localVersion(const QDir& root)
{
    QString version;
    treeHash(root, &version);
    return version;
}

bool copyFolder(const QFileInfo& folder, const QDir& destination)
{
    if (!plain(folder) || !folder.isDir() || folder.canonicalFilePath().isEmpty())
        return false;
    const QDir root(folder.canonicalFilePath());
    const auto relative = root.relativeFilePath(destination.absolutePath());
    if (!QDir::isAbsolutePath(relative) && relative != ".." && !relative.startsWith("../"))
        return false;
    CopyPlan plan;
    if (!scanFolder(root, {}, plan, 0) || plan.files.isEmpty())
        return false;
    for (const auto& path : plan.directories) {
        if (!destination.mkdir(path))
            return false;
    }
    for (const auto& path : plan.files) {
        const QFileInfo file(root.filePath(path));
        if (!regularFile(file) || file.canonicalFilePath() != file.absoluteFilePath()
            || !verifiedCopy(file, destination.filePath(path)))
            return false;
    }
    return true;
}

QString cacheRoot(const ModContext& context)
{
    if (!safeDirectory(context.dataRoot))
        return {};
    if (!context.gameRoot.isEmpty() && (!safeDirectory(context.gameRoot)
        || overlaps(context.gameRoot, context.dataRoot)))
        return {};
    const QString root = QDir(context.dataRoot).filePath("workshop-cache");
    return safeDirectory(root) ? root : QString();
}

struct CachedItem {
    QVariantMap item;
    QString folder;
    QString digest;
};

constexpr qint64 maxManifest = 1024 * 1024;

QString manifestHash(const QJsonObject& manifest)
{
    const auto bytes = QJsonDocument(manifest).toJson(QJsonDocument::Compact);
    return QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
}

bool validVersion(const QString& version)
{
    static const QRegularExpression local(R"(\Alocal-[0-9a-f]{64}\z)");
    return validId(version) || local.match(version).hasMatch();
}

QString cachedPreview(const QString& root, const QString& id)
{
    for (const auto& ext : {QString("png"), QString("jpg"), QString("jpeg")}) {
        const QFileInfo info(QDir(root).filePath(id + "/preview." + ext));
        if (!info.isFile() || !regularFile(info) || info.size() <= 0 || info.size() > 16 * 1024 * 1024)
            continue;
        QFile file(info.absoluteFilePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const auto bytes = file.read(8);
        const bool png = ext == "png" && bytes.startsWith("\x89PNG\r\n\x1a\n");
        const bool jpeg = ext != "png" && bytes.size() >= 3 && bytes.at(0) == char(0xff)
            && bytes.at(1) == char(0xd8) && bytes.at(2) == char(0xff);
        if (png || jpeg)
            return info.absoluteFilePath();
    }
    return {};
}

} // namespace

QString cachedWorkshopPreview(const ModContext& context, const QString& id)
{
    return validId(id) ? cachedPreview(cacheRoot(context), id) : QString();
}

namespace {

CachedItem readCache(const ModContext& context, const QString& root, const QString& id)
{
    if (root.isEmpty() || !validId(id))
        return {};
    const QDir dir(QDir(root).filePath(id));
    if (!dir.exists() || !plain(QFileInfo(dir.path())))
        return {};
    QFile file(dir.filePath("manifest.json"));
    if (!regularFile(QFileInfo(file)) || !file.open(QIODevice::ReadOnly) || file.size() > maxManifest)
        return {};
    auto manifest = QJsonDocument::fromJson(file.read(maxManifest + 1)).object();
    const auto checksum = manifest.take("checksum").toString();
    const auto version = manifest.value("version").toString();
    const auto folder = manifest.value("folder").toString();
    static const QRegularExpression generation(R"(\Apayload-[a-zA-Z0-9]{6}\z)");
    if (checksum != manifestHash(manifest) || manifest.value("format").toInt() != 1
        || manifest.value("gameId").toString() != context.gameId
        || manifest.value("appId").toString() != context.appId
        || manifest.value("sourceId").toString() != id || !validVersion(version)
        || !generation.match(folder).hasMatch())
        return {};
    const auto digest = treeHash(QDir(dir.filePath(folder)));
    if (digest.isEmpty() || digest != manifest.value("sha256").toString())
        return {};
    QStringList deps;
    const auto children = manifest.value("dependencies").toArray();
    for (const auto& child : children) {
        const auto dep = child.toString();
        if (!dep.startsWith("workshop-") || !validId(dep.mid(9)) || dep == "workshop-" + id)
            return {};
        deps.append(dep);
    }
    auto item = makeItem(context.appId, id, version);
    item.insert("name", manifest.value("name").toString());
    item.insert("dependencies", deps);
    item.insert("thumbnail", cachedPreview(root, id));
    return {item, folder, digest};
}

// Each generation is immutable. Only the atomic manifest commit makes it
// visible; an interrupted refresh leaves the previous generation usable.
bool publishCache(const ModContext& context, const QString& root, const QVariantMap& item,
                  const QDir& source, const CachedItem& previous)
{
    const auto id = item.value("sourceId").toString();
    const QDir dir(QDir(root).filePath(id));
    if (!safeDirectory(dir.path()) || !QDir().mkpath(dir.path()) || !safeDirectory(dir.path()))
        return false;
    const QFileInfo index(dir, "manifest.json");
    if (index.isSymLink() || index.isJunction() || (index.exists() && !regularFile(index)))
        return false;
    QTemporaryDir stage(dir.filePath("payload-XXXXXX"));
    const auto digest = treeHash(source);
    if (!stage.isValid() || digest.isEmpty()
        || !copyFolder(QFileInfo(source.path()), QDir(stage.path()))
        || treeHash(QDir(stage.path())) != digest)
        return false;
    QJsonObject manifest{{"format", 1}, {"gameId", context.gameId}, {"appId", context.appId},
                         {"sourceId", id}, {"version", item.value("version").toString()},
                         {"name", item.value("name").toString()},
                         {"dependencies", QJsonArray::fromStringList(item.value("dependencies").toStringList())},
                         {"folder", QDir(stage.path()).dirName()}, {"sha256", digest}};
    manifest.insert("checksum", manifestHash(manifest));
    const auto bytes = QJsonDocument(manifest).toJson(QJsonDocument::Compact);
    QSaveFile file(index.absoluteFilePath());
    if (bytes.size() > maxManifest || !file.open(QIODevice::WriteOnly)
        || file.write(bytes) != bytes.size() || !file.commit())
        return false;
    stage.setAutoRemove(false);
    if (!previous.folder.isEmpty()) {
        QDir old(dir.filePath(previous.folder));
        if (treeHash(old) == previous.digest)
            old.removeRecursively();
    }
    return true;
}

void markCache(QVariantMap& item, const CachedItem& cache, bool cacheOnly)
{
    if (cache.item.isEmpty())
        return;
    const bool matches = item.value("version") == cache.item.value("version");
    item.insert("cached", matches);
    item.insert("cacheStatus", !matches ? "stale" : cacheOnly ? "offline" : "current");
    const auto message = !matches
        ? QCoreApplication::translate("Mods", "Cached version is out of date.")
        : cacheOnly ? QCoreApplication::translate("Mods", "Cached copy. Update status unknown.")
                    : QCoreApplication::translate("Mods", "Cached and verified.");
    item.insert("summary", (message + "\n" + item.value("summary").toString()).trimmed());
    if (matches && item.value("public", true).toBool())
        item.insert("downloadable", true);
}

QVariantList localResults(const ModContext& context, const QVariantMap& options,
                          const QString& id, const QString& filter)
{
    const auto root = cacheRoot(context);
    QSet<QString> ids;
    if (!id.isEmpty())
        ids.insert(id);
    const auto rows = installed(context.appId, options, ids);
    QHash<QString, QVariantMap> local;
    QStringList order;
    for (const auto& row : rows) {
        const auto item = row.toMap();
        const auto key = item.value("sourceId").toString();
        local.insert(key, item);
        order.append(key);
    }
    if (!root.isEmpty()) {
        const auto folders = QDir(root).entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks);
        for (const auto& key : folders) {
            if (validId(key) && (id.isEmpty() || id == key) && !local.contains(key))
                order.append(key);
        }
    }
    QVariantList result;
    for (const auto& key : order) {
        const auto cache = readCache(context, root, key);
        auto item = local.value(key, cache.item);
        if (item.isEmpty() || !item.value("name").toString().contains(filter, Qt::CaseInsensitive))
            continue;
        markCache(item, cache, !local.contains(key));
        result.append(item);
    }
    return result;
}

void matchAvailable(const ModContext& context, const QVariantMap& options, QVariantList& results)
{
    const auto root = cacheRoot(context);
    QSet<QString> ids;
    for (const auto& row : results)
        ids.insert(row.toMap().value("sourceId").toString());
    const auto rows = installed(context.appId, options, ids);
    QHash<QString, QString> versions;
    for (const auto& row : rows) {
        const auto item = row.toMap();
        versions.insert(item.value("sourceId").toString(), item.value("version").toString());
    }
    for (auto& row : results) {
        auto item = row.toMap();
        const auto id = item.value("sourceId").toString();
        if (!versions.value(id).isEmpty()) {
            item.insert("installed", true);
            item.insert("downloadable", true);
            item.insert("version", versions.value(id));
        }
        markCache(item, readCache(context, root, id), false);
        if (!item.value("downloadable").toBool())
            item.insert("summary", (unavailable() + "\n" + item.value("summary").toString()).trimmed());
        row = item;
    }
}

// Valve's bootstrapper updates itself. Pin only the original installer archive,
// and publish a complete installation atomically under the per-user tools folder.
#ifdef Q_OS_WIN
constexpr auto cmdBinary = "steamcmd.exe";
constexpr auto cmdArchive = "steamcmd.zip";
constexpr auto cmdHash = "7669b170dee42db8ee2273775ed7dfb2d173bdba1b849f70d2c7b379290bce13";
#else
constexpr auto cmdBinary = "steamcmd.sh";
constexpr auto cmdArchive = "steamcmd_linux.tar.gz";
constexpr auto cmdHash = "cebf0046bfd08cf45da6bc094ae47aa39ebf4155e5ede41373b579b8f1071e7c";
#endif

bool unpackCmd(const QString& archive, const QString& target)
{
#ifdef Q_OS_WIN
    return extractModArchive(archive, target).ok;
#else
    const auto tar = QStandardPaths::findExecutable("tar", {"/usr/bin", "/bin"});
    QProcess unpack;
    if (tar.isEmpty())
        return false;
    unpack.start(tar, {"-xzf", archive, "-C", target});
    return unpack.waitForFinished(30000) && unpack.exitStatus() == QProcess::NormalExit
        && unpack.exitCode() == 0;
#endif
}

bool installCmd(const QDir& tools)
{
    QTemporaryDir tmp(tools.filePath(".setup-XXXXXX"));
    if (!tmp.isValid())
        return false;
    const QString archive = tmp.filePath(cmdArchive);
    QFile file(archive);
    const QUrl url(QStringLiteral("https://steamcdn-a.akamaihd.net/client/installer/") + cmdArchive);
    if (!file.open(QIODevice::ReadWrite | QIODevice::NewOnly)
        || !transfer(QNetworkRequest(url), {}, file, 16 * 1024 * 1024, 120000)
        || !file.seek(0) || QCryptographicHash::hash(file.readAll(), QCryptographicHash::Sha256).toHex() != cmdHash)
        return false;
    file.close();
    const auto target = tmp.filePath("steamcmd");
    if (!QDir().mkpath(target) || !unpackCmd(archive, target))
        return false;
    const QFileInfo exe(QDir(target), cmdBinary);
    return plain(exe) && exe.isFile() && exe.isExecutable()
        && QDir().rename(target, tools.filePath("steamcmd"));
}

ModResult runSteamCmd(const QString& executable, const QString& app, const QString& id,
                      const QDir& destination)
{
    QTemporaryDir staging;
    if (!staging.isValid() || executable.isEmpty())
        return {false, unavailable()};
    QProcess process;
    process.setWorkingDirectory(staging.path());
    process.setStandardInputFile(QProcess::nullDevice());
    process.setStandardOutputFile(QProcess::nullDevice());
    process.setStandardErrorFile(QProcess::nullDevice());
    process.start(executable, {"+@ShutdownOnFailedCommand", "1", "+@NoPromptForPassword", "1",
        "+force_install_dir", QDir::toNativeSeparators(staging.path()), "+login", "anonymous",
        "+workshop_download_item", app, id, "validate", "+quit"});
    if (!process.waitForStarted(10000) || !process.waitForFinished(600000)) {
        process.kill();
        process.waitForFinished(5000);
        return {false, QCoreApplication::translate("Mods", "SteamCMD could not start or timed out. Check your connection and try again.")};
    }
    const auto content = contentRoot(staging.path(), app);
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0
        || content.isEmpty() || !copyFolder(QFileInfo(QDir(content), id), destination))
        return {false, QCoreApplication::translate("Mods", "SteamCMD could not download this item anonymously. Open its page, subscribe in Steam, then choose List local.")};
    return {true, {}};
}

ModResult downloadWithCmd(const QVariantMap& options, const QString& app, const QString& id,
                          const QDir& destination)
{
    if (!options.value("steamCmd").toString().trimmed().isEmpty()) {
        const auto custom = steamCmd(options);
        if (custom.isEmpty())
            return {false, QCoreApplication::translate("Mods", "Invalid SteamCMD path. Clear it to use automatic setup.")};
        return runSteamCmd(custom, app, id, destination);
    }
    if (!automaticSteamCmd())
        return {false, unavailable()};
    const QDir tools(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/tools");
    const auto folder = tools.filePath("steamcmd");
    const auto setupError = QCoreApplication::translate("Mods", "Could not set up SteamCMD. Retry or choose your own SteamCMD path in options.");
    if (!safeDirectory(folder) || !QDir().mkpath(tools.path()))
        return {false, setupError};
    QLockFile lock(tools.filePath("steamcmd.lock"));
    lock.setStaleLockTime(0);
    if (!lock.tryLock())
        return {false, QCoreApplication::translate("Mods", "SteamCMD is busy. Try again shortly.")};
    const bool bootstrap = !QFileInfo::exists(folder);
    if (bootstrap && !installCmd(tools))
        return {false, setupError};
    const QFileInfo exe(QDir(folder), cmdBinary);
    if (!plain(exe) || !exe.isFile() || !exe.isExecutable())
        return {false, setupError};
    // The Windows bootstrapper relaunches itself during updates. Its exit code
    // does not reliably reflect the result of commands passed to the new child.
    if (bootstrap) {
        QProcess init;
        init.setWorkingDirectory(folder);
        init.setStandardInputFile(QProcess::nullDevice());
        init.setStandardOutputFile(QProcess::nullDevice());
        init.setStandardErrorFile(QProcess::nullDevice());
        init.start(exe.absoluteFilePath(), {"+quit"});
        if (!init.waitForStarted(10000) || !init.waitForFinished(600000)) {
            init.kill();
            init.waitForFinished(5000);
            return {false, setupError};
        }
    }
    return runSteamCmd(exe.absoluteFilePath(), app, id, destination);
}

ModResult fetchPublicFile(const QVariantMap& item, const QDir& destination)
{
    const auto url = item.value("fileUrl").toUrl();
    const auto size = item.value("size").toLongLong();
    QTemporaryDir staging;
    if (!staging.isValid() || url.isEmpty() || size < 0 || size > maxPayload)
        return {false, unavailable()};
    const QString name = item.value("filename").toString().replace('\\', '/').section('/', -1);
    QFile file(staging.filePath("payload"));
    if (!file.open(QIODevice::NewOnly | QIODevice::ReadWrite)
        || !transfer(QNetworkRequest(url), {}, file, size ? size : maxPayload, 120000)
        || !file.flush() || !file.size() || (size && file.size() != size) || !file.seek(0))
        return {false, unavailable()};
    const auto header = file.peek(8);
    file.close();
    const QString suffix = QFileInfo(name).suffix().toLower();
    if (header.startsWith("PK\003\004") || header.startsWith(QByteArray::fromHex("377abcaf271c"))
        || suffix == "zip" || suffix == "7z"
        || suffix == "rar" || suffix == "tar" || suffix == "gz" || suffix == "tgz")
        return extractModArchive(file.fileName(), destination.absolutePath());
    if (!safeName(name))
        return {false, unavailable()};
    if (!verifiedCopy(QFileInfo(file), destination.filePath(name)))
        return {false, QCoreApplication::translate("Mods", "Could not verify the downloaded Workshop file.")};
    return {true, {}};
}

ModResult changedItem()
{
    return {false, QCoreApplication::translate("Mods", "The Workshop item changed. Refresh the search and try again.")};
}

ModResult restoreCache(const QString& root, const CachedItem& cache, const QDir& destination)
{
    if (root.isEmpty() || cache.item.isEmpty())
        return changedItem();
    const QDir dir(QDir(root).filePath(cache.item.value("sourceId").toString()));
    if (!copyFolder(QFileInfo(dir, cache.folder), destination) || treeHash(destination) != cache.digest)
        return {false, QCoreApplication::translate("Mods", "Could not verify the cached Workshop item.")};
    return {true, {}};
}

ModResult saveDownload(const ModContext& context, const QVariantMap& item, const QDir& destination,
                       const CachedItem& previous)
{
    if (context.dataRoot.isEmpty())
        return {true, {}};
    const auto root = cacheRoot(context);
    if (root.isEmpty() || !publishCache(context, root, item, destination, previous))
        return {false, QCoreApplication::translate("Mods", "Could not save the verified Workshop item to the cache.")};
    return {true, {}};
}

ModResult importInstalled(const ModContext& context, const QVariantMap& item,
                          const QVariantMap& options, const QDir& destination, const CachedItem& cache)
{
    const auto id = item.value("sourceId").toString();
    const auto version = item.value("version").toString();
    const bool hit = cache.item.value("version").toString() == version;
    for (const auto& lib : libraries(options)) {
        const QString content = contentRoot(lib, context.appId);
        if (content.isEmpty())
            continue;
        const QFileInfo folder(QDir(content).filePath(id));
        if (!folder.exists())
            continue;
        const QDir source(folder.absoluteFilePath());
        if (!folder.isDir() || !plain(folder) || overlaps(source.path(), destination.path())
            || (!context.dataRoot.isEmpty() && overlaps(source.path(), cacheRoot(context)))
            || version != localVersion(source))
            return changedItem();
        if (hit)
            return restoreCache(cacheRoot(context), cache, destination);
        QString copiedVersion;
        if (copyFolder(folder, destination) && treeHash(source, &copiedVersion) == treeHash(destination)
            && copiedVersion == version)
            return saveDownload(context, item, destination, cache);
        return {false, QCoreApplication::translate("Mods", "Could not safely copy and verify this installed Workshop item.")};
    }
    if (hit)
        return restoreCache(cacheRoot(context), cache, destination);
    return {false, unavailable()};
}

bool validDestination(const QFileInfo& target)
{
    return safeDirectory(target.filePath()) && target.isDir() && plain(target) && target.isWritable()
        && !target.canonicalFilePath().isEmpty() && QDir(target.absoluteFilePath()).isEmpty(entries);
}

ModResult fetchRemote(const QVariantMap& fresh, const QVariantMap& options, const QDir& destination)
{
    if (!fresh.value("downloadable").toBool())
        return {false, unavailable()};
    if (!fresh.value("fileUrl").toUrl().isEmpty()) {
        const auto result = fetchPublicFile(fresh, destination);
        if (result.ok || !destination.isEmpty(entries) || (!automaticSteamCmd() && steamCmd(options).isEmpty()))
            return result;
    }
    return downloadWithCmd(options, fresh.value("appId").toString(),
                       fresh.value("sourceId").toString(), destination);
}

ModResult remoteDownload(const ModContext& context, const QVariantMap& item,
                         const QVariantMap& options, const QDir& destination, const CachedItem& cache)
{
    const bool hit = cache.item.value("version") == item.value("version");
    if (item.value("cacheStatus") == "offline")
        return hit ? restoreCache(cacheRoot(context), cache, destination) : changedItem();

    // Resolve visibility, consumer app, time_updated and download URL again.
    bool offline = false;
    QString error;
    const auto results = lookup(context.appId, item.value("sourceId").toString(), {}, options, &error, offline);
    if (results.isEmpty()) {
        if (offline && hit)
            return restoreCache(cacheRoot(context), cache, destination);
        return {false, error};
    }
    const auto fresh = results.first().toMap();
    if (fresh.value("version") != item.value("version"))
        return changedItem();
    if (hit && fresh.value("public").toBool())
        return restoreCache(cacheRoot(context), cache, destination);
    const auto result = fetchRemote(fresh, options, destination);
    return result.ok ? saveDownload(context, fresh, destination, cache) : result;
}

} // namespace

ModResult downloadWorkshop(const ModContext& context, const QVariantMap& item,
                           const QVariantMap& options, const QString& emptyDestination)
{
    const QString id = item.value("sourceId").toString();
    const QString app = context.appId;
    if (!validApp(app) || !validId(id) || item.value("appId").toString() != app
        || item.value("source") != "workshop" || item.value("id").toString() != "workshop-" + id)
        return {false, QCoreApplication::translate("Mods", "Invalid Workshop item or Steam app ID.")};

    const QFileInfo target(emptyDestination);
    const auto root = cacheRoot(context);
    if (!validDestination(target)
        || (!context.gameRoot.isEmpty() && (!safeDirectory(context.gameRoot)
            || overlaps(context.gameRoot, emptyDestination)))
        || (!context.dataRoot.isEmpty() && (root.isEmpty() || overlaps(root, emptyDestination))))
        return {false, QCoreApplication::translate("Mods", "Select an empty folder for the Workshop item.")};
    const QDir destination(target.canonicalFilePath());
    const auto version = item.value("version").toString();
    if (!validVersion(version))
        return changedItem();
    const auto cache = readCache(context, root, id);
    if (item.value("installed").toBool() || version.startsWith("local-"))
        return importInstalled(context, item, options, destination, cache);
    return remoteDownload(context, item, options, destination, cache);
}

} // namespace arachnel::mods
