#pragma once
#include <QTimer>

#include "source_plugin_model.h"
#include "storage_library.h"
#include "storage_library_model.h"
#include "bookmark_entry.h"

#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QVariantList>
#include <QVector>

namespace arachnel::core {

class ProtonManager;

class SettingsStore : public QObject
{
    Q_OBJECT

    Q_PROPERTY(QString libraryRoot READ libraryRoot WRITE setLibraryRoot NOTIFY libraryRootChanged)
    Q_PROPERTY(QString downloadsRoot READ downloadsRoot WRITE setDownloadsRoot NOTIFY downloadsRootChanged)
    Q_PROPERTY(StorageLibraryModel* storageLibraries READ storageLibraries CONSTANT)
    Q_PROPERTY(int maxConcurrentDownloads READ maxConcurrentDownloads WRITE setMaxConcurrentDownloads
                   NOTIFY maxConcurrentDownloadsChanged)
    Q_PROPERTY(bool autoCheckUpdates READ autoCheckUpdates WRITE setAutoCheckUpdates NOTIFY
                   autoCheckUpdatesChanged)
    Q_PROPERTY(bool autoInstallUpdates READ autoInstallUpdates WRITE setAutoInstallUpdates NOTIFY
                   autoInstallUpdatesChanged)
    Q_PROPERTY(bool autoCheckAppUpdates READ autoCheckAppUpdates WRITE setAutoCheckAppUpdates NOTIFY
                   autoCheckAppUpdatesChanged)
    /** Hide games Steam marks "Adult Only Sexual Content" / "Frequent Nudity or Sexual Content". */
    Q_PROPERTY(bool hideAdultGames READ hideAdultGames WRITE setHideAdultGames NOTIFY
                   hideAdultGamesChanged)
    Q_PROPERTY(bool includeAppPreReleases READ includeAppPreReleases WRITE setIncludeAppPreReleases
                   NOTIFY includeAppPreReleasesChanged)
    Q_PROPERTY(QString uiLanguage READ uiLanguage WRITE setUiLanguage NOTIFY uiLanguageChanged)
    Q_PROPERTY(bool onboardingCompleted READ onboardingCompleted WRITE setOnboardingCompleted NOTIFY
                   onboardingCompletedChanged)
    Q_PROPERTY(QString globalLaunchArgs READ globalLaunchArgs WRITE setGlobalLaunchArgs NOTIFY
                   globalLaunchArgsChanged)
    Q_PROPERTY(QString defaultProtonId READ defaultProtonId WRITE setDefaultProtonId NOTIFY
                   defaultProtonIdChanged)
    Q_PROPERTY(bool artituxEnabled READ artituxEnabled WRITE setArtituxEnabled NOTIFY
                   artituxEnabledChanged)
    Q_PROPERTY(QStringList protonPriority READ protonPriority WRITE setProtonPriority NOTIFY
                   protonPriorityChanged)
    Q_PROPERTY(QStringList bookmarkedEntryIds READ bookmarkedEntryIds NOTIFY bookmarkedEntryIdsChanged)
    Q_PROPERTY(QVariantList bookmarks READ bookmarks NOTIFY bookmarkedEntryIdsChanged)
    Q_PROPERTY(bool achievementNotifications READ achievementNotifications WRITE setAchievementNotifications NOTIFY achievementNotificationsChanged)
    Q_PROPERTY(bool torboxEnabled READ torboxEnabled WRITE setTorboxEnabled NOTIFY debridChanged)
    Q_PROPERTY(QString torboxApiKey READ torboxApiKey WRITE setTorboxApiKey NOTIFY debridChanged)
    Q_PROPERTY(QString torboxStatus READ torboxStatus NOTIFY debridStatusChanged)
    Q_PROPERTY(bool torboxChecking READ torboxChecking NOTIFY debridStatusChanged)

public:
    explicit SettingsStore(QObject* parent = nullptr);
    bool achievementNotifications() const { return m_achievementNotifications; }
    void setAchievementNotifications(bool enabled);
    bool torboxEnabled() const { return m_torboxEnabled; }
    QString torboxApiKey() const { return m_torboxApiKey; }
    QString torboxStatus() const { return m_torboxStatus; }
    bool torboxChecking() const { return m_torboxChecking; }
    void setTorboxEnabled(bool enabled);
    void setTorboxApiKey(const QString& key);
    Q_INVOKABLE void checkTorboxConnection();

    QString libraryRoot() const { return m_libraryRoot; }
    QString downloadsRoot() const { return m_downloadsRoot; }
    int maxConcurrentDownloads() const { return m_maxConcurrentDownloads; }
    bool autoCheckUpdates() const { return m_autoCheckUpdates; }
    bool autoInstallUpdates() const { return m_autoInstallUpdates; }
    bool autoCheckAppUpdates() const { return m_autoCheckAppUpdates; }
    bool hideAdultGames() const { return m_hideAdultGames; }
    bool includeAppPreReleases() const { return m_includeAppPreReleases; }
    QString uiLanguage() const { return m_uiLanguage; }
    bool onboardingCompleted() const { return m_onboardingCompleted; }
    QString globalLaunchArgs() const { return m_globalLaunchArgs; }
    QString defaultProtonId() const { return m_defaultProtonId; }
    bool artituxEnabled() const { return m_artituxEnabled; }
    QStringList protonPriority() const { return m_protonPriority; }
    QStringList bookmarkedEntryIds() const;
    QVariantList bookmarks() const;
    QString legacyProtonPath() const { return m_legacyProtonPath; }
    StorageLibraryModel* storageLibraries() { return &m_storageLibraries; }
    const StorageLibraryModel* storageLibraries() const { return &m_storageLibraries; }

