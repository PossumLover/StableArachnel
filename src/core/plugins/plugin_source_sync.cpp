#include "plugin_source_sync.h"

#include "catalog_disk_cache.h"
#include "catalog_snapshot.h"
#include "plugin_api.h"
#include "plugin_catalog_json.h"
#include "json_row_scanner.h"
#include "plugin_host.h"
#include "crash_log.h"
#include "process_memory.h"

#include <QDateTime>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QMutexLocker>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSet>
#include <QUrl>
#include <QThread>
#include <QThreadPool>
#include <QtConcurrent>

#include <algorithm>

namespace arachnel::core {

namespace {

using namespace jsonrows;

constexpr qsizetype kRowsPerBatch = 1024;
// First-start preview: ~600 KB of a 70 MB feed is ~1000 newest-first rows, enough to fill the
// grid while the remaining ~99% downloads.
constexpr qsizetype kPreviewPrefixBytes = 600'000;
constexpr qsizetype kPreviewMaxRows = 1024;

struct SourceDescriptor {
    QUrl url;
    QByteArrayList rowsKeys;
    qint64 ttlSeconds = 0;
    int minRows = 1;
    bool parallel = false;
    QByteArray userAgent = "Arachnel/0.1";
    QList<QPair<QByteArray, QByteArray>> headers;
    bool valid = false;
};

SourceDescriptor parseDescriptor(const QByteArray& json)
{
    SourceDescriptor d;
    const QJsonObject o = QJsonDocument::fromJson(json).object();
    const QString url = o.value(QStringLiteral("url")).toString().trimmed();
    d.url = QUrl(url);
    if (!d.url.isValid()
        || (d.url.scheme() != QLatin1String("http") && d.url.scheme() != QLatin1String("https")))
        return d;
    for (const QJsonValue& k : o.value(QStringLiteral("rowsKeys")).toArray())
        d.rowsKeys.append(k.toString().toUtf8());
    d.ttlSeconds = std::max<qint64>(0, static_cast<qint64>(o.value(QStringLiteral("ttlSeconds")).toDouble(0)));
    d.minRows = std::max(1, o.value(QStringLiteral("minRows")).toInt(1));
    d.parallel = o.value(QStringLiteral("parallel")).toBool(false);
    const QString ua = o.value(QStringLiteral("userAgent")).toString().trimmed();
    if (!ua.isEmpty())
        d.userAgent = ua.toUtf8();
    const QJsonObject headers = o.value(QStringLiteral("headers")).toObject();
    for (auto it = headers.constBegin(); it != headers.constEnd(); ++it)
        d.headers.append({it.key().toUtf8(), it.value().toString().toUtf8()});
    d.valid = true;
    return d;
}

// ---- download ----------------------------------------------------------------------------

enum class FetchStatus { Ok, NotModified, Error };

FetchStatus fetchToFile(const SourceDescriptor& d, const QByteArray& etag, const QString& tmpPath,
                        QByteArray* newEtag, QString* error,
                        const std::function<void(const QByteArray&)>& onPrefix = {})
{
    QNetworkAccessManager nam;
    QNetworkRequest req(d.url);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                     QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setHeader(QNetworkRequest::UserAgentHeader, d.userAgent);
    req.setTransferTimeout(30000);
    // No Accept-Encoding override: Qt negotiates gzip/deflate and inflates transparently.
    for (const auto& h : d.headers)
        req.setRawHeader(h.first, h.second);
    if (!etag.isEmpty())
        req.setRawHeader("If-None-Match", etag);

    QFile out(tmpPath);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        *error = QStringLiteral("cannot write %1").arg(tmpPath);
        return FetchStatus::Error;
    }

    QNetworkReply* reply = nam.get(req);
    bool writeFailed = false;
    QByteArray prefix;
    bool prefixSent = !onPrefix;
    QObject::connect(reply, &QNetworkReply::readyRead, reply, [&]() {
        const QByteArray chunk = reply->readAll();
        if (out.write(chunk) != chunk.size())
            writeFailed = true;
        if (!prefixSent) {
            prefix.append(chunk);
            if (prefix.size() >= kPreviewPrefixBytes && reply->error() == QNetworkReply::NoError) {
                prefixSent = true;
                onPrefix(prefix);
                prefix = QByteArray();
            }
        }
    });
    QEventLoop loop;
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    loop.exec();

    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QNetworkReply::NetworkError netError = reply->error();
    const QString netErrorText = reply->errorString();
    if (netError == QNetworkReply::NoError)
        out.write(reply->readAll());
    *newEtag = reply->rawHeader("ETag");
    reply->deleteLater();
    out.close();

