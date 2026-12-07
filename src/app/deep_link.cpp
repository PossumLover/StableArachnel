#include "deep_link.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QIODevice>
#include <QLocalServer>
#include <QLocalSocket>
#include <QSaveFile>
#include <QStandardPaths>
#include <QThread>
#include <QUrl>
#include <QWindow>

#include <algorithm>

#if defined(Q_OS_WIN)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <QSettings>
#endif

namespace arachnel {
namespace {

QString localServerName()
{
    // ARACHNEL_INSTANCE lets a sandboxed dev/test copy (scripts, screenshots) run
    // beside the user's real instance instead of silently handing off to it.
    const QString suffix = qEnvironmentVariable("ARACHNEL_INSTANCE").trimmed();
    if (!suffix.isEmpty())
        return QStringLiteral("Arachnel-Arachnel-single-instance-") + suffix;
    return QStringLiteral("Arachnel-Arachnel-single-instance");
}

#if defined(Q_OS_LINUX)
void migrateLegacyDesktopEntry(const QString& applicationsDir)
{
    QFile file(applicationsDir + QStringLiteral("/arachnel.desktop"));
    if (!file.open(QIODevice::ReadOnly) || file.size() > 64 * 1024)
        return;
    const auto original = file.readAll();
    file.close();
    auto lines = original.split('\n');
    bool inEntry = false;
    bool legacyName = false;
    int iconLine = -1;
    for (qsizetype i = 0; i < lines.size(); ++i) {
        const QByteArray line = lines[i].trimmed();
        if (line.startsWith('['))
            inEntry = line == "[Desktop Entry]";
        if (!inEntry)
            continue;
        if (line == "Name=Arachnel") {
            lines[i] = "Name=Sprout";
            legacyName = true;
        } else if (line == "Icon=arachnel") {
            iconLine = i;
        } else if (line == "StartupWMClass=arachnel_app") {
            lines[i] = "StartupWMClass=SproutLauncher";
        }
    }
    if (!legacyName)
        return;
    if (iconLine >= 0) {
        const QString iconDir = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
            + QStringLiteral("/icons/hicolor/256x256/apps");
        const QString icon = iconDir + QStringLiteral("/sproutlauncher.png");
        if (QFileInfo::exists(icon) || (QDir().mkpath(iconDir) && QFile::copy(QStringLiteral(":/icons/256.png"), icon)))
            lines[iconLine] = "Icon=sproutlauncher";
        else
            return; // Keep the original entry intact and retry next launch.
    }
    QSaveFile updated(file.fileName());
    const auto body = lines.join('\n');
    if (updated.open(QIODevice::WriteOnly) && updated.write(body) == body.size())
        updated.commit();
}
#endif

#if defined(Q_OS_WIN)
void forceActivateHwnd(HWND hwnd)
{
    if (!hwnd || !IsWindow(hwnd))
        return;

    if (IsIconic(hwnd))
        ShowWindow(hwnd, SW_RESTORE);
    else
        ShowWindow(hwnd, SW_SHOW);

    const HWND foreground = GetForegroundWindow();
    const DWORD thisTid = GetCurrentThreadId();
    DWORD fgTid = 0;
    if (foreground)
        fgTid = GetWindowThreadProcessId(foreground, nullptr);

    if (fgTid && fgTid != thisTid)
        AttachThreadInput(fgTid, thisTid, TRUE);

    BringWindowToTop(hwnd);
    SetForegroundWindow(hwnd);
    SetFocus(hwnd);
    SetActiveWindow(hwnd);

    if (fgTid && fgTid != thisTid)
        AttachThreadInput(fgTid, thisTid, FALSE);
}
#endif

} // namespace

void forceActivateApplicationWindows()
{
    QGuiApplication* gui = qobject_cast<QGuiApplication*>(QCoreApplication::instance());
    if (!gui)
        return;

    const QWindowList windows = gui->topLevelWindows();
    for (QWindow* window : windows) {
        if (!window)
            continue;
        // Skip transient dialogs without a title when a main window exists.
        if (window->visibility() == QWindow::Hidden)
            window->show();
        if (window->windowStates() & Qt::WindowMinimized)
            window->showNormal();
        else
            window->show();
        window->raise();
        window->requestActivate();
#if defined(Q_OS_WIN)
        forceActivateHwnd(reinterpret_cast<HWND>(window->winId()));
#endif
    }
}

void registerGameDeepLinkProtocol()
{
#if defined(Q_OS_WIN)
    QSettings classes(QStringLiteral("HKEY_CURRENT_USER\\Software\\Classes\\arachnel"),
                      QSettings::NativeFormat);
    classes.setValue(QStringLiteral("."), QStringLiteral("URL:Arachnel Protocol"));
    classes.setValue(QStringLiteral("URL Protocol"), QString());
    const QString exe = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
    classes.setValue(QStringLiteral("shell/open/command/."),
                     QStringLiteral("\"%1\" \"%2\"").arg(exe, QStringLiteral("%1")));
#else
    const QString apps =
        QStandardPaths::writableLocation(QStandardPaths::ApplicationsLocation);
    if (apps.isEmpty())
        return;
    QDir().mkpath(apps);
#if defined(Q_OS_LINUX)
    migrateLegacyDesktopEntry(apps);
#endif
    const QString desktopPath = apps + QStringLiteral("/arachnel-url-handler.desktop");
    const QString execPath = QCoreApplication::applicationFilePath();
    const QByteArray body =
        QByteArrayLiteral("[Desktop Entry]\n"
                          "Type=Application\n"
                          "Name=Sprout URL Handler\n"
                          "Exec=\"")
        + QFile::encodeName(execPath) + QByteArrayLiteral("\" %u\n"
                                                          "NoDisplay=true\n"
                                                          "MimeType=x-scheme-handler/arachnel;\n"
                                                          "StartupNotify=false\n");
    QFile file(desktopPath);
    if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        file.write(body);
        file.close();
    }
#endif
}

