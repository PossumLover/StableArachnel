#pragma once

#include "library_model.h"

#include <QHash>
#include <QJsonArray>
#include <QObject>
#include <QTimer>
#include <QVector>

namespace arachnel::core {

class LibraryStore : public QObject
{
    Q_OBJECT

public:
    explicit LibraryStore(QObject* parent = nullptr);
    explicit LibraryStore(const QString& filePath, QObject* parent = nullptr);
    ~LibraryStore() override;

    QVector<LibraryGame> games() const { return m_games; }
    void setGames(QVector<LibraryGame> games);

    const LibraryGame* gameById(const QString& id) const;
    void upsertGame(LibraryGame game);
    void removeGame(const QString& id);
    UcEosConfig eosConfig(const LibraryGame& game) const;
    void setEosConfig(LibraryGame game, const UcEosConfig& config);
    UcPhotonConfig photonConfig(const LibraryGame& game) const;
    void setPhotonConfig(LibraryGame game, const UcPhotonConfig& config);
    void recordPlaytime(const QString& id, qint64 deltaMs, qint64 sessionMs, bool ended);

    void setPlayStatus(const QString& id, const QString& status);
    void load();
    /** Marks the library dirty; the file is written shortly after (coalesces bursts of changes). */
    void save();
    /** Write now if there are unsaved changes (also runs on quit and from the destructor). */
    void flush();
    /** After application data deletion, suppress queued, shutdown and destructor saves. */
    void stopForDataClear();

signals:
    void saveFailed(const QString& error);
    void gamesChanged();

private:
    friend class LibraryRecovery;
    void applyLibrary(const QJsonArray& array);
    bool writeLibrary(const QJsonArray& array, QString& error);
    void storeEosSecret(LibraryGame& game);
    bool saveEosSecrets(const QJsonObject& secrets, QString& error);
    // Keep credentials out of game records shared with models and source plugins.
    QHash<QString, QString> m_eosSecrets;
    QHash<QString, QString> m_eosVersions;
    bool m_secretsReadable = true;
    bool m_secretsDirty = false;
    bool m_blocked = false;
    bool m_cleared = false;
    const QString m_filePath;
    QVector<LibraryGame> m_games;
    QTimer m_saveTimer;
    bool m_dirty = false;
    bool m_saveFailed = false;
};

} // namespace arachnel::core
