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
    hooks.addonCount = [this](const QString& id) -> std::optional<int> {
        if (!ensureCatalogAddons(id))
            return std::nullopt;
        const QVariant count = entryDetails(id).value(QStringLiteral("addonCount"));
        if (count.isValid())
            return count.toInt();
        const CatalogEntry* entry = findCatalogEntry(id);
        return entry ? int(entry->addons.size()) : 0;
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
    hooks.startInstall = [this](const QString& id, const QString& sourceId) {
        std::optional<CatalogEntry> entry =
            sourceId.isEmpty() || !m_catalogController
                ? resolveCatalogEntry(id)
                : m_catalogController->resolveInstallOffer(id, sourceId);
        if (!entry) {
            showNotice(QCoreApplication::translate("Core", "Catalog entry not found: %1").arg(id));
            return QString();
        }
        return installResolvedCatalogEntry(*entry, {}, {}, {});
    };

    const QJsonObject result = cli_install::run(*request, hooks);
    logDiagnostic(QStringLiteral("[cli] install %1: %2")
                      .arg(result.value(QStringLiteral("status")).toString(),
                           result.value(QStringLiteral("message")).toString()));
    return QString::fromUtf8(QJsonDocument(result).toJson(QJsonDocument::Compact));
}

} // namespace arachnel::core