QString findDeepLinkArgument(const QStringList& arguments)
{
    for (const QString& arg : arguments) {
        if (arg.startsWith(QStringLiteral("arachnel:"), Qt::CaseInsensitive))
            return arg.trimmed();
    }
    return {};
}

QString parseDeepLinkGameId(const QString& rawOrUrl)
{
    const QString trimmed = rawOrUrl.trimmed();
    if (trimmed.isEmpty())
        return {};

    if (!trimmed.contains(QLatin1Char(':'))
        && !trimmed.contains(QLatin1Char('/'))) {
        return trimmed;
    }

    QUrl url(trimmed);
    if (!url.isValid())
        return {};

    // HTTPS share links: https://discover.badkiko.ru/open/game/<id>
    if (url.scheme().compare(QStringLiteral("https"), Qt::CaseInsensitive) == 0
        || url.scheme().compare(QStringLiteral("http"), Qt::CaseInsensitive) == 0) {
        const QString host = url.host().toLower();
        if (host == QStringLiteral("discover.badkiko.ru")
            || host == QStringLiteral("open.badkiko.ru")) {
            QStringList parts = url.path().split(QLatin1Char('/'), Qt::SkipEmptyParts);
            if (!parts.isEmpty() && parts.first().compare(QStringLiteral("open"), Qt::CaseInsensitive) == 0)
                parts.removeFirst();
            if (!parts.isEmpty() && parts.first().compare(QStringLiteral("game"), Qt::CaseInsensitive) == 0)
                parts.removeFirst();
            if (parts.isEmpty())
                return {};
            return QUrl::fromPercentEncoding(parts.first().toUtf8()).trimmed();
        }
        return {};
    }

    if (url.scheme().compare(QStringLiteral("arachnel"), Qt::CaseInsensitive) != 0)
        return {};

    QStringList parts;
    if (!url.host().isEmpty())
        parts.append(url.host());
    const QStringList pathParts = url.path().split(QLatin1Char('/'), Qt::SkipEmptyParts);
    parts.append(pathParts);

    if (parts.isEmpty())
        return {};

    if (parts.first().compare(QStringLiteral("game"), Qt::CaseInsensitive) == 0) {
        if (parts.size() < 2)
            return {};
        return QUrl::fromPercentEncoding(parts.at(1).toUtf8()).trimmed();
    }

    return QUrl::fromPercentEncoding(parts.first().toUtf8()).trimmed();
}

SingleInstanceGuard::SingleInstanceGuard(QObject* parent)
    : QObject(parent)
    , m_serverName(localServerName())
{
}

SingleInstanceGuard::~SingleInstanceGuard()
{
    if (m_server) {
        m_server->close();
        QLocalServer::removeServer(m_serverName);
    }
}

