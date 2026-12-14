#pragma once

#include "mod_types.h"
#include <QObject>
#include <QFutureWatcher>
#include <QTemporaryDir>
#include <QUrl>
#include <functional>
#include <memory>

namespace arachnel::mods {

struct StagedMods {
    std::shared_ptr<QTemporaryDir> directory;
    QList<ModInput> inputs;
    QVariantList preview;
    QByteArray fingerprint;
    bool enableAll = false;
};

struct ModTask {
    ModResult result;
    QVariantList items;
    StagedMods stage;
};

// Owned by the UI thread. All I/O jobs receive immutable context snapshots.
class ModManager : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString gameId READ gameId NOTIFY changed)
    Q_PROPERTY(QString appId READ appId NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(bool failed MEMBER m_failed NOTIFY changed)
    Q_PROPERTY(QString message MEMBER m_message NOTIFY changed)
    Q_PROPERTY(QVariantList installed MEMBER m_installed NOTIFY changed)
    Q_PROPERTY(QVariantList results MEMBER m_results NOTIFY changed)
    Q_PROPERTY(QVariantList targets MEMBER m_targets NOTIFY changed)
    Q_PROPERTY(QStringList profiles MEMBER m_profiles NOTIFY changed)
    Q_PROPERTY(QVariantList preview READ preview NOTIFY changed)

public:
    static ModManager& instance();
    QString gameId() const { return m_ctx.gameId; }
    QString appId() const { return m_ctx.appId; }
    QVariantList preview() const { return m_stage.preview; }
    bool busy() const { return m_busy; }
    bool modifying(const QString& id) const { return m_writing && gameId() == id; }
    void finishWrites();
    Q_INVOKABLE bool selectGame(const QString& id);
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void search(const QString& provider, const QString& query, const QVariantMap& options);
    Q_INVOKABLE void fetch(int index, const QString& targetKey);
    Q_INVOKABLE void importLocal(const QUrl& file, const QString& targetKey, const QString& name = {});
    Q_INVOKABLE void importPack(const QUrl& file);
    Q_INVOKABLE void discard();
    Q_INVOKABLE void confirm();
    Q_INVOKABLE void setEnabled(const QString& id, bool enabled);
    Q_INVOKABLE void remove(const QString& id);
    Q_INVOKABLE void saveProfile(const QString& name);
    Q_INVOKABLE void activateProfile(const QString& name);
    Q_INVOKABLE void deleteProfile(const QString& name);
    Q_INVOKABLE void exportPack(const QUrl& file, bool includeConfig);
    Q_INVOKABLE void clearSearch();

signals:
    void changed();

private:
    ModManager();
    enum class Job { Search, Preview, Write };
    void run(Job job, std::function<ModTask()> work, const QString& success = {});
    void update(std::function<ModResult()> work, const QString& success);
    void reload();
    bool ready(bool writing);
    bool fail(const QString& message);
    ModContext m_ctx;
    StagedMods m_stage;
    QFutureWatcher<ModTask> m_watcher;
    Job m_job = Job::Search;
    bool m_busy = false, m_failed = false, m_writing = false;
    QString m_message, m_success;
    QVariantList m_results, m_installed, m_targets;
    QStringList m_profiles;
    QVariantMap m_options;
};

ModTask stageLocal(const ModContext& ctx, const QString& path, const QString& target,
                   const QString& name, bool pack);
ModTask stageDownload(const ModContext& ctx, const QVariantMap& item, const QVariantMap& options,
                      const QString& target);
ModResult installReviewed(const ModContext& ctx, const StagedMods& stage);

} // namespace arachnel::mods
