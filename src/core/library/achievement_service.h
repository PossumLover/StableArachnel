#pragma once

#include "achievement_files.h"
#include <QObject>
#include <QJsonArray>
#include <QVariantMap>

class QNetworkAccessManager;

namespace arachnel::core {

class AchievementService : public QObject {
    Q_OBJECT
public:
    explicit AchievementService(QObject* parent = nullptr, QNetworkAccessManager* network = nullptr,
                                const QString& cacheDirectory = {});
    void refresh(const QString& gameId, const QString& appId, const QString& language,
                 const AchievementLocations& locations, bool force = false, bool notifyUnlocks = false);
    QVariantMap info(const QString& gameId) const;
signals:
    void unlocked(const QString& gameId, const QString& name, const QString& title);
    void changed(const QString& gameId);
private:
    struct State {
        QString appId;
        QString language;
        QJsonArray metadata;
        QHash<QString, qint64> unlocks;
        qint64 fetchedAt = 0;
        qint64 retryAt = 0;
        quint64 generation = 0;
        bool loading = false;
        QStringList checkedPaths;
        bool scanned = false;
        bool localFileFound = false;
        bool refreshFailed = false;
    };
    QString cachePath(const QString& gameId) const;
    void save(const QString& gameId);
    void load(const QString& gameId);
    // Reads the game's local save files into its unlocks; returns newly seen unlocks to announce.
    QStringList scanLocalUnlocks(const QString& gameId, const AchievementLocations& locations, bool notifyUnlocks);
    static QString displayName(const State& state, const QString& name);
    static bool metadataIsFresh(const State& state, const QString& lang);
    void fetchMetadata(const QString& gameId, const QString& lang);
    QNetworkAccessManager* m_network;
    QString m_cacheDirectory;
    QHash<QString, State> m_states;
    quint64 m_generation = 0;
};

} // namespace arachnel::core