bool SingleInstanceGuard::tryBecomePrimary()
{
    QLocalSocket probe;
    probe.connectToServer(m_serverName);
    if (probe.waitForConnected(400)) {
        probe.disconnectFromServer();
        return false;
    }

    QLocalServer::removeServer(m_serverName);

    m_server = new QLocalServer(this);
    m_server->setSocketOptions(QLocalServer::UserAccessOption);
    if (!m_server->listen(m_serverName)) {
        delete m_server;
        m_server = nullptr;
        return false;
    }

    connect(m_server, &QLocalServer::newConnection, this, &SingleInstanceGuard::onNewConnection);
    return true;
}

bool SingleInstanceGuard::forwardToPrimary(const QString& payload)
{
    QLocalSocket socket;
    socket.connectToServer(m_serverName);
    if (!socket.waitForConnected(1500))
        return true;

#if defined(Q_OS_WIN)
    // Secondary was launched by the user (browser / shell) and briefly owns
    // foreground rights. Hand them to the primary so SetForegroundWindow works.
    AllowSetForegroundWindow(ASFW_ANY);
#endif

    // Trailing newline so an empty deep-link still wakes readyRead (raise window).
    socket.write(payload.toUtf8() + '\n');
    socket.flush();
    socket.waitForBytesWritten(1500);
    // A primary that is shutting down answers "quitting" instead of raising its window.
    // Older primaries close the connection without answering.
    bool primaryQuitting = false;
    if (socket.waitForReadyRead(1500))
        primaryQuitting = socket.readAll().trimmed() == "quitting";
    socket.disconnectFromServer();
    if (socket.state() != QLocalSocket::UnconnectedState)
        socket.waitForDisconnected(1500);
    return !primaryQuitting;
}

std::optional<QString> SingleInstanceGuard::requestFromPrimary(const QString& payload,
                                                              int timeoutMs)
{
    QLocalSocket socket;
    socket.connectToServer(m_serverName);
    if (!socket.waitForConnected(1500))
        return std::nullopt;

    socket.write(payload.toUtf8() + '\n');
    socket.flush();
    socket.waitForBytesWritten(1500);
    // The reply is one line; read until it is complete or the primary hangs up.
    QByteArray reply;
    QElapsedTimer waited;
    waited.start();
    while (!reply.contains('\n') && waited.elapsed() < timeoutMs) {
        if (socket.bytesAvailable() == 0
            && !socket.waitForReadyRead(int(std::max<qint64>(1, timeoutMs - waited.elapsed())))) {
            break;
        }
        reply += socket.readAll();
    }
    reply += socket.readAll();
    socket.disconnectFromServer();
    if (socket.state() != QLocalSocket::UnconnectedState)
        socket.waitForDisconnected(1500);
    return QString::fromUtf8(reply).trimmed();
}

bool SingleInstanceGuard::waitToBecomePrimary(int timeoutMs)
{
    QElapsedTimer waited;
    waited.start();
    while (waited.elapsed() < timeoutMs) {
        if (tryBecomePrimary())
            return true;
        QThread::msleep(250);
    }
    return false;
}

void SingleInstanceGuard::onNewConnection()
{
    if (!m_server)
        return;
    while (QLocalSocket* socket = m_server->nextPendingConnection()) {
        connect(socket, &QLocalSocket::readyRead, this, [this, socket]() { readSocket(socket); });
        connect(socket, &QLocalSocket::disconnected, this, [this, socket]() {
            if (socket->bytesAvailable() > 0)
                readSocket(socket);
            socket->deleteLater();
        });
        if (socket->bytesAvailable() > 0)
            readSocket(socket);
    }
}

void SingleInstanceGuard::readSocket(QLocalSocket* socket)
{
    if (!socket)
        return;
    const QByteArray data = socket->readAll();
    // One shot: readyRead + disconnected can both fire for the same payload.
    socket->disconnect(this);
    if (m_shuttingDown && m_shuttingDown()) {
        // Raising a window that is about to disappear helps no one: tell the new
        // launch to wait for this process to exit and start fresh instead.
        socket->write("quitting\n");
        socket->flush();
        return;
    }
    const QString payload = QString::fromUtf8(data).trimmed();
    if (m_requestHandler) {
        const QString reply = m_requestHandler(payload);
        if (!reply.isEmpty()) {
            socket->write(reply.toUtf8() + '\n');
            socket->flush();
            return;
        }
    }
    // Answer so the sender can leave at once instead of waiting out its read timeout.
    socket->write("ok\n");
    socket->flush();
    emit messageReceived(payload);
}

} // namespace arachnel