    if (status == 304) {
        QFile::remove(tmpPath);
        return FetchStatus::NotModified;
    }
    if (netError != QNetworkReply::NoError || writeFailed || QFileInfo(tmpPath).size() <= 0) {
        QFile::remove(tmpPath);
        *error = netError != QNetworkReply::NoError ? netErrorText
                                                    : QStringLiteral("empty or truncated download");
        return FetchStatus::Error;
    }
    return FetchStatus::Ok;
}

qsizetype previewArrayStart(const QByteArray& prefix, const QByteArrayList& rowsKeys)
{
    const char* p = prefix.constData();
    const qsizetype n = prefix.size();
    const qsizetype first = skipSpace(p, n, 0);
    if (first == n || p[first] == '[')
        return first;
    for (const QByteArray& key : rowsKeys) {
        const QByteArray needle = '"' + key + '"';
        for (qsizetype k = prefix.indexOf(needle); k >= 0; k = prefix.indexOf(needle, k + 1)) {
            const qsizetype colon = skipSpace(p, n, k + needle.size());
            if (colon == n || p[colon] != ':')
                continue;
            const qsizetype array = skipSpace(p, n, colon + 1);
            if (array < n && p[array] == '[')
                return array;
        }
    }
    return n;
}

// Rows of the feed's array that are complete inside `prefix` (the start of the download).
QByteArray previewRowsJson(const QByteArray& prefix, const QByteArrayList& rowsKeys)
{
    const char* p = prefix.constData();
    const qsizetype n = prefix.size();
    qsizetype i = previewArrayStart(prefix, rowsKeys);
    if (i == n)
        return {};
    ++i;

    QByteArray rows("[");
    qsizetype count = 0;
    while (count < kPreviewMaxRows) {
        i = skipSpace(p, n, i);
        if (i >= n)
            break;
        if (p[i] == ',') {
            ++i;
            continue;
        }
        if (p[i] != '{')
            break;
        const qsizetype stop = skipValue(p, n, i);
        if (stop < 0)
            break; // the row is cut off by the end of the prefix
        if (count > 0)
            rows.append(',');
        rows.append(p + i, stop - i);
        ++count;
        i = stop;
    }
    if (count == 0)
        return {};
    rows.append(']');
    return rows;
}

QByteArray keySuffix(const QString& pluginVersion)
{
    return '|' + pluginVersion.toUtf8() + "|x" + QByteArray::number(ARACHNEL_PLUGIN_SOURCE_EXT_VERSION);
}

QString pluginVersionOf(const PluginHost& host, const QString& id)
{
    for (const SourcePluginInfo& info : host.pluginInfos()) {
        if (info.id == id)
            return info.pluginVersion;
    }
    return {};
}

QMutex* mutexForSource(const QString& sourceId)
{
    // One sync per source at a time. The first load and a background revalidation can
    // overlap; on Windows the one still mapping <source>.src blocked the other from
    // replacing it, and both downloaded into the same .tmp: 58 "cannot store downloaded
    // catalog" fallbacks in a week of run.log. The second caller now waits, then finds
    // the feed fresh and returns from the cache.
    static QMutex registryMutex;
    static QHash<QString, QMutex*> sourceMutexes; // one per source id, never freed
    QMutexLocker registryLock(&registryMutex);
    QMutex*& slot = sourceMutexes[sourceId];
    if (!slot)
        slot = new QMutex;
    return slot;
}

struct RawFeed {
    QString path;
    QByteArray storedKey;
    QByteArray etag;
    qint64 savedAtMs = 0;
    bool available = false;
};

RawFeed cachedRawFeed(const QString& sourceId)
{
    RawFeed feed;
    feed.path = CatalogDiskCache::sidecarPath(sourceId, QStringLiteral(".src"));
    QDir().mkpath(CatalogDiskCache::cacheDir());
    feed.storedKey = CatalogDiskCache::storedPayloadKey(sourceId);
    CatalogDiskCache::loadPayload(sourceId, nullptr, &feed.etag, &feed.savedAtMs);
    feed.available = QFileInfo(feed.path).size() > 0 && feed.storedKey.contains('|');
    if (!feed.available)
        feed.etag.clear(); // A 304 without the matching bytes is unusable.
    return feed;
}

bool isFresh(const RawFeed& feed, qint64 ttlSeconds)
{
    const qint64 age = QDateTime::currentMSecsSinceEpoch() - feed.savedAtMs;
    return feed.available && feed.savedAtMs > 0 && age >= 0 && age < ttlSeconds * 1000;
}

struct BatchOut {
    bool ok = false;
    QVector<CatalogEntry> entries;
    QStringList supersedes;
};

BatchOut normalizeRows(const PluginHost& host, const QString& sourceId, const QByteArray& rows)
{
    BatchOut out;
    const QByteArray json = host.pluginNormalizeRows(sourceId, rows.constData(), rows.size());
    if (!json.isEmpty()) {
        out.entries = parsePluginCatalogJsonEx(json, sourceId, &out.supersedes);
        out.ok = true;
    }
    return out;
}

void removeSuperseded(QVector<CatalogEntry>& entries, const QSet<QString>& hidden)
{
    if (!hidden.isEmpty())
        entries.removeIf([&](const CatalogEntry& entry) { return hidden.contains(entry.id); });
}

FetchStatus refreshRawFeed(const PluginHost& host, const QString& sourceId, const SourceDescriptor& desc,
                           RawFeed& feed, const PluginSourcePreview& preview, QString& error)
{
    std::function<void(const QByteArray&)> onPrefix;
    if (preview && !feed.available) {
        onPrefix = [&](const QByteArray& prefix) {
            const QByteArray rows = previewRowsJson(prefix, desc.rowsKeys);
            if (rows.isEmpty())
                return;
            auto batch = normalizeRows(host, sourceId, rows);
            removeSuperseded(batch.entries, QSet<QString>(batch.supersedes.begin(), batch.supersedes.end()));
            if (!batch.entries.isEmpty())
                preview(std::move(batch.entries));
        };
    }
    const QString tmp = feed.path + QStringLiteral(".tmp");
    QByteArray tag;
    const auto status = fetchToFile(desc, feed.etag, tmp, &tag, &error, onPrefix);
    if (status == FetchStatus::Ok) {
        QFile::remove(feed.path);
        if (!QFile::rename(tmp, feed.path)) {
            QFile::remove(tmp);
            error = QStringLiteral("cannot store downloaded catalog");
            return FetchStatus::Error;
        }
        feed.etag = tag;
    } else if (feed.available) {
        error.clear(); // Keep serving cached bytes offline without renewing their TTL.
    }
    return status;
}

bool reuseCatalog(const QString& sourceId, const QByteArray& key, const QByteArray& knownKey,
                 bool allowSnapshot, PluginSourceSyncResult& result)
{
    if (key == knownKey)
        result.status = PluginSourceSyncResult::Status::Unchanged;
    else if (allowSnapshot && CatalogSnapshot::load(sourceId, key, &result.entries))
        result.status = PluginSourceSyncResult::Status::Loaded;
    else {
        result.entries.clear();
        return false;
    }
    result.payloadKey = key;
    return true;
}

QVector<BatchOut> normalizeBatches(const PluginHost& host, const QString& sourceId, const char* data,
                                   const QVector<RowSpan>& spans, bool parallel)
{
    struct Batch {
        qsizetype first;
        qsizetype last; // exclusive
    };
    QVector<Batch> batches;
    for (qsizetype i = 0; i < spans.size(); i += kRowsPerBatch)
        batches.append({i, std::min<qsizetype>(i + kRowsPerBatch, spans.size())});

    const auto runBatch = [&](const Batch& b) {
        QByteArray input;
        qsizetype total = 2;
        for (qsizetype i = b.first; i < b.last; ++i)
            total += spans.at(i).end - spans.at(i).begin + 1;
        input.reserve(total);
        input.append('[');
        for (qsizetype i = b.first; i < b.last; ++i) {
            if (i > b.first)
                input.append(',');
            input.append(data + spans.at(i).begin, spans.at(i).end - spans.at(i).begin);
        }
        input.append(']');
        return normalizeRows(host, sourceId, input);
    };

    QVector<BatchOut> outs;
    if (parallel && batches.size() > 1) {
        // At most 4 batches in flight. Each holds its input rows, the plugin's output and a
        // QJsonDocument at once; on every core that was ~250 MB of transient memory for a
        // 64k-row feed (56 MB of rows), for under a second saved.
        QThreadPool pool;
        pool.setMaxThreadCount(qBound(1, QThread::idealThreadCount() / 2, 4));
        outs = QtConcurrent::blockingMapped<QVector<BatchOut>>(
            &pool, batches, [&](const Batch& b) { return runBatch(b); });
    } else {
        outs.reserve(batches.size());
        for (const Batch& b : batches)
            outs.append(runBatch(b));
    }
    return outs;
}

void mergeBatches(QVector<BatchOut>& outs, int minRows, PluginSourceSyncResult& result)
{
    QSet<QString> superseded;
    qsizetype total = 0;
    for (const BatchOut& o : outs) {
        if (!o.ok) {
            result.error = QStringLiteral("plugin could not normalize the catalog");
            return;
        }
        total += o.entries.size();
        for (const QString& id : o.supersedes)
            superseded.insert(id);
    }

    result.entries.reserve(total);
    for (BatchOut& o : outs) {
        removeSuperseded(o.entries, superseded);
        for (CatalogEntry& entry : o.entries)
            result.entries.append(std::move(entry));
        o.entries.clear();
    }
    if (result.entries.size() < minRows) {
        result.error = QStringLiteral("catalog has too few rows (%1)").arg(result.entries.size());
        result.entries.clear();
    }
}

PluginSourceSyncResult loadRawCatalog(const PluginHost& host, const QString& sourceId,
                                      const SourceDescriptor& desc, const RawFeed& feed,
                                      FetchStatus status, const QByteArray& knownKey, const QByteArray& suffix)
{
    PluginSourceSyncResult result;
    QFile raw(feed.path);
    if (!raw.open(QIODevice::ReadOnly)) {
        result.error = QStringLiteral("cannot read cached catalog");
        return result;
    }
    const qint64 rawSize = raw.size();
    uchar* mapped = raw.map(0, rawSize);
    QByteArray fallbackBuffer;
    if (!mapped)
        fallbackBuffer = raw.readAll();
    const QByteArray bytes = mapped ? QByteArray::fromRawData(reinterpret_cast<const char*>(mapped), rawSize)
                                    : fallbackBuffer;
    const QByteArray key = CatalogDiskCache::payloadFingerprint(bytes) + suffix;
    if (reuseCatalog(sourceId, key, knownKey, status != FetchStatus::Ok, result)) {
        if (status != FetchStatus::Error)
            CatalogDiskCache::saveMeta(sourceId, key, feed.etag);
        return result;
    }
    Range range;
    QVector<RowSpan> spans;
    const bool scanned = locateRows(bytes.constData(), bytes.size(), desc.rowsKeys, &range)
        && collectRowSpans(bytes.constData(), bytes.size(), range, &spans);
    if (!scanned || spans.isEmpty()) {
        result.error = QStringLiteral("unexpected catalog layout");
        return result;
    }
    auto outs = normalizeBatches(host, sourceId, bytes.constData(), spans, desc.parallel);
    raw.close(); // Releases the mapping before assembling the catalog.
    logMemoryStage(QStringLiteral("source batches normalized %1 batches=%2").arg(sourceId).arg(outs.size()));
    mergeBatches(outs, desc.minRows, result);
    if (!result.error.isEmpty())
        return result;
    // Snapshot first, then the meta key: the two never disagree.
    CatalogSnapshot::save(sourceId, key, result.entries);
    CatalogDiskCache::saveMeta(sourceId, key, feed.etag);

    // A stale payload from the catalog_json path must not outlive the new raw feed.
    QFile::remove(CatalogDiskCache::sidecarPath(sourceId, QStringLiteral(".json")));

    result.status = PluginSourceSyncResult::Status::Loaded;
    result.payloadKey = key;
    return result;
}

} // namespace

