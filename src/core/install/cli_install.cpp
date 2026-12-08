#include "cli_install.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonParseError>

#include <algorithm>

namespace arachnel::core::cli_install {

namespace {

const QString kPayloadPrefix = QStringLiteral("arachnel-cli:install/");
constexpr int kMaxMatches = 10;

/** Lowercase letters and digits only: "The Witcher 3: Wild Hunt" == "the witcher 3 wild hunt". */
QString normalizedTitle(const QString& title)
{
    QString out;
    out.reserve(title.size());
    for (const QChar ch : title) {
        if (ch.isLetterOrNumber())
            out.append(ch.toCaseFolded());
    }
    return out;
}

QJsonObject answer(const QString& status, const QString& message)
{
    QJsonObject result;
    result.insert(QStringLiteral("status"), status);
    result.insert(QStringLiteral("message"), message);
    return result;
}

QJsonObject answerFor(const QString& status, const QString& message, const CatalogRow& game)
{
    QJsonObject result = answer(status, message);
    result.insert(QStringLiteral("entryId"), game.id);
    result.insert(QStringLiteral("title"), game.title);
    return result;
}

QJsonArray rowsJson(const QVector<CatalogRow>& rows)
{
    QJsonArray out;
    for (const CatalogRow& row : rows) {
        QJsonObject item;
        item.insert(QStringLiteral("id"), row.id);
        item.insert(QStringLiteral("title"), row.title);
        out.append(item);
    }
    return out;
}

QJsonArray offersJson(const QVector<Offer>& offers)
{
    QJsonArray out;
    for (const Offer& offer : offers) {
        QJsonObject item;
        item.insert(QStringLiteral("sourceId"), offer.sourceId);
        item.insert(QStringLiteral("sourceName"), offer.sourceName);
        item.insert(QStringLiteral("sizeLabel"), offer.sizeLabel);
        item.insert(QStringLiteral("entryId"), offer.entryId);
        out.append(item);
    }
    return out;
}

QJsonArray addonsJson(const QVector<Addon>& addons)
{
    QJsonArray out;
    for (const Addon& addon : addons) {
        QJsonObject item;
        item.insert(QStringLiteral("id"), addon.id);
        item.insert(QStringLiteral("title"), addon.title);
        out.append(item);
    }
    return out;
}

QJsonObject addonsAnswer(const QString& message, const CatalogRow& game,
                         const QVector<Addon>& addons)
{
    QJsonObject result = answerFor(QStringLiteral("addons"), message, game);
    result.insert(QStringLiteral("addons"), addonsJson(addons));
    return result;
}

struct DlcChoice
{
    QStringList ids;
    QStringList unknown;
};

/** `--dlc all`, `--dlc none`, or the listed ids, checked against the game's own DLC. */
DlcChoice chooseDlc(const QString& choice, const QVector<Addon>& addons)
{
    DlcChoice chosen;
    const QString trimmed = choice.trimmed();
    if (trimmed.compare(QStringLiteral("none"), Qt::CaseInsensitive) == 0)
        return chosen;
    if (trimmed.compare(QStringLiteral("all"), Qt::CaseInsensitive) == 0) {
        for (const Addon& addon : addons)
            chosen.ids.append(addon.id);
        return chosen;
    }
    for (const QString& part : trimmed.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString id = part.trimmed();
        if (id.isEmpty() || chosen.ids.contains(id))
            continue;
        const bool known = std::any_of(addons.cbegin(), addons.cend(),
                                       [&](const Addon& addon) { return addon.id == id; });
        (known ? chosen.ids : chosen.unknown).append(id);
    }
    return chosen;
}

/** An installed game: list its DLC, or add the DLC `--dlc` names that it lacks. */
QJsonObject installedGame(const CatalogRow& game, const QString& requestedDlc, const Hooks& hooks)
{
    const QString alreadyMessage = QStringLiteral("%1 is already installed.").arg(game.title);
    const std::optional<QVector<Addon>> addons = hooks.addons(game.id);
    if (requestedDlc.trimmed().isEmpty()) {
        QJsonObject result = answerFor(QStringLiteral("installed"), alreadyMessage, game);
        // The game is installed either way; only its DLC is not known yet.
        if (!addons) {
            result.insert(QStringLiteral("addonsLoading"), true);
            result.insert(QStringLiteral("message"),
                          QStringLiteral("%1 is already installed. Its DLC list is still loading; "
                                         "run the same command again in a few seconds to see it.")
                              .arg(game.title));
            return result;
        }
        if (!addons->isEmpty()) {
            const QStringList have = hooks.installedDlc(game.id);
            QJsonArray list;
            for (const Addon& addon : *addons) {
                QJsonObject item;
                item.insert(QStringLiteral("id"), addon.id);
                item.insert(QStringLiteral("title"), addon.title);
                item.insert(QStringLiteral("installed"), have.contains(addon.id));
                list.append(item);
            }
            result.insert(QStringLiteral("addons"), list);
            result.insert(QStringLiteral("message"),
                          QStringLiteral("%1 is already installed. Add DLC with --dlc <id,id>.")
                              .arg(game.title));
        }
        return result;
    }
    if (!addons) {
        return answerFor(QStringLiteral("busy"),
                         QStringLiteral("Sprout is still loading the DLC list for %1. Run the "
                                        "same command again in a few seconds.")
                             .arg(game.title),
                         game);
    }
    const DlcChoice dlc = chooseDlc(requestedDlc, *addons);
    if (!dlc.unknown.isEmpty()) {
        return addonsAnswer(QStringLiteral("%1 has no DLC %2. Pick ids from addons.")
                                .arg(game.title, dlc.unknown.join(QStringLiteral(", "))),
                            game, *addons);
    }
    const QStringList have = hooks.installedDlc(game.id);
    QStringList missing;
    for (const QString& id : dlc.ids) {
        if (!have.contains(id))
            missing.append(id);
    }
    if (missing.isEmpty()) {
        return answerFor(QStringLiteral("installed"),
                         QStringLiteral("%1 is already installed with that DLC.").arg(game.title),
                         game);
    }
    const QString jobId = hooks.addDlc(game.id, missing);
    if (jobId.isEmpty()) {
        return answerFor(QStringLiteral("error"),
                         QStringLiteral("Sprout could not start the DLC download for %1. Its "
                                        "notice in Sprout says why.")
                             .arg(game.title),
                         game);
    }
    QJsonObject result = answerFor(QStringLiteral("started"),
                                   QStringLiteral("Adding %1 DLC to %2.")
                                       .arg(missing.size())
                                       .arg(game.title),
                                   game);
    result.insert(QStringLiteral("jobId"), jobId);
    result.insert(QStringLiteral("dlc"), QJsonArray::fromStringList(missing));
    return result;
}

struct Lookup
{
    std::optional<CatalogRow> game;
    QVector<CatalogRow> candidates;
};

/** An exact id or one exact title picks a game; anything looser is only offered. */
Lookup lookUp(const QString& query, const Hooks& hooks)
{
    if (std::optional<CatalogRow> byId = hooks.findEntry(query))
        return {byId, {}};

    const QString wanted = normalizedTitle(query);
    if (wanted.isEmpty())
        return {};
    QVector<CatalogRow> exact;
    QVector<CatalogRow> partial;
    for (const CatalogRow& row : hooks.catalogRows()) {
        const QString title = normalizedTitle(row.title);
        if (title == wanted)
            exact.append(row);
        else if (title.contains(wanted))
            partial.append(row);
    }
    if (exact.size() == 1)
        return {exact.first(), {}};
    if (!exact.isEmpty())
        return {std::nullopt, exact.mid(0, kMaxMatches)};

    // Closest titles first: "Portal" before "Portal 2: Complete".
    std::stable_sort(partial.begin(), partial.end(), [](const CatalogRow& a, const CatalogRow& b) {
        return a.title.size() < b.title.size();
    });
    return {std::nullopt, partial.mid(0, kMaxMatches)};
}

QJsonObject sourcesAnswer(const QString& message, const CatalogRow& game,
                          const QVector<Offer>& offers)
{
    QJsonObject result = answerFor(QStringLiteral("sources"), message, game);
    result.insert(QStringLiteral("sources"), offersJson(offers));
    return result;
}

QJsonObject needsChoice(const QString& reason, const QString& message, const CatalogRow& game,
                        const Hooks& hooks)
{
    hooks.openGamePage(game.id);
    QJsonObject result = answerFor(QStringLiteral("needs_choice"), message, game);
    result.insert(QStringLiteral("reason"), reason);
    return result;
}

QJsonObject install(const CatalogRow& game, const QString& requestedSource,
                    const QString& requestedDlc, const Hooks& hooks)
{
    // Which source: the caller's pick, the only one there is, or the game's own row.
    const QVector<Offer> offers = hooks.offers(game.id);
    QString installId = game.id;
    QString sourceId;
    if (!requestedSource.isEmpty()) {
        const auto chosen = std::find_if(offers.cbegin(), offers.cend(), [&](const Offer& offer) {
            return offer.sourceId == requestedSource;
        });
        if (chosen == offers.cend()) {
            return sourcesAnswer(
                QStringLiteral("%1 has no install source \"%2\". Pick a sourceId from sources.")
                    .arg(game.title, requestedSource),
                game, offers);
        }
        installId = chosen->entryId.isEmpty() ? game.id : chosen->entryId;
        sourceId = chosen->sourceId;
    } else if (offers.size() > 1) {
        return sourcesAnswer(
            QStringLiteral("%1 has %2 install sources. Run again with --source <sourceId>.")
                .arg(game.title)
                .arg(offers.size()),
            game, offers);
    } else if (offers.size() == 1) {
        installId = offers.first().entryId.isEmpty() ? game.id : offers.first().entryId;
        sourceId = offers.first().sourceId;
    }

    const QString blocking = hooks.blockingChoice();
    if (blocking == QStringLiteral("proton")) {
        return needsChoice(blocking,
                           QStringLiteral("Proton-GE must be installed first. Sprout opened %1; "
                                          "ask the user to finish there.")
                               .arg(game.title),
                           game, hooks);
    }
    if (!blocking.isEmpty()) {
        return needsChoice(blocking,
                           QStringLiteral("Sprout has several game libraries. It opened %1 so "
                                          "the user can pick where to install it.")
                               .arg(game.title),
                           game, hooks);
    }

    const std::optional<QVector<Addon>> addons = hooks.addons(installId);
    if (!addons) {
        return answerFor(QStringLiteral("busy"),
                         QStringLiteral("Sprout is still loading the DLC list for %1. Run the "
                                        "same command again in a few seconds.")
                             .arg(game.title),
                         game);
    }
    if (!addons->isEmpty() && requestedDlc.trimmed().isEmpty()) {
        return addonsAnswer(
            QStringLiteral("%1 has %2 DLC. Run again with --dlc all, --dlc none, or --dlc "
                           "<id,id> using ids from addons.")
                .arg(game.title)
                .arg(addons->size()),
            game, *addons);
    }
    const DlcChoice dlc = chooseDlc(requestedDlc, *addons);
    if (!dlc.unknown.isEmpty()) {
        return addonsAnswer(QStringLiteral("%1 has no DLC %2. Pick ids from addons.")
                                .arg(game.title, dlc.unknown.join(QStringLiteral(", "))),
                            game, *addons);
    }

    const QString jobId = hooks.startInstall(game.id, sourceId, dlc.ids);
    if (jobId.isEmpty()) {
        return answerFor(QStringLiteral("error"),
                         QStringLiteral("Sprout could not start the download for %1. Its notice "
                                        "in Sprout says why.")
                             .arg(game.title),
                         game);
    }
    QJsonObject result = answerFor(QStringLiteral("started"),
                                   QStringLiteral("Started installing %1.").arg(game.title), game);
    result.insert(QStringLiteral("jobId"), jobId);
    result.insert(QStringLiteral("sourceId"), sourceId);
    result.insert(QStringLiteral("dlc"), QJsonArray::fromStringList(dlc.ids));
    return result;
}

} // namespace

std::optional<Request> parseArguments(const QStringList& arguments)
{
    const int at = arguments.indexOf(QStringLiteral("--install"));
    if (at < 0)
        return std::nullopt;
    Request request;
    if (at + 1 < arguments.size() && !arguments.at(at + 1).startsWith(QStringLiteral("--")))
        request.query = arguments.at(at + 1).trimmed();
    const int source = arguments.indexOf(QStringLiteral("--source"));
    if (source >= 0 && source + 1 < arguments.size())
        request.sourceId = arguments.at(source + 1).trimmed();
    const int dlc = arguments.indexOf(QStringLiteral("--dlc"));
    if (dlc >= 0 && dlc + 1 < arguments.size())
        request.dlc = arguments.at(dlc + 1).trimmed();
    return request;
}

bool isPayload(const QString& payload)
{
    return payload.startsWith(kPayloadPrefix);
}

QString encodePayload(const Request& request)
{
    QJsonObject object;
    object.insert(QStringLiteral("query"), request.query);
    if (!request.sourceId.isEmpty())
        object.insert(QStringLiteral("source"), request.sourceId);
    if (!request.dlc.isEmpty())
        object.insert(QStringLiteral("dlc"), request.dlc);
    return kPayloadPrefix
        + QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
}

std::optional<Request> decodePayload(const QString& payload)
{
    if (!isPayload(payload))
        return std::nullopt;
    QJsonParseError error{};
    const QJsonDocument doc =
        QJsonDocument::fromJson(payload.mid(kPayloadPrefix.size()).toUtf8(), &error);
    if (error.error != QJsonParseError::NoError || !doc.isObject())
        return std::nullopt;
    const QJsonObject object = doc.object();
    return Request{object.value(QStringLiteral("query")).toString(),
                   object.value(QStringLiteral("source")).toString(),
                   object.value(QStringLiteral("dlc")).toString()};
}

QJsonObject run(const Request& request, const Hooks& hooks)
{
    const QString query = request.query.trimmed();
    if (query.isEmpty()) {
        return answer(QStringLiteral("usage"),
                      QStringLiteral("Usage: SproutLauncher --install <gameId or title> "
                                     "[--source <sourceId>] [--dlc all|none|<id,id>]"));
    }

    const Lookup found = lookUp(query, hooks);
    if (!found.game) {
        if (!found.candidates.isEmpty()) {
            QJsonObject result = answer(
                QStringLiteral("matches"),
                QStringLiteral("No game is titled exactly \"%1\". Run again with one of these ids.")
                    .arg(query));
            result.insert(QStringLiteral("matches"), rowsJson(found.candidates));
            return result;
        }
        if (hooks.catalogLoading()) {
            return answer(QStringLiteral("busy"),
                          QStringLiteral("Sprout is still loading its catalog. Run the same "
                                         "command again in a few seconds."));
        }
        return answer(QStringLiteral("not_found"),
                      QStringLiteral("No game in Sprout's catalog matches \"%1\".").arg(query));
    }

    const CatalogRow& game = *found.game;
    const QString runningJob = hooks.activeJobId(game.id);
    if (!runningJob.isEmpty()) {
        QJsonObject result = answerFor(QStringLiteral("downloading"),
                                       QStringLiteral("%1 is already downloading.").arg(game.title),
                                       game);
        result.insert(QStringLiteral("jobId"), runningJob);
        return result;
    }
    if (hooks.isInstalled(game.id))
        return installedGame(game, request.dlc, hooks);
    return install(game, request.sourceId, request.dlc, hooks);
}

int exitCode(const QJsonObject& result)
{
    static const QHash<QString, int> codes = {
        {QStringLiteral("started"), 0},     {QStringLiteral("error"), 1},
        {QStringLiteral("not_running"), 1}, {QStringLiteral("usage"), 2},
        {QStringLiteral("matches"), 3},     {QStringLiteral("sources"), 3},
        {QStringLiteral("addons"), 3},
        {QStringLiteral("not_found"), 4},   {QStringLiteral("installed"), 5},
        {QStringLiteral("downloading"), 6}, {QStringLiteral("needs_choice"), 7},
        {QStringLiteral("busy"), 8},
    };
    return codes.value(result.value(QStringLiteral("status")).toString(), 1);
}

QJsonObject interpretReply(const std::optional<QString>& reply)
{
    if (!reply || reply->trimmed() == QStringLiteral("quitting")) {
        return answer(QStringLiteral("not_running"),
                      QStringLiteral("Sprout is not running. Start it, wait for the catalog, "
                                     "then run --install again."));
    }
    const QJsonDocument doc = QJsonDocument::fromJson(reply->trimmed().toUtf8());
    if (doc.isObject() && doc.object().contains(QStringLiteral("status")))
        return doc.object();
    return answer(QStringLiteral("error"),
                  QStringLiteral("The running Sprout did not understand --install. Update it, "
                                 "or restart it after updating."));
}

} // namespace arachnel::core::cli_install
