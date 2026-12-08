#include "cli_launch.h"

#include "core/util/cli_common.h"

#include <QHash>
#include <QJsonArray>

#include <algorithm>

namespace arachnel::core::cli_launch {

namespace {

using cli::answer;

const QString kPayloadPrefix = QStringLiteral("arachnel-cli:launch-request/");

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

using Lookup = cli::TitleMatch<Game>;

/** An exact id or one exact title picks a game; anything looser is only offered. */
Lookup lookUp(const QString& query, const QVector<Game>& games)
{
    for (const Game& game : games) {
        if (game.id == query)
            return {game, {}};
    }
    return cli::matchTitle(query, games);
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
    const std::optional<QString> query = cli::flagValue(arguments, QStringLiteral("--launch"));
    if (!query)
        return std::nullopt;
    return Request{*query,
                   cli::flagValue(arguments, QStringLiteral("--option")).value_or(QString())};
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
    return cli::encodePayload(kPayloadPrefix, object);
}

std::optional<Request> decodePayload(const QString& payload)
{
    const std::optional<QJsonObject> object = cli::decodePayload(kPayloadPrefix, payload);
    if (!object)
        return std::nullopt;
    return Request{object->value(QStringLiteral("query")).toString(),
                   object->value(QStringLiteral("option")).toString()};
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
    return cli::interpretReply(reply, QStringLiteral("--launch"),
                               QStringLiteral("Sprout is not running or is closing. Run --launch "
                                              "again to start it."));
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
