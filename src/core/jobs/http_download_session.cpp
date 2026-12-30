#include "http_download_session.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSaveFile>
#include <memory>
#include <QUrl>
#include <QCoreApplication>

namespace arachnel::core {

struct HttpDownloadSession::Impl {
    QNetworkAccessManager network;
    QHash<QString, QNetworkReply*> replies;
};

namespace {

QString filenameFromContentDisposition(const QString& header)
{
    const QRegularExpression re(QStringLiteral(R"(filename\*?=(?:UTF-8''|")?([^";]+))"),
                              QRegularExpression::CaseInsensitiveOption);
    const auto match = re.match(header);
    if (!match.hasMatch())
        return {};
    return QUrl::fromPercentEncoding(match.captured(1).toUtf8());
}

QString sanitizeFileName(QString name)
{
    name.replace(QRegularExpression(QStringLiteral(R"([<>:"/\\|?*])")), QStringLiteral("_"));
    return name.trimmed();
}

// The server's name for the download, else the link's, made safe as a file name.
QString downloadFileName(const QNetworkReply* reply)
{
    QString name = filenameFromContentDisposition(
        reply->header(QNetworkRequest::ContentDispositionHeader).toString());
    if (name.isEmpty())
        name = QFileInfo(reply->url().path()).fileName();
    name = sanitizeFileName(name);
    if (name.isEmpty() || name == QLatin1String(".") || name == QLatin1String(".."))
        return QStringLiteral("download.bin");
    return name;
}

QNetworkRequest downloadRequest(const QUrl& source, const QString& referer)
{
    QNetworkRequest request(source);
    request.setTransferTimeout(60000);
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("Mozilla/5.0 (Windows NT 10.0; Win64; x64) Arachnel/0.1"));
    if (!referer.isEmpty())
        request.setRawHeader("Referer", referer.toUtf8());
    return request;
}

// Small plain-text responses are often refusal pages served with HTTP 200.
// Check before committing so a failed retry preserves the previous archive.
constexpr int maxRefusalBytes = 8 * 1024;

bool looksLikeRefusedDownload(const QByteArray& head, QString* messageOut)
{
    // XZ is FD 37 7A 58 5A. Hex escapes are greedy, so "\xFD7zXZ" parsed as \xFD7
    // (out of range, truncated) and never matched a real .xz - spell the 7 as \x37.
    static const QList<QByteArray> archiveMagic = {
        QByteArrayLiteral("PK"), QByteArrayLiteral("Rar!"), QByteArrayLiteral("7z"),
        QByteArrayLiteral("MZ"), QByteArrayLiteral("\x1F\x8B"), QByteArrayLiteral("\xFD\x37zXZ"),
        QByteArrayLiteral("ustar"),
    };
    for (const QByteArray& magic : archiveMagic) {
        if (head.startsWith(magic))
            return false;
    }

    for (const char c : head) {  // printable text = an error page, not a payload
        const unsigned char u = static_cast<unsigned char>(c);
        if (u < 0x09 || (u > 0x0D && u < 0x20))
            return false;
    }

    if (messageOut) {
        QString text = QString::fromUtf8(head).simplified();
        if (text.size() > 200)
            text = text.left(200) + QStringLiteral("...");
        *messageOut = text;
    }
    return true;
}

// Streams one reply into a QSaveFile, so an existing file is only replaced by a complete download.
struct DownloadOutput {
    QSaveFile file;
    QByteArray prefix;
    QString error;

    void drain(QNetworkReply* reply, const QString& saveDirectory)
    {
        if (!error.isEmpty() || reply->error() != QNetworkReply::NoError)
            return;
        if (!file.isOpen()) {
            file.setFileName(QDir(saveDirectory).absoluteFilePath(downloadFileName(reply)));
            if (!file.open(QIODevice::WriteOnly)) {
                error = file.errorString();
                return;
            }
        }
        while (reply->bytesAvailable() > 0) {
            const QByteArray bytes = reply->read(256 * 1024);
            if (prefix.size() < maxRefusalBytes)
                prefix.append(bytes.constData(), qMin(bytes.size(), maxRefusalBytes - prefix.size()));
            if (bytes.isEmpty() || file.write(bytes) != bytes.size()) {
                error = bytes.isEmpty() ? reply->errorString() : file.errorString();
                break;
            }
        }
    }

    // The error that ends this download, or empty when it was saved.
    QString finish(const QNetworkReply* reply)
    {
        if (error.isEmpty() && reply->error() != QNetworkReply::NoError)
            error = reply->errorString();
        if (error.isEmpty() && file.pos() == 0)
            error = QCoreApplication::translate("Core", "The server returned an empty download.");
        QString refusal;
        if (error.isEmpty() && file.pos() <= maxRefusalBytes && looksLikeRefusedDownload(prefix, &refusal))
            error = refusal.isEmpty()
                ? QCoreApplication::translate("Core", "Download refused by the server")
                : QCoreApplication::translate("Core", "Download refused: %1").arg(refusal);
        if (error.isEmpty() && !file.commit())
            error = file.errorString();
        return error;
    }
};

} // namespace

HttpDownloadSession::HttpDownloadSession(QObject* parent)
    : QObject(parent)
    , m_impl(new Impl)
{
}

HttpDownloadSession::~HttpDownloadSession()
{
    shutdown();
}

void HttpDownloadSession::shutdown()
{
    if (!m_impl)
        return;

    for (auto it = m_impl->replies.begin(); it != m_impl->replies.end(); ++it) {
        QNetworkReply* reply = it.value();
        if (!reply)
            continue;
        reply->disconnect(this);
        reply->abort();
        delete reply;
    }
    m_impl->replies.clear();
    delete m_impl;
    m_impl = nullptr;
}

bool HttpDownloadSession::addJob(const QString& jobId, const QString& url, const QString& referer,
                                 const QString& saveDirectory)
{
    if (!m_impl || jobId.isEmpty() || url.isEmpty() || saveDirectory.isEmpty()
        || m_impl->replies.contains(jobId))
        return false;
    if (!QDir().mkpath(saveDirectory))
        return false;
    const QUrl source(url);
    if (source.scheme() != QStringLiteral("http") && source.scheme() != QStringLiteral("https"))
        return false;

    QNetworkReply* reply = m_impl->network.get(downloadRequest(source, referer));
    reply->setReadBufferSize(1024 * 1024);
    m_impl->replies.insert(jobId, reply);

    connect(reply, &QNetworkReply::downloadProgress, this,
            [this, jobId](qint64 received, qint64 total) {
                const int progress =
                    total > 0 ? static_cast<int>((received * 100) / total) : 0;
                emit httpProgress(jobId, progress, received, total);
            });
    auto out = std::make_shared<DownloadOutput>();
    connect(reply, &QNetworkReply::readyRead, this, [reply, out, saveDirectory] {
        out->drain(reply, saveDirectory);
        if (!out->error.isEmpty()) reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [this, jobId, reply, out, saveDirectory] {
        m_impl->replies.remove(jobId);
        out->drain(reply, saveDirectory);
        reply->deleteLater();
        if (const QString error = out->finish(reply); !error.isEmpty())
            emit httpFailed(jobId, error);
        else
            emit httpFinished(jobId, out->file.fileName());
    });
    return true;
}

void HttpDownloadSession::cancel(const QString& jobId)
{
    if (!m_impl)
        return;
    if (QNetworkReply* reply = m_impl->replies.take(jobId)) {
        // Disconnect first so abort() cannot re-enter finished → deleteLater, then bare delete.
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
    }
}

} // namespace arachnel::core