bool pluginCatalogSourceEnabled()
{
    return !qEnvironmentVariableIsSet("ARACHNEL_DISABLE_PLUGIN_SOURCE");
}

QByteArray pluginCatalogSourceKeySuffix(const PluginHost& host, const QString& sourceId)
{
    if (!pluginCatalogSourceEnabled() || !host.pluginHasCatalogSource(sourceId))
        return {};
    return keySuffix(pluginVersionOf(host, sourceId));
}

PluginSourceSyncResult syncPluginCatalogSource(const PluginHost& host, const QString& sourceId,
                                               const QByteArray& knownKey, bool force,
                                               const PluginSourcePreview& onPreview)
{
    QMutexLocker sourceLock(mutexForSource(sourceId));
    PluginSourceSyncResult result;
    if (!pluginCatalogSourceEnabled() || !host.pluginHasCatalogSource(sourceId)) {
        result.error = QStringLiteral("catalog source not available");
        return result;
    }
    const SourceDescriptor desc = parseDescriptor(host.pluginCatalogSourceDescriptor(sourceId));
    if (!desc.valid) {
        result.error = QStringLiteral("invalid catalog source descriptor");
        return result;
    }

    const QByteArray suffix = keySuffix(pluginVersionOf(host, sourceId));
    RawFeed feed = cachedRawFeed(sourceId);
    FetchStatus status = FetchStatus::Error;
    if (force || !isFresh(feed, desc.ttlSeconds)) {
        status = refreshRawFeed(host, sourceId, desc, feed, onPreview, result.error);
        if (!result.error.isEmpty())
            return result;
    }
    if (status != FetchStatus::Ok && feed.available && feed.storedKey.endsWith(suffix)) {
        if (status == FetchStatus::NotModified)
            CatalogDiskCache::saveMeta(sourceId, feed.storedKey, feed.etag);
        if (reuseCatalog(sourceId, feed.storedKey, knownKey, true, result))
            return result;
    }
    return loadRawCatalog(host, sourceId, desc, feed, status, knownKey, suffix);
}

} // namespace arachnel::core
