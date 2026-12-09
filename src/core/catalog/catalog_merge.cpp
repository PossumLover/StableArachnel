#include "catalog_merge.h"

#include "catalog_identity.h"

#include <QDate>
#include <QVarLengthArray>

#include <deque>

namespace arachnel::core {

int catalogShowcaseScore(const CatalogEntry& entry)
{
    int score = 0;
    if (!entry.coverUrl.isEmpty() || !entry.remoteCoverUrl.isEmpty())
        score += 100;
    if (!entry.steamAppId.isEmpty())
        score += 50;
    if (!entry.description.isEmpty())
        score += 20;
    if (entry.sourceId.contains(QStringLiteral("steam"), Qt::CaseInsensitive))
        score += 10;
    if (entry.releaseDay > 0)
        score += qMin(30, int(entry.releaseDay / 30));
    if (entry.sizeBytes > 0)
        score += 5;
    return score;
}

namespace {

struct Group {
    QString key;
    // Offers in first-seen order, at most one per source (the newest upload).
    QVarLengthArray<const CatalogEntry*, 2> offers;
};

qint64 offerDay(const CatalogEntry& e)
{
    if (e.uploadDay > 0 || e.uploadDate.isEmpty())
        return e.uploadDay;
    const auto date = QDate::fromString(e.uploadDate.left(10), Qt::ISODate);
    return date.isValid() ? date.toJulianDay() : 0;
}

void keepNewestOffer(Group& group, const CatalogEntry* row)
{
    for (const CatalogEntry*& offer : group.offers) {
        if (offer->sourceId == row->sourceId) {
            if (offerDay(*row) > offerDay(*offer))
                offer = row;
            return;
        }
    }
    group.offers.append(row);
}

QVector<Group> groupOffers(const QVector<const CatalogEntry*>& rows)
{
    // Steam rows key by app id; FreeTP often has no steamAppId yet and keys by title.
    // Map title -> steam:* so "The Forest" from both sources becomes one card.
    const auto steamKeys = catalogSteamTitleKeys(rows);
    QVector<Group> groups;
    QHash<QString, qsizetype> index;
    index.reserve(rows.size());
    for (const auto* row : rows) {
        QString key = catalogOfferGroupKey(*row, steamKeys);
        auto it = index.constFind(key);
        if (it == index.cend()) {
            it = index.insert(key, groups.size());
            groups.append(Group{std::move(key), {}});
        }
        keepNewestOffer(groups[it.value()], row);
    }
    return groups;
}

CatalogEntry showcaseForGroup(const Group& group)
{
    const auto& offers = group.offers;
    const CatalogEntry* best = offers.first();
    int bestScore = catalogShowcaseScore(*best);
    for (qsizetype i = 1; i < offers.size(); ++i) {
        const int score = catalogShowcaseScore(*offers[i]);
        if (score > bestScore) {
            best = offers[i];
            bestScore = score;
        }
    }
    // Keep showcase.id from the winning offer. Never swap in another offer's id -
    // that produced Frankenstein cards (Car Mechanic art + Undying Flower entryId).
    // Only fill missing fields from peers with the same normalized title.
    CatalogEntry showcase = *best;
    if (offers.size() == 1)
        return showcase;
    const QString title = catalogTitleKey(showcase.title);
    for (const auto* offer : offers) {
        if (catalogTitleKey(offer->title) != title)
            continue;
        if (showcase.remoteCoverUrl.isEmpty() && !offer->remoteCoverUrl.isEmpty())
            showcase.remoteCoverUrl = offer->remoteCoverUrl;
        if (showcase.coverUrl.isEmpty() && !offer->coverUrl.isEmpty())
            showcase.coverUrl = offer->coverUrl;
        if (showcase.steamAppId.isEmpty() && !offer->steamAppId.isEmpty())
            showcase.steamAppId = offer->steamAppId;
    }
    return showcase;
}

} // namespace

CatalogMergeResult mergeCatalogSources(const QHash<QString, QVector<CatalogEntry>>& bySource,
                                       const QStringList& activeSourceIds,
                                       const QSet<QString>& enabledIds)
{
    // Rows are borrowed from bySource and copied once, into the merged row (and into
    // installOffers for the few multi-source groups). Copying them into per-group vectors
    // first would build a second full catalog that the Windows heap keeps committed.
    QVector<const CatalogEntry*> rows;
    for (const QString& sourceId : activeSourceIds) {
        if (!enabledIds.contains(sourceId))
            continue;
        const auto it = bySource.constFind(sourceId);
        if (it == bySource.cend())
            continue;
        rows.reserve(rows.size() + it.value().size());
        for (const CatalogEntry& entry : it.value())
            rows.append(&entry);
    }

    // Ids are repaired when rows are prepared; keep a repaired copy only for a row
    // that still needs it (std::deque: pointers into it stay valid while it grows).
    std::deque<CatalogEntry> repairedRows;
    for (const CatalogEntry*& row : rows) {
        QString repaired = repairCatalogEntryId(row->id);
        if (repaired == row->id)
            continue;
        repairedRows.push_back(*row);
        repairedRows.back().id = std::move(repaired);
        row = &repairedRows.back();
    }

    const auto groups = groupOffers(rows);
    CatalogMergeResult out;
    out.merged.reserve(groups.size());
    out.entryIdToOfferGroup.reserve(rows.size());
    for (const Group& group : groups) {
        const auto& offers = group.offers;
        CatalogEntry showcase = showcaseForGroup(group);
        for (const CatalogEntry* offer : offers)
            out.entryIdToOfferGroup.insert(offer->id, group.key);

        // Multi-source only - single-offer groups use the showcase row.
        if (offers.size() > 1) {
            QVector<CatalogEntry> copies;
            copies.reserve(offers.size());
            for (const CatalogEntry* offer : offers)
                copies.append(*offer);
            out.installOffers.insert(group.key, std::move(copies));
        }

        out.merged.append(std::move(showcase));
    }
    out.merged.squeeze();
    return out;
}

} // namespace arachnel::core
