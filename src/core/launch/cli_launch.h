#pragma once

#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>
#include <optional>

/**
 * `SproutLauncher --launch <id or title> [--option <optionId>]`: launch a library game
 * through the running instance, from a shell (a person or a local model driving Sprout),
 * and print a one-line JSON answer.
 *
 * The second process sends an `arachnel-cli:launch-request/<json>` payload over the
 * single-instance socket and prints what the primary answers. Like `--install`, it is
 * deliberately NOT an arachnel:// URL verb: web pages reach those links, and a page must
 * not be able to start games.
 *
 * Play would show a launch-option picker when a game has several options and none is
 * saved. Nobody may be at the screen, so the options are handed back to the caller
 * instead, and `--option` picks one.
 */
namespace arachnel::core::cli_launch {

struct Request
{
    QString query;    ///< library game id, or a title
    QString optionId; ///< optional: one of the game's launch options
};

/** `--launch <query> [--option <id>]`, or nullopt when there is no `--launch`. */
std::optional<Request> parseArguments(const QStringList& arguments);

bool isPayload(const QString& payload);
QString encodePayload(const Request& request);
std::optional<Request> decodePayload(const QString& payload);

struct Game
{
    QString id;
    QString title;
    bool installed = false;
};

struct Option
{
    QString id;
    QString title;
    QString executable;
    QStringList arguments;
    bool isDefault = false;
};

/** What `run` needs from Sprout; CoreController wires these to the real launch path. */
struct Hooks
{
    std::function<QVector<Game>()> games;   ///< the library
    std::function<QString()> runningGameId; ///< empty when no game runs
    std::function<bool()> launchPending;    ///< a launch is still getting its runtime ready
    std::function<QString(const QString& gameId)> activeJobId; ///< download or update
    std::function<QVector<Option>(const QString& gameId)> options;
    std::function<QString(const QString& gameId)> savedOptionId;
    /** Launches like Play; an empty option uses the saved one or the only one. */
    std::function<void(const QString& gameId, const QString& optionId)> launch;
};

/**
 * Resolve the request and launch. The answer always has `status` and `message`:
 * started (gameId, optionId), matches (matches[]), options (options[]), not_found,
 * not_installed, running, busy (another game runs, a launch is pending, or it is
 * downloading), usage, error. A cold start answers `starting` from main.
 */
QJsonObject run(const Request& request, const Hooks& hooks);

/** Process exit code for an answer (0 when the launch was started). */
int exitCode(const QJsonObject& result);

/** The answer for what the primary replied; nullopt means no Sprout was listening. */
QJsonObject interpretReply(const std::optional<QString>& reply);

/** The line printed when Sprout was not running and this process starts it. */
QJsonObject startingAnswer(const QString& query);

} // namespace arachnel::core::cli_launch
