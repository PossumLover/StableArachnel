#pragma once
// A scripted QNetworkAccessManager for tests: every request is recorded and answered by
// `handler` on the next turn of the event loop, optionally in chunks or two halves.
#include <QByteArray>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>

#include <cstring>
#include <functional>

struct Response {
    QByteArray body;
    int status = 200;
    QByteArray range;
    bool split = false;
    int chunks = 0;
};

class FakeReply : public QNetworkReply
{
public:
    FakeReply(const QNetworkRequest& req, Response response, QObject* parent)
        : QNetworkReply(parent), m_response(std::move(response))
    {
        setRequest(req);
        setUrl(req.url());
        setAttribute(QNetworkRequest::HttpStatusCodeAttribute, m_response.status);
        if (!m_response.range.isEmpty())
            setRawHeader("Content-Range", m_response.range);
        open(QIODevice::ReadOnly | QIODevice::Unbuffered);
        QTimer::singleShot(0, this, [this]() {
            if (m_aborted)
                return;
            emit metaDataChanged();
            if (m_response.chunks > 0) {
                deliverChunk(0);
                return;
            }
            const int first = m_response.split ? m_response.body.size() / 2 : m_response.body.size();
            m_available = m_response.body.left(first);
            emit readyRead();
            QTimer::singleShot(20, this, [this, first]() {
                if (m_aborted)
                    return;
                m_available += m_response.body.mid(first);
                emit readyRead();
                setFinished(true);
                emit finished();
            });
        });
    }
    void abort() override
    {
        m_aborted = true;
        setError(OperationCanceledError, QStringLiteral("cancelled"));
        setFinished(true);
        emit finished();
    }
    qint64 bytesAvailable() const override { return m_available.size() + QNetworkReply::bytesAvailable(); }
    bool isSequential() const override { return true; }
protected:
    qint64 readData(char* data, qint64 size) override
    {
        const auto count = qMin<qint64>(size, m_available.size());
        if (count == 0)
            return isFinished() ? -1 : 0;
        memcpy(data, m_available.constData(), count);
        m_available.remove(0, count);
        return count;
    }
private:
    // One read per chunk, each on its own turn of the event loop, like a fast transfer.
    void deliverChunk(int index)
    {
        if (m_aborted)
            return;
        const qsizetype size = m_response.body.size() / m_response.chunks;
        const bool last = index == m_response.chunks - 1;
        m_available += last ? m_response.body.mid(index * size) : m_response.body.mid(index * size, size);
        emit readyRead();
        if (last) {
            setFinished(true);
            emit finished();
            return;
        }
        QTimer::singleShot(0, this, [this, index]() { deliverChunk(index + 1); });
    }

    Response m_response;
    QByteArray m_available;
    bool m_aborted = false;
};

class FakeNetwork : public QNetworkAccessManager
{
public:
    std::function<Response(const QNetworkRequest&, const QByteArray&)> handler;
    QList<QNetworkRequest> requests;
protected:
    QNetworkReply* createRequest(Operation, const QNetworkRequest& req, QIODevice* body) override
    {
        requests.append(req);
        return new FakeReply(req, handler(req, body ? body->readAll() : QByteArray()), this);
    }
};
