#include "cli_launch.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonParseError>

#include <algorithm>

namespace arachnel::core::cli_launch {

namespace {

const QString kPayloadPrefix = QStringLiteral("arachnel-cli:launch-request/");
constexpr int kMaxMatches = 10;

/** Lowercase letters and digits only, as `--install` compares titles. */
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

QJsonObject answerFor(const QString& status, const QString& message, const Game& game)
{
    QJsonObject result = answer(status, message);
    result.insert(QStringLiteral("gameId"), game.id);
    result.insert(QStringLiteral("title"), game.title);
    return result;
}

QJsonArray optionsJson(const QVector<Option>& options)
{
    QJsonArray out;
    for (const Option& option : options) {
        QJsonObject item;
        item.insert(QStringLiteral("id"), option.id);
        item.insert(QStringLiteral("title"), option.title);
        item.insert(QStringLiteral("executable"), option.executable);
        item.insert(QStringLiteral("arguments"), option.arguments.join(QLatin1Char(' ')));
        item.insert(QStringLiteral("default"), option.isDefault);
        out.append(item);
    }
    return out;
}

QJsonObject optionsAnswer(const QString& message, const Game& game, const QVector<Option>& options)
{
    QJsonObject result = answerFor(QStringLiteral("options"), message, game);
    result.insert(QStringLiteral("options"), optionsJson(options));
    return result;
}

struct Lookup
{
    std::optional<Game> game;
    QVector<Game> candidates;
};

/** An exact id or one exact title picks a game; anything looser is only offered. */
Lookup lookUp(const QString& query, const QVector<Game>& games)
{
    for (const Game& game : games) {
        if (game.id == query)
            return {game, {}};
    }
    const QString wanted = normalizedTitle(query);
    if (wanted.isEmpty())
        return {};
    QVector<Game> exact;
    QVector<Game> partial;
    for (const Game& game : games) {
        const QString title = normalizedTitle(game.title);
        if (title == wanted)
            exact.append(game);
        else if (title.contains(wanted))
            partial.append(game);
    }
    if (exact.size() == 1)
        return {exact.first(), {}};
    if (!exact.isEmpty())
        return {std::nullopt, exact.mid(0, kMaxMatches)};
    std::stable_sort(partial.begin(), partial.end(),
                     [](const Game& a, const Game& b) { return a.title.size() < b.title.size(); });
    return {std::nullopt, partial.mid(0, kMaxMatches)};
}

QString titleOf(const QString& gameId, const QVector<Game>& games)
{
    for (const Game& game : games) {
        if (game.id == gameId)
            return game.title.isEmpty() ? gameId : game.title;
    }
    return gameId;
}

} // namespace

std::optional<Request> parseArguments(const QStringList& arguments)
{
    const int at = arguments.indexOf(QStringLiteral("--launch"));
    if (at < 0)
        return std::nullopt;
    Request request;
    if (at + 1 < arguments.size() && !arguments.at(at + 1).startsWith(QStringLiteral("--")))
        request.query = arguments.at(at + 1).trimmed();
    const int option = arguments.indexOf(QStringLiteral("--option"));
    if (option >= 0 && option + 1 < arguments.size())
        request.optionId = arguments.at(option + 1).trimmed();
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
    if (!request.optionId.isEmpty())
        object.insert(QStringLiteral("option"), request.optionId);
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
                   object.value(QStringLiteral("option")).toString()};
}

