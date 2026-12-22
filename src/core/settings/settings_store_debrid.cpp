#include "settings_store.h"
#include "private_file.h"

#include <QCoreApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QStandardPaths>

namespace arachnel::core {
namespace {
QString keyPath()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/torbox.key");
}
}

void SettingsStore::loadTorboxKey()
{
    const auto bytes = readPrivateFile(keyPath());
    if (bytes.isNull())
        return;
    m_torboxApiKey = QString::fromUtf8(bytes).trimmed();
    emit debridChanged();
}

bool SettingsStore::saveTorboxKey(const QString& key)
{
    return writePrivateFile(keyPath(), key.toUtf8());
}

void SettingsStore::setTorboxEnabled(bool enabled)
{
    if (m_torboxEnabled == enabled)
        return;
    m_torboxEnabled = enabled;
    save();
    emit debridChanged();
}

void SettingsStore::setTorboxApiKey(const QString& key)
{
    const QString next = key.trimmed();
    if (next == m_torboxApiKey)
        return;
    if (!saveTorboxKey(next)) {
        m_torboxStatus = QCoreApplication::translate("Core", "Could not save the TorBox API key");
        emit debridStatusChanged();
        return;
    }
    m_torboxApiKey = next;
    m_torboxStatus.clear();
    emit debridChanged();
    emit debridStatusChanged();
}

void SettingsStore::checkTorboxConnection()
{
    if (m_torboxChecking)
        return;
    if (m_torboxApiKey.isEmpty()) {
        m_torboxStatus = QCoreApplication::translate("Core", "Enter your TorBox API key first");
        emit debridStatusChanged();
        return;
    }
    m_torboxChecking = true;
    m_torboxStatus.clear();
    emit debridStatusChanged();
    auto* network = new QNetworkAccessManager(this);
    QNetworkRequest req(QUrl(QStringLiteral("https://api.torbox.app/v1/api/user/me")));
    req.setRawHeader("Authorization", "Bearer " + m_torboxApiKey.toUtf8());
    req.setTransferTimeout(30000);
    const QString key = m_torboxApiKey;
    auto* reply = network->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, network, reply, key]() {
        const auto obj = QJsonDocument::fromJson(reply->readAll()).object();
        m_torboxChecking = false;
        if (key == m_torboxApiKey) {
            m_torboxStatus = reply->error() == QNetworkReply::NoError && obj.value(QStringLiteral("success")).toBool()
                ? QCoreApplication::translate("Core", "Connected to TorBox")
                : QCoreApplication::translate("Core", "Could not connect to TorBox. Check your API key and subscription.");
        }
        network->deleteLater();
        emit debridStatusChanged();
    });
}

} // namespace arachnel::core
