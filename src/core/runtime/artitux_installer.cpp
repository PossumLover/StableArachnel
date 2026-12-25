#include "artitux_service.h"

#include "artitux_release.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>

namespace arachnel::core {

bool artitux::Source::matches(const QByteArray& data) const
{
    return data.size() == size
        && QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex() == sha256;
}

QByteArray artitux::pinnedInstaller(QByteArray script)
{
    // The upstream installer compares the library digest and size to a remote manifest.
    // Supply our release pin instead, before it publishes the library.
    const QByteArray lookup = R"sh(manifest=$(curl -fsSL "$asset_url.manifest"))sh";
    const QByteArray download = R"sh(curl -fsSL "$asset_url" -o "$tmp_lib")sh";
    if (!installer.matches(script) || script.count(lookup) != 1 || script.count(download) != 1)
        return {};
    const auto size = QByteArray::number(library.size);
    script.replace(download, "curl --max-time 120 --max-filesize " + size
                                 + R"sh( -fsSL "$asset_url" -o "$tmp_lib")sh");
    return script.replace(lookup, QByteArray("manifest='") + library.sha256 + " " + size + "'");
}

QString ArtituxService::targetVersion() const
{
    return QString::fromLatin1(artitux::version);
}

void ArtituxService::installOrUpdate()
{
#if defined(Q_OS_LINUX)
    if (beginAction(Action::Install, tr("Downloading Artitux %1 installer…").arg(targetVersion())))
        downloadNextFile();
#else
    if (!busy())
        failAction(tr("Artitux installation is only available on Linux."));
#endif
}

void ArtituxService::downloadNextFile()
{
    const bool module = m_action == Action::ModuleInstall;
    const auto index = m_sources.size();
    if (module && index == artitux::moduleFiles.size()) {
        startKmodProcess(artitux::moduleStagingScript(artitux::moduleFiles));
        return;
    }
    const auto& file = module ? artitux::moduleFiles.at(index) : artitux::installer;
    QString path = QString::fromLatin1(file.path);
    if (module) {
        path.prepend(QStringLiteral("kmod/"));
        m_statusText = tr("Downloading Artitux kernel module sources (%1/%2)…")
                           .arg(index + 1).arg(artitux::moduleFiles.size());
    }
    const QString url = QStringLiteral("https://raw.githubusercontent.com/Lumice/artitux/v%1/%2")
                            .arg(targetVersion(), path);
    QNetworkRequest request{QUrl(url)};
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("Sprout/%1").arg(QCoreApplication::applicationVersion()));
    request.setTransferTimeout(60000);
    // One deadline for the whole batch, even if a peer keeps sending a trickle.
    if (index == 0)
        m_timeout->start(120000);
    m_reply = m_network->get(request);
    m_reply->setReadBufferSize(file.size + 1);
    connect(m_reply, &QIODevice::readyRead, this, [reply = m_reply, limit = file.size] {
        if (reply->bytesAvailable() > limit)
            reply->abort();
    });
    connect(m_reply, &QNetworkReply::finished, this, [this, reply = m_reply] { onDownloaded(reply); });
    emit changed();
}

void ArtituxService::onDownloaded(QNetworkReply* reply)
{
    reply->deleteLater();
    if (reply != m_reply)
        return;
    m_reply = nullptr;
    if (m_cancelRequested) {
        m_statusText = tr("Cancelled.");
        endAction();
        return;
    }
    const auto& file = m_action == Action::Install ? artitux::installer
                                                   : artitux::moduleFiles.at(m_sources.size());
    if (m_timedOut) {
        failAction(tr("Artitux download timed out."));
        return;
    }
    if (reply->bytesAvailable() > file.size) {
        failAction(tr("%1 exceeded the pinned download size.").arg(reply->url().fileName()));
        return;
    }
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (reply->error() != QNetworkReply::NoError || status != 200) {
        failAction(tr("Could not download %1 (HTTP %2).").arg(reply->url().fileName()).arg(status),
                   reply->errorString());
        return;
    }
    const QByteArray data = reply->read(file.size + 1);
    if (m_action == Action::Install) {
        startInstaller(data);
        return;
    }
    if (!file.matches(data)) {
        failAction(tr("%1 did not match its pinned SHA-256 checksum.").arg(QString::fromLatin1(file.path)));
        return;
    }
    m_sources.append(data);
    downloadNextFile();
}

void ArtituxService::startInstaller(const QByteArray& script)
{
    const QByteArray pinned = artitux::pinnedInstaller(script);
    if (pinned.isEmpty()) {
        failAction(tr("Artitux installer failed release verification."));
        return;
    }
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("ARTITUX_VERSION"), QStringLiteral("v") + targetVersion());
    m_statusText = tr("Running the Artitux installer…");
    startProcess(QStringLiteral("/bin/bash"), {QStringLiteral("-c"), QString::fromUtf8(pinned)},
                 180000, env);
}

} // namespace arachnel::core
