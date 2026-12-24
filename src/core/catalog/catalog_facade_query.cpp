#include "core_controller_impl.h"
#include "mods/mod_manager.h"
#include "external_games.h"
#include "library_recovery.h"

#include <QRandomGenerator>
#include <QReadLocker>
#include <QSet>

namespace arachnel::core {

namespace {

QString normalizeLookupTitle(QString text)
{
    text = text.trimmed().toLower();
    QString out;
    out.reserve(text.size());
    for (const QChar ch : text) {
        if (ch.isLetterOrNumber())
            out.append(ch);
    }
    return out;
}

QString steamAppIdFromAny(QString value)
{
    value = value.trimmed();
    if (value.startsWith(QStringLiteral("steam-"), Qt::CaseInsensitive))
        value = value.mid(6);

    QString digits;
    digits.reserve(value.size());
    for (const QChar ch : value) {
        if (ch.isDigit())
            digits.append(ch);
        else if (!digits.isEmpty())
            break;
    }
    return digits;
}

QString steamLibraryHeroUrl(const QString& appId)
{
    if (appId.isEmpty())
        return {};
    return QStringLiteral("https://cdn.cloudflare.steamstatic.com/steam/apps/%1/library_hero.jpg")
        .arg(appId);
}

QString firstBannerFromMap(const QVariantMap& details)
{
    const QString trailer = details.value(QStringLiteral("trailerThumbnailUrl")).toString().trimmed();
    if (!trailer.isEmpty())
        return trailer;

    const QVariant shotsValue = details.value(QStringLiteral("screenshotUrls"));
    const QStringList shots = shotsValue.toStringList();
    if (!shots.isEmpty() && !shots.first().trimmed().isEmpty())
        return shots.first().trimmed();

    const QString cover = details.value(QStringLiteral("coverUrl")).toString().trimmed();
    return cover;
}

QString firstBannerFromEntry(const CatalogEntry& entry)
{
    if (!entry.trailerThumbnailUrl.isEmpty())
        return entry.trailerThumbnailUrl;
    if (!entry.screenshotUrls.isEmpty() && !entry.screenshotUrls.first().trimmed().isEmpty())
        return entry.screenshotUrls.first().trimmed();
    if (!entry.coverUrl.isEmpty())
        return entry.coverUrl;
    if (!entry.remoteCoverUrl.isEmpty())
        return entry.remoteCoverUrl;
    if (!entry.steamAppId.isEmpty())
        return steamLibraryHeroUrl(entry.steamAppId);
    return {};
}

} // namespace

QVariantMap CatalogFacade::entryDetails(const QString& entryId, bool refreshInstall) const
{
    if (refreshInstall && m_services.libraryController)
        m_services.libraryController->invalidateInstallProbe(entryId);
    return m_services.libraryController ? m_services.libraryController->entryDetails(entryId) : QVariantMap();
}

QString CatalogFacade::suggestionCoverUrl(const QString& gameId, const QString& gameTitle) const
{
    const QString id = gameId.trimmed();
    if (!id.isEmpty()) {
        const QString appId = steamAppIdFromAny(id);
        if (!appId.isEmpty())
            return steamLibraryHeroUrl(appId);

        const QVariantMap details = entryDetails(id);
        const QString fromDetails = firstBannerFromMap(details);
        if (!fromDetails.isEmpty())
            return fromDetails;
        if (const CatalogEntry* entry = findCatalogEntry(id)) {
            const QString fromEntry = firstBannerFromEntry(*entry);
            if (!fromEntry.isEmpty())
                return fromEntry;
        }
    }

    const QString needle = normalizeLookupTitle(gameTitle);
    if (needle.isEmpty())
        return {};

    QReadLocker locker(&m_services.catalogCacheLock);
    for (const CatalogEntry& entry : m_services.catalogCache) {
        const QString title = normalizeLookupTitle(entry.title);
        if (title.isEmpty())
            continue;
        if (title == needle || title.contains(needle) || needle.contains(title)) {
            const QString fromEntry = firstBannerFromEntry(entry);
            if (!fromEntry.isEmpty())
                return fromEntry;
        }
    }

    return {};
}

void CatalogFacade::searchCatalog(const QString& sourceId, const QString& query)
{
    const SourcePluginInfo* source = m_services.sources.pluginById(sourceId);
    if (!source) {
        emit noticeRequested(QCoreApplication::translate("Core", "Unknown source: %1").arg(sourceId));
        return;
    }
    if (!source->enabled) {
        emit noticeRequested(QCoreApplication::translate("Core", "Source \"%1\" is disabled in settings").arg(source->name));
        return;
    }

    if (m_services.catalogController)
        m_services.catalogController->selectCatalogSource(sourceId, query);
}

void CatalogFacade::setActiveCatalogSource(const QString& sourceId)
{
    if (m_services.catalogController)
        m_services.catalogController->setActiveCatalogSource(sourceId);
}

bool CatalogFacade::isCatalogSourceSelected(const QString& sourceId) const
{
    return m_services.catalogController && m_services.catalogController->isCatalogSourceSelected(sourceId);
}

void CatalogFacade::toggleCatalogSource(const QString& sourceId)
{
    if (m_services.catalogController)
        m_services.catalogController->toggleCatalogSource(sourceId);
}

void CatalogFacade::applyCatalogSearch(const QString& query)
{
    if (m_services.catalogController)
        m_services.catalogController->applyCatalogSearch(query);
}

void CatalogFacade::pruneDisabledCatalogSources()
{
    if (m_services.catalogController)
        m_services.catalogController->pruneDisabledCatalogSources();
}

void CatalogFacade::selectCatalogSource(const QString& sourceId, const QString& query)
{
    if (m_services.catalogController)
        m_services.catalogController->selectCatalogSource(sourceId, query);
}

void CatalogFacade::clearCatalogView()
{
    if (m_services.catalogController)
        m_services.catalogController->clearCatalogView();
}

int CatalogFacade::catalogEntryCount(const QString& sourceId) const
{
    return m_services.catalogController ? m_services.catalogController->catalogEntryCount(sourceId) : -1;
}

QString CatalogFacade::catalogLoadError(const QString& sourceId) const
{
    return m_services.catalogController ? m_services.catalogController->catalogLoadError(sourceId) : QString();
}

void CatalogFacade::invalidateSourceCatalog(const QString& sourceId)
{
    if (m_services.catalogController)
        m_services.catalogController->invalidateSourceCatalog(sourceId);
}

QStringList CatalogFacade::randomCatalogEntryIds(int count, const QStringList& exclude) const
{
    QStringList out;
    if (count <= 0)
        return out;
    const QSet<QString> skip(exclude.cbegin(), exclude.cend());
    QReadLocker locker(&m_services.catalogCacheLock);
    const qsizetype n = m_services.catalogCache.size();
    if (n == 0)
        return out;
    QSet<QString> picked;
    // Bounded tries: the cache is large and most entries qualify.
    for (int tries = 0; tries < count * 20 && out.size() < count; ++tries) {
        const CatalogEntry& e = m_services.catalogCache.at(QRandomGenerator::global()->bounded(n));
        if (e.steamAppId.isEmpty() || e.title.isEmpty() || skip.contains(e.id) || picked.contains(e.id))
            continue;
        picked.insert(e.id);
        out.append(e.id);
    }
    return out;
}

void CatalogFacade::prefetchCatalogCounts()
{
    if (m_services.catalogController)
        m_services.catalogController->prefetchCatalogCounts();
}

void CatalogFacade::validateHydraCatalogUrl(const QString& requestId, const QString& url)
{
    const QString trimmed = url.trimmed();
    if (requestId.isEmpty() || trimmed.isEmpty()) {
        emit hydraCatalogUrlValidated(requestId, false, 0,
                                      QCoreApplication::translate("Core", "Enter a catalog URL"));
        return;
    }

    const QUrl parsed(trimmed);
    if (!parsed.isValid() || !parsed.scheme().startsWith(QStringLiteral("http"),
                                                         Qt::CaseInsensitive)) {
        emit hydraCatalogUrlValidated(requestId, false, 0,
                                      QCoreApplication::translate("Core", "Invalid URL - http or https required"));
        return;
    }

    m_catalogValidateLoader->loadFeed(parsed, QStringLiteral("validate:%1").arg(requestId));
}

void CatalogFacade::fetchHydraLibrarySources()
{
    if (m_hydraLibrary)
        m_hydraLibrary->fetch();
}

void CatalogFacade::refreshCatalog(const QString& sourceId)
{
    if (m_services.catalogController)
        m_services.catalogController->refreshCatalog(sourceId);
}

void CatalogFacade::refreshSelectedCatalogs()
{
    if (m_services.catalogController)
        m_services.catalogController->refreshSelectedCatalogs();
}

void registerCoreTypes()
{
    qmlRegisterSingletonInstance("Arachnel.Core", 1, 0, "LibraryRecovery", &LibraryRecovery::instance());
    qmlRegisterSingletonInstance("Arachnel.Core", 1, 0, "ExternalGames", &ExternalGames::instance());
    qmlRegisterSingletonInstance("Arachnel.Core", 1, 0, "ModManager", &mods::ModManager::instance());
    qmlRegisterSingletonType<LibraryFacade>("Arachnel.Core", 1, 0, "LibraryFacade",
        [](QQmlEngine*, QJSEngine*) -> QObject* {
            auto* facade = CoreController::instance().libraryFacade();
            QJSEngine::setObjectOwnership(facade, QJSEngine::CppOwnership);
            return facade;
        });
    qmlRegisterSingletonType<InstallFacade>("Arachnel.Core", 1, 0, "InstallFacade",
        [](QQmlEngine*, QJSEngine*) -> QObject* {
            auto* facade = CoreController::instance().installFacade();
            QJSEngine::setObjectOwnership(facade, QJSEngine::CppOwnership);
            return facade;
        });
    qmlRegisterSingletonType<CatalogFacade>("Arachnel.Core", 1, 0, "CatalogFacade",
        [](QQmlEngine*, QJSEngine*) -> QObject* {
            auto* facade = CoreController::instance().catalogFacade();
            QJSEngine::setObjectOwnership(facade, QJSEngine::CppOwnership);
            return facade;
        });
    qmlRegisterSingletonType<CoreController>("Arachnel.Core", 1, 0, "Core", &CoreController::create);
    qmlRegisterUncreatableType<LibraryViewModel>("Arachnel.Core", 1, 0, "LibraryViewModel",
                                                  QStringLiteral("Use Core.libraryView"));
    qmlRegisterUncreatableType<LibraryModel>("Arachnel.Core", 1, 0, "LibraryModel",
                                             QStringLiteral("Use Core.library"));
    qmlRegisterUncreatableType<SourcePluginModel>("Arachnel.Core", 1, 0, "SourcePluginModel",
                                                  QStringLiteral("Use Core.sources"));
    qmlRegisterUncreatableType<CatalogModel>("Arachnel.Core", 1, 0, "CatalogModel",
                                             QStringLiteral("Use Core.catalog"));
    qmlRegisterUncreatableType<JobModel>("Arachnel.Core", 1, 0, "JobModel",
                                         QStringLiteral("Use Core.jobs"));
    qmlRegisterUncreatableType<NotificationModel>("Arachnel.Core", 1, 0, "NotificationModel",
                                                  QStringLiteral("Use Core.notifications"));
    qmlRegisterUncreatableType<SettingsStore>("Arachnel.Core", 1, 0, "SettingsStore",
                                              QStringLiteral("Use Core.settings"));
    qmlRegisterUncreatableType<AppUpdater>("Arachnel.Core", 1, 0, "AppUpdater",
                                           QStringLiteral("Use Core.appUpdater"));
    qmlRegisterUncreatableType<PluginCatalogService>("Arachnel.Core", 1, 0, "PluginCatalogService",
                                                     QStringLiteral("Use Core.pluginCatalog"));
    qmlRegisterUncreatableType<ArtituxService>("Arachnel.Core", 1, 0, "ArtituxService",
                                               QStringLiteral("Use Core.artitux"));
    qmlRegisterUncreatableType<StorageLibraryModel>("Arachnel.Core", 1, 0, "StorageLibraryModel",
                                                    QStringLiteral("Use Core.settings.storageLibraries"));
}

} // namespace arachnel::core
