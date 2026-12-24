#include "settings_store.h"

#include "proton_manager.h"
#include "storage_library.h"
#include "../util/atomic_json.h"

#include <QDir>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <QCoreApplication>

#include <algorithm>

namespace arachnel::core {

#include "settings_store_helpers.h"

void SettingsStore::load()
{
    loadTorboxKey();
    QFile file(settingsFilePath());
    if (!file.open(QIODevice::ReadOnly)) {
        m_sources.clear();
        m_onboardingCompleted = false;
        emitLoaded(false);
        return;
    }
    // Closed before anything below saves: Windows cannot replace a file that is still open.
    const QJsonObject obj = QJsonDocument::fromJson(file.readAll()).object();
    file.close();

    loadPreferences(obj);
    loadBookmarks(obj);
    loadStorageLibraries(obj);
    const bool migrated = loadSources(obj);
    m_pluginEnabledStates.clear();
    const QJsonObject pluginStates = obj.value(QStringLiteral("pluginStates")).toObject();
    for (auto it = pluginStates.constBegin(); it != pluginStates.constEnd(); ++it) {
        if (it.value().isObject())
            m_pluginEnabledStates.insert(it.key(), it.value().toObject().value(QStringLiteral("enabled")).toBool(true));
        else
            m_pluginEnabledStates.insert(it.key(), it.value().toBool(true));
    }

    if (migrated)
        save();
    emitLoaded(true);
}

void SettingsStore::loadPreferences(const QJsonObject& obj)
{
    m_achievementNotifications = obj.value(QStringLiteral("achievementNotifications")).toBool(true);
    emit achievementNotificationsChanged();
    m_torboxEnabled = obj.value(QStringLiteral("torboxEnabled")).toBool(false);
    emit debridChanged();
    if (obj.contains(QStringLiteral("maxConcurrentDownloads")))
        m_maxConcurrentDownloads = qBound(1, obj.value(QStringLiteral("maxConcurrentDownloads")).toInt(2), 8);
    m_autoCheckUpdates = obj.value(QStringLiteral("autoCheckUpdates")).toBool(true);
    m_autoInstallUpdates = obj.value(QStringLiteral("autoInstallUpdates")).toBool(false);
    m_autoCheckAppUpdates = obj.value(QStringLiteral("autoCheckAppUpdates")).toBool(true);
    m_hideAdultGames = obj.value(QStringLiteral("hideAdultGames")).toBool(true);
    m_includeAppPreReleases = obj.value(QStringLiteral("includeAppPreReleases")).toBool(false);
    m_uiLanguage = obj.value(QStringLiteral("uiLanguage")).toString(QStringLiteral("en")).toLower();
    // Existing installs without the key skip the wizard; only true first launch shows it.
    m_onboardingCompleted = obj.contains(QStringLiteral("onboardingCompleted"))
                                ? obj.value(QStringLiteral("onboardingCompleted")).toBool(false)
                                : true;
    m_globalLaunchArgs = obj.value(QStringLiteral("globalLaunchArgs")).toString();
    m_defaultProtonId = obj.value(QStringLiteral("defaultProtonId")).toString();
    m_artituxEnabled = obj.value(QStringLiteral("artituxEnabled")).toBool(false);
    m_legacyProtonPath = obj.value(QStringLiteral("protonPath")).toString();
    m_lastLaunchedAppVersion = obj.value(QStringLiteral("lastLaunchedAppVersion")).toString();
    m_protonPriority.clear();
    const QJsonArray priority = obj.value(QStringLiteral("protonPriority")).toArray();
    for (const QJsonValue& value : priority) {
        const QString id = value.toString().trimmed();
        if (!id.isEmpty() && !m_protonPriority.contains(id))
            m_protonPriority.append(id);
    }
}

void SettingsStore::loadBookmarks(const QJsonObject& obj)
{
    m_bookmarks.clear();
    const QJsonArray bookmarks = obj.contains(QStringLiteral("bookmarks"))
                                     ? obj.value(QStringLiteral("bookmarks")).toArray()
                                     : obj.value(QStringLiteral("bookmarkedEntryIds")).toArray();
    for (const QJsonValue& value : bookmarks) {
        BookmarkEntry entry;
        if (value.isObject()) {
            const QJsonObject row = value.toObject();
            entry.id = row.value(QStringLiteral("id")).toString().trimmed();
            entry.title = row.value(QStringLiteral("title")).toString().trimmed();
            entry.coverUrl = row.value(QStringLiteral("coverUrl")).toString().trimmed();
            entry.sourceName = row.value(QStringLiteral("sourceName")).toString().trimmed();
        } else {
            entry.id = value.toString().trimmed();
        }
        const bool seen = std::any_of(m_bookmarks.cbegin(), m_bookmarks.cend(),
                                      [&](const BookmarkEntry& prev) { return prev.id == entry.id; });
        if (!entry.id.isEmpty() && !seen)
            m_bookmarks.append(entry);
    }
}

void SettingsStore::loadStorageLibraries(const QJsonObject& obj)
{
    if (!obj.contains(QStringLiteral("storageLibraries"))) {
        if (obj.contains(QStringLiteral("libraryRoot")))
            m_libraryRoot = normalizedStoragePath(
                obj.value(QStringLiteral("libraryRoot")).toString(m_libraryRoot));
        if (obj.contains(QStringLiteral("downloadsRoot")))
            m_downloadsRoot = normalizedStoragePath(
                obj.value(QStringLiteral("downloadsRoot")).toString(m_downloadsRoot));
        ensureDefaultStorageLibraries();
        return;
    }
    QVector<StorageLibrary> libraries;
    const QJsonArray storage = obj.value(QStringLiteral("storageLibraries")).toArray();
    libraries.reserve(storage.size());
    for (const QJsonValue& value : storage) {
        const QJsonObject libObj = value.toObject();
        StorageLibrary library;
        library.id = libObj.value(QStringLiteral("id")).toString();
        library.label = libObj.value(QStringLiteral("label")).toString();
        library.path = normalizedStoragePath(libObj.value(QStringLiteral("path")).toString());
        library.isDefault = libObj.value(QStringLiteral("isDefault")).toBool(false);
        if (!library.id.isEmpty() && !library.path.isEmpty())
            libraries.append(std::move(library));
    }
    if (!libraries.isEmpty())
        m_storageLibraries.setLibraries(libraries);
    else
        ensureDefaultStorageLibraries();
}

bool SettingsStore::loadSources(const QJsonObject& obj)
{
    QVector<SourcePluginInfo> loaded;
    const QJsonArray sources = obj.value(QStringLiteral("sources")).toArray();
    for (const QJsonValue& value : sources) {
        SourcePluginInfo info = sourceFromJson(value.toObject());
        if (!info.id.isEmpty() && !info.name.isEmpty())
            loaded.append(std::move(info));
    }

    // Legacy: only promote old FreeTP URL field if the user actually had one configured.
    const QString legacyUrl = obj.value(QStringLiteral("freetpCatalogUrl")).toString().trimmed();
    const bool migrated = loaded.isEmpty() && !legacyUrl.isEmpty();
    if (migrated) {
        SourcePluginInfo freetp;
        freetp.id = QStringLiteral("freetp");
        freetp.name = QStringLiteral("FreeTP");
        freetp.description =
            QCoreApplication::translate("Core", "FreeTP torrent catalog - magnet links and add-ons");
        freetp.catalogUrl = legacyUrl;
        freetp.iconName = QStringLiteral("storefront");
        freetp.enabled = true;
        freetp.capabilities = {QStringLiteral("search"), QStringLiteral("install"),
                               QStringLiteral("update")};
        loaded.append(std::move(freetp));
    }
    m_sources = std::move(loaded);
    return migrated;
}

void SettingsStore::emitLoaded(bool withBookmarks)
{
    emit libraryRootChanged();
    emit downloadsRootChanged();
    emit maxConcurrentDownloadsChanged();
    emit autoCheckUpdatesChanged();
    emit autoInstallUpdatesChanged();
    emit autoCheckAppUpdatesChanged();
    emit hideAdultGamesChanged();
    emit includeAppPreReleasesChanged();
    emit uiLanguageChanged();
    emit onboardingCompletedChanged();
    emit globalLaunchArgsChanged();
    emit defaultProtonIdChanged();
    emit artituxEnabledChanged();
    emit protonPriorityChanged();
    if (withBookmarks)
        emit bookmarkedEntryIdsChanged();
    emit sourcesChanged();
}

void SettingsStore::save()
{
    QJsonObject obj;
    obj.insert(QStringLiteral("achievementNotifications"), m_achievementNotifications);
    obj.insert(QStringLiteral("torboxEnabled"), m_torboxEnabled);
    obj.insert(QStringLiteral("libraryRoot"), m_libraryRoot);
    obj.insert(QStringLiteral("downloadsRoot"), m_downloadsRoot);
    obj.insert(QStringLiteral("maxConcurrentDownloads"), m_maxConcurrentDownloads);
    obj.insert(QStringLiteral("autoCheckUpdates"), m_autoCheckUpdates);
    obj.insert(QStringLiteral("autoInstallUpdates"), m_autoInstallUpdates);
    obj.insert(QStringLiteral("autoCheckAppUpdates"), m_autoCheckAppUpdates);
    obj.insert(QStringLiteral("hideAdultGames"), m_hideAdultGames);
    obj.insert(QStringLiteral("includeAppPreReleases"), m_includeAppPreReleases);
    obj.insert(QStringLiteral("uiLanguage"), m_uiLanguage);
    obj.insert(QStringLiteral("onboardingCompleted"), m_onboardingCompleted);
    obj.insert(QStringLiteral("globalLaunchArgs"), m_globalLaunchArgs);
    obj.insert(QStringLiteral("defaultProtonId"), m_defaultProtonId);
    obj.insert(QStringLiteral("artituxEnabled"), m_artituxEnabled);
    obj.insert(QStringLiteral("lastLaunchedAppVersion"), m_lastLaunchedAppVersion);
    QJsonArray priority;
    for (const QString& id : m_protonPriority)
        priority.append(id);
    obj.insert(QStringLiteral("protonPriority"), priority);
    QJsonArray bookmarks;
    for (const auto& entry : m_bookmarks) {
        QJsonObject row;
        row.insert(QStringLiteral("id"), entry.id);
        if (!entry.title.isEmpty())
            row.insert(QStringLiteral("title"), entry.title);
        if (!entry.coverUrl.isEmpty())
            row.insert(QStringLiteral("coverUrl"), entry.coverUrl);
        if (!entry.sourceName.isEmpty())
            row.insert(QStringLiteral("sourceName"), entry.sourceName);
        bookmarks.append(row);
    }
    obj.insert(QStringLiteral("bookmarks"), bookmarks);

    QJsonArray storageLibraries;
    for (const auto& library : m_storageLibraries.libraries()) {
        QJsonObject libObj;
        libObj.insert(QStringLiteral("id"), library.id);
        libObj.insert(QStringLiteral("label"), library.label);
        libObj.insert(QStringLiteral("path"), library.path);
        libObj.insert(QStringLiteral("isDefault"), library.isDefault);
        storageLibraries.append(libObj);
    }
    obj.insert(QStringLiteral("storageLibraries"), storageLibraries);

    QJsonArray sources;
    for (const auto& source : m_sources)
        sources.append(sourceToJson(source));
    obj.insert(QStringLiteral("sources"), sources);

    QJsonObject pluginStates;
    for (auto it = m_pluginEnabledStates.constBegin(); it != m_pluginEnabledStates.constEnd(); ++it) {
        QJsonObject state;
        state.insert(QStringLiteral("enabled"), it.value());
        pluginStates.insert(it.key(), state);
    }
    obj.insert(QStringLiteral("pluginStates"), pluginStates);

    QString error;
    if (saveJsonAtomically(settingsFilePath(), QJsonDocument(obj), &error)) {
        m_saveRetry.stop();
        m_saveFailed = false;
    } else {
        if (!m_saveRetry.isActive()) m_saveRetry.start(5000);
        if (!std::exchange(m_saveFailed, true)) emit saveFailed(error);
    }
}

} // namespace arachnel::core
