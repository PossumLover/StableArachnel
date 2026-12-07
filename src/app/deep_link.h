#pragma once

#include <QObject>
#include <QString>
#include <QStringList>

#include <functional>
#include <optional>

class QLocalServer;
class QLocalSocket;

namespace arachnel {

/** Register arachnel:// URL protocol (Windows HKCU; Linux best-effort desktop mime). */
void registerGameDeepLinkProtocol();

/** First argv entry that looks like arachnel://… (empty if none). */
QString findDeepLinkArgument(const QStringList& arguments);

/** Parse game entry id from arachnel://game/<id>, https://…/open/game/<id>, or bare id. */
QString parseDeepLinkGameId(const QString& rawOrUrl);

/** Bring Arachnel top-level windows to the foreground (deep-link / second instance). */
void forceActivateApplicationWindows();

/**
 * Single-instance gate via QLocalServer.
 * Secondary processes forward an optional deep-link payload and exit.
 */
class SingleInstanceGuard : public QObject
{
    Q_OBJECT

public:
    explicit SingleInstanceGuard(QObject* parent = nullptr);
    ~SingleInstanceGuard() override;

    bool tryBecomePrimary();
    /**
     * Hand the payload to the primary. Returns false when the primary answered that it is
     * shutting down: the caller should wait for it to exit and start in its place.
     */
    bool forwardToPrimary(const QString& payload);
    /**
     * Send a request the primary answers (see setRequestHandler) and return its reply.
     * nullopt when no primary is listening; an empty reply when it did not answer in time.
     */
    std::optional<QString> requestFromPrimary(const QString& payload, int timeoutMs);
    /**
     * Wait (pumping nothing) until the shutting-down primary is gone, then take over.
     * Returns true once this process is the primary.
     */
    bool waitToBecomePrimary(int timeoutMs);

    /** While this returns true, the primary refuses messages and tells the sender so. */
    void setShuttingDownCheck(std::function<bool()> check) { m_shuttingDown = std::move(check); }

    /**
     * Answer some payloads instead of emitting them: a non-empty return is written back to the
     * sender as the reply and messageReceived is not emitted. Runs on the primary's thread.
     */
    void setRequestHandler(std::function<QString(const QString&)> handler)
    {
        m_requestHandler = std::move(handler);
    }

signals:
    void messageReceived(const QString& payload);

private:
    void onNewConnection();
    void readSocket(QLocalSocket* socket);

    QString m_serverName;
    QLocalServer* m_server = nullptr;
    std::function<bool()> m_shuttingDown;
    std::function<QString(const QString&)> m_requestHandler;
};

} // namespace arachnel
