#include "core_controller_impl.h"

#include "cli_install.h"
#include "crash_log.h"

#include <QJsonDocument>
#include <QReadLocker>

namespace arachnel::core {

QString CoreController::answerCliInstall(const QString& payload)
{
    const std::optional<cli_install::Request> request = cli_install::decodePayload(payload);
    if (!request)
        return {};
    logDiagnostic(QStringLiteral("[cli] install requested: %1").arg(request->query));

    cli_install::Hooks hooks;
    hooks.catalogRows = [this]() {
        QVector<cli_install::CatalogRow> rows;
        QReadLocker locker(&m_catalogCacheLock);
        rows.reserve(m_catalogCache.size());
        for (const CatalogEntry& entry : m_catalogCache)
            rows.append({entry.id, entry.title});
        return rows;
    };
    hooks.findEntry = [this](const QString& id) -> std::optional<cli_install::CatalogRow> {
        if (const CatalogEntry* entry = findCatalogEntry(id))
            return cli_install::CatalogRow{entry->id, entry->title};
        return std::nullopt;
    };
    hooks.catalogLoading = [this]() { return catalogLoading(); };
    hooks.isInstalled = [this](const QString& id) { return !gameNeedsInstall(id); };
    hooks.activeJobId = [this](const QString& id) {
        for (const JobEntry& job : m_jobStore.jobs()) {
            if (job.entryId == id && isJobInProgress(job.status))
                return job.id;
        }
        return QString();
    };
    hooks.offers = [this](const QString& id) {
        QVector<cli_install::Offer> offers;
        for (const QVariant& row : installOffersForEntry(id)) {
            const QVariantMap offer = row.toMap();
            offers.append({offer.value(QStringLiteral("entryId")).toString(),
                           offer.value(QStringLiteral("sourceId")).toString(),
                           offer.value(QStringLiteral("sourceName")).toString(),
                           offer.value(QStringLiteral("sizeLabel")).toString()});
        }
        return offers;
    };
    // The details page asks for DLC once ensureCatalogAddons() reports the list ready.
    hooks.addons = [this](const QString& id) -> std::optional<QVector<cli_install::Addon>> {
        if (!ensureCatalogAddons(id))
            return std::nullopt;
        std::optional<CatalogEntry> entry;
        {
            QReadLocker locker(&m_catalogCacheLock);
            if (const CatalogEntry* cached = findCatalogEntry(id))
                entry = *cached;
        }
        // Offers from another source are not in the merged cache; their DLC rides on the offer.
        if (!entry)
            entry = resolveCatalogEntry(id);
        QVector<cli_install::Addon> addons;
        if (entry) {
            for (const CatalogComponent& addon : selectableCatalogAddons(*entry))
                addons.append({addon.id, addon.title});
        }
        return addons;
    };
    hooks.installedDlc = [this](const QString& id) {
        const LibraryGame* game = m_libraryStore.gameById(id);
        return game ? installedAddonIds(*game) : QStringList();
    };
    // Adding DLC to an installed game. A plugin that owns its downloads gets the DLC with
    // an update carrying what is installed plus the new ids, as startOwnedUpdate() does;
    // other sources download each DLC on its own, as installCatalogAddon() does.
    hooks.addDlc = [this](const QString& id, const QStringList& dlcIds) {
        const LibraryGame* game = m_libraryStore.gameById(id);
        const std::optional<CatalogEntry> entry = resolveCatalogEntry(id);
        if (!game || !entry) {
            showNotice(QCoreApplication::translate("Core", "Catalog entry not found: %1").arg(id));
            return QString();
        }
        if (m_pluginHost && m_pluginHost->pluginOwnsDownload(entry->sourceId)) {
            QVariantList addonIds;
            for (const QString& have : installedAddonIds(*game))
                addonIds.append(have);
            for (const QString& add : dlcIds) {
                if (!addonIds.contains(add))
                    addonIds.append(add);
            }
            const QString libraryId =
                game->libraryId.isEmpty() ? m_settings.defaultLibraryId() : game->libraryId;
            return installResolvedCatalogEntry(*entry, libraryId, addonIds,
                                               QStringLiteral("update"));
        }
        QString lastJob;
        for (const QString& add : dlcIds) {
            const CatalogComponent* addon = findCatalogAddon(*entry, add);
            if (!addon)
                continue;
            const QString job = m_jobOrchestrator->startAddonDownload(*entry, *addon);
            if (!job.isEmpty())
                lastJob = job;
        }
        if (lastJob.isEmpty())
            showNotice(QCoreApplication::translate("Core", "Could not start add-on download"));
        return lastJob;
    };
    hooks.blockingChoice = [this]() {
        if (!protonReady())
            return QStringLiteral("proton");
        if (needsInstallLocationChoice())
            return QStringLiteral("library");
        return QString();
    };
    hooks.openGamePage = [this](const QString& id) { requestDeepLink(id); };
    // The same call the details page makes: the game's id, plus the source when it has one.
    hooks.startInstall = [this](const QString& id, const QString& sourceId,
                                const QStringList& dlcIds) {
        std::optional<CatalogEntry> entry =
            sourceId.isEmpty() || !m_catalogController
                ? resolveCatalogEntry(id)
                : m_catalogController->resolveInstallOffer(id, sourceId);
        if (!entry) {
            showNotice(QCoreApplication::translate("Core", "Catalog entry not found: %1").arg(id));
            return QString();
        }
        QVariantList addonIds;
        for (const QString& dlcId : dlcIds)
            addonIds.append(dlcId);
        return installResolvedCatalogEntry(*entry, {}, addonIds, {});
    };

    const QJsonObject result = cli_install::run(*request, hooks);
    logDiagnostic(QStringLiteral("[cli] install %1: %2")
                      .arg(result.value(QStringLiteral("status")).toString(),
                           result.value(QStringLiteral("message")).toString()));
    return QString::fromUtf8(QJsonDocument(result).toJson(QJsonDocument::Compact));
}

} // namespace arachnel::core