QJsonObject run(const Request& request, const Hooks& hooks)
{
    const QString query = request.query.trimmed();
    if (query.isEmpty()) {
        return answer(QStringLiteral("usage"),
                      QStringLiteral("Usage: SproutLauncher --launch <gameId or title> "
                                     "[--option <optionId>]"));
    }

    const QVector<Game> games = hooks.games();
    const Lookup found = lookUp(query, games);
    if (!found.game) {
        if (!found.candidates.isEmpty()) {
            QJsonObject result = answer(
                QStringLiteral("matches"),
                QStringLiteral("No library game is titled exactly \"%1\". Run again with one of "
                               "these ids.")
                    .arg(query));
            QJsonArray matches;
            for (const Game& game : found.candidates) {
                QJsonObject item;
                item.insert(QStringLiteral("id"), game.id);
                item.insert(QStringLiteral("title"), game.title);
                matches.append(item);
            }
            result.insert(QStringLiteral("matches"), matches);
            return result;
        }
        return answer(QStringLiteral("not_found"),
                      QStringLiteral("No game in Sprout's library matches \"%1\".").arg(query));
    }

    const Game& game = *found.game;
    const QString running = hooks.runningGameId();
    if (running == game.id) {
        return answerFor(QStringLiteral("running"),
                         QStringLiteral("%1 is already running.").arg(game.title), game);
    }
    if (!running.isEmpty()) {
        QJsonObject result = answerFor(
            QStringLiteral("busy"),
            QStringLiteral("%1 is running. Stop it before starting %2.")
                .arg(titleOf(running, games), game.title),
            game);
        result.insert(QStringLiteral("runningGameId"), running);
        return result;
    }
    if (hooks.launchPending()) {
        return answerFor(QStringLiteral("busy"),
                         QStringLiteral("Sprout is still starting another launch. Run the same "
                                        "command again in a few seconds."),
                         game);
    }
    const QString job = hooks.activeJobId(game.id);
    if (!job.isEmpty()) {
        QJsonObject result = answerFor(
            QStringLiteral("busy"),
            QStringLiteral("%1 is downloading or updating. Launch it when that finishes.")
                .arg(game.title),
            game);
        result.insert(QStringLiteral("jobId"), job);
        return result;
    }
    if (!game.installed) {
        return answerFor(QStringLiteral("not_installed"),
                         QStringLiteral("%1 is not installed. Install it with --install first.")
                             .arg(game.title),
                         game);
    }

    // Which option: the caller's pick, else what Play would use without asking.
    const QVector<Option> options = hooks.options(game.id);
    const QString optionId = request.optionId.trimmed();
    if (!optionId.isEmpty()) {
        const bool known = std::any_of(options.cbegin(), options.cend(),
                                       [&](const Option& option) { return option.id == optionId; });
        if (!known) {
            return optionsAnswer(QStringLiteral("%1 has no launch option \"%2\". Pick an id from "
                                                "options.")
                                     .arg(game.title, optionId),
                                 game, options);
        }
    } else if (options.size() > 1 && hooks.savedOptionId(game.id).isEmpty()) {
        return optionsAnswer(QStringLiteral("%1 has %2 launch options and none is saved. Run "
                                            "again with --option <id> using an id from options.")
                                 .arg(game.title)
                                 .arg(options.size()),
                             game, options);
    }

    hooks.launch(game.id, optionId);
    QJsonObject result = answerFor(
        QStringLiteral("started"),
        QStringLiteral("Launching %1. Its launch log in Sprout shows how it went.").arg(game.title),
        game);
    if (!optionId.isEmpty())
        result.insert(QStringLiteral("optionId"), optionId);
    return result;
}

int exitCode(const QJsonObject& result)
{
    static const QHash<QString, int> codes = {
        {QStringLiteral("started"), 0},       {QStringLiteral("starting"), 0},
        {QStringLiteral("error"), 1},         {QStringLiteral("not_running"), 1},
        {QStringLiteral("usage"), 2},         {QStringLiteral("matches"), 3},
        {QStringLiteral("options"), 3},       {QStringLiteral("not_found"), 4},
        {QStringLiteral("not_installed"), 5}, {QStringLiteral("running"), 6},
        {QStringLiteral("busy"), 8},
    };
    return codes.value(result.value(QStringLiteral("status")).toString(), 1);
}

QJsonObject interpretReply(const std::optional<QString>& reply)
{
    if (!reply || reply->trimmed() == QStringLiteral("quitting")) {
        return answer(QStringLiteral("not_running"),
                      QStringLiteral("Sprout is not running or is closing. Run --launch again "
                                     "to start it."));
    }
    const QJsonDocument doc = QJsonDocument::fromJson(reply->trimmed().toUtf8());
    if (doc.isObject() && doc.object().contains(QStringLiteral("status")))
        return doc.object();
    return answer(QStringLiteral("error"),
                  QStringLiteral("The running Sprout did not understand --launch. Update it, "
                                 "or restart it after updating."));
}

QJsonObject startingAnswer(const QString& query)
{
    QJsonObject result = answer(
        QStringLiteral("starting"),
        QStringLiteral("Sprout was not running. This process is starting it and will launch \"%1\" "
                       "once the library has loaded; it keeps running as Sprout.")
            .arg(query));
    result.insert(QStringLiteral("query"), query);
    return result;
}

} // namespace arachnel::core::cli_launch