    QVector<SourcePluginInfo> sources() const { return m_sources; }
    void setSources(QVector<SourcePluginInfo> sources);
    void persistSources(QVector<SourcePluginInfo> sources);
    QString catalogUrlForSource(const QString& sourceId) const;

    QHash<QString, bool> pluginEnabledStates() const { return m_pluginEnabledStates; }
    void setPluginEnabledStates(QHash<QString, bool> states);
    bool pluginEnabled(const QString& id, bool defaultValue = true) const;

    QString resolvedLibraryRoot() const;
    QString resolvedDownloadsRoot() const;
    QString resolvedLibraryRoot(const QString& libraryId) const;
    QString resolvedDownloadsRoot(const QString& libraryId) const;
    QString defaultLibraryId() const;
    QString gameDirFor(const QString& libraryId, const QString& gameId) const;

    void syncLegacyRootsFromLibrary(const StorageLibrary& library);

    void setLibraryRoot(const QString& path);
    void setDownloadsRoot(const QString& path);
    void setMaxConcurrentDownloads(int count);
    void setAutoCheckUpdates(bool enabled);
    void setAutoInstallUpdates(bool enabled);
    void setAutoCheckAppUpdates(bool enabled);
    void setHideAdultGames(bool enabled);
    void setIncludeAppPreReleases(bool enabled);
    void setUiLanguage(const QString& languageCode);
    void setOnboardingCompleted(bool completed);
    void setGlobalLaunchArgs(const QString& args);
    void setDefaultProtonId(const QString& id);
    void setArtituxEnabled(bool enabled);
    void setProtonPriority(const QStringList& ids);
    void promoteProtonInPriority(const QString& id);
    void setBookmarkedEntryIds(const QStringList& ids);
    Q_INVOKABLE bool isBookmarked(const QString& entryId) const;
    Q_INVOKABLE void toggleBookmark(const QString& entryId, const QString& title = {},
                                    const QString& coverUrl = {}, const QString& sourceName = {});
    Q_INVOKABLE void upsertBookmarkSnapshot(const QString& entryId, const QString& title,
                                            const QString& coverUrl, const QString& sourceName);
    void clearLegacyProtonPath();

    QString resolvedProtonId(const QString& gameProtonId, class ProtonManager& manager) const;

    /// Last Arachnel version that completed official-plugin auto-update.
    QString lastLaunchedAppVersion() const { return m_lastLaunchedAppVersion; }
    void setLastLaunchedAppVersion(const QString& version);

    void load();
    void save();

signals:
    void saveFailed(const QString& error);
    void achievementNotificationsChanged();
    void debridChanged();
    void debridStatusChanged();
    void libraryRootChanged();
    void downloadsRootChanged();
    void sourcesChanged();
    void maxConcurrentDownloadsChanged();
    void autoCheckUpdatesChanged();
    void autoInstallUpdatesChanged();
    void autoCheckAppUpdatesChanged();
    void hideAdultGamesChanged();
    void includeAppPreReleasesChanged();
    void uiLanguageChanged();
    void onboardingCompletedChanged();
    void globalLaunchArgsChanged();
    void defaultProtonIdChanged();
    void artituxEnabledChanged();
    void protonPriorityChanged();
    void bookmarkedEntryIdsChanged();
    void pluginStatesChanged();

private:
    QTimer m_saveRetry;
    bool m_saveFailed = false;
    void ensureDefaultStorageLibraries();
    void loadTorboxKey();
    // Parts of load(), each reading its own keys from settings.json.
    void loadPreferences(const QJsonObject& obj);
    void loadBookmarks(const QJsonObject& obj);
    void loadStorageLibraries(const QJsonObject& obj);
    bool loadSources(const QJsonObject& obj); // true when the legacy FreeTP URL was migrated
    void emitLoaded(bool withBookmarks);
    bool saveTorboxKey(const QString& key);

    bool m_achievementNotifications = true;
    bool m_torboxEnabled = false;
    QString m_torboxApiKey;
    QString m_torboxStatus;
    bool m_torboxChecking = false;

    QString m_libraryRoot;
    QString m_downloadsRoot;
    int m_maxConcurrentDownloads = 2;
    bool m_autoCheckUpdates = true;
    bool m_autoInstallUpdates = false;
    bool m_autoCheckAppUpdates = true;
    bool m_hideAdultGames = true;
    bool m_includeAppPreReleases = false;
    QString m_uiLanguage = QStringLiteral("en");
    bool m_onboardingCompleted = false;
    QString m_globalLaunchArgs;
    QString m_defaultProtonId;
    bool m_artituxEnabled = false;
    QStringList m_protonPriority;
    QVector<BookmarkEntry> m_bookmarks;
    QString m_legacyProtonPath;
    QString m_lastLaunchedAppVersion;
    QVector<SourcePluginInfo> m_sources;
    QHash<QString, bool> m_pluginEnabledStates;
    StorageLibraryModel m_storageLibraries;
};

} // namespace arachnel::core
