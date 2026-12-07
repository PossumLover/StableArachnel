#pragma once

#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>
#include <optional>

/**
 * `SproutLauncher --install <id or title> [--source <sourceId>]`: install a catalog game
 * through the running instance, from a shell (a person or a local model driving Sprout).
 *
 * The second process forwards an `arachnel-cli:install/<json>` payload over the
 * single-instance socket and prints the one-line JSON answer the primary sends back.
 * Like `--launch`, it is deliberately NOT an arachnel:// URL verb: web pages reach those
 * links, and a page must not be able to start downloads.
 *
 * Every decision the details page leaves to the user (which game, which source, which
 * library, which DLC, installing Proton) is either handed back to the caller or, when it
 * needs a dialog, the game's page is opened in Sprout instead of guessing.
 */
namespace arachnel::core::cli_install {

struct Request
{
    QString query;    ///< catalog id, or a title
    QString sourceId; ///< optional: pick one of several install sources
};

/** `--install <query> [--source <id>]`, or nullopt when there is no `--install`. */
std::optional<Request> parseArguments(const QStringList& arguments);

bool isPayload(const QString& payload);
QString encodePayload(const Request& request);
std::optional<Request> decodePayload(const QString& payload);

struct CatalogRow
{
    QString id;
    QString title;
};

struct Offer
{
    QString entryId;
    QString sourceId;
    QString sourceName;
    QString sizeLabel;
};

/** What `run` needs from Sprout; CoreController wires these to the real install path. */
struct Hooks
{
    std::function<QVector<CatalogRow>()> catalogRows;                      ///< browse rows
    std::function<std::optional<CatalogRow>(const QString& id)> findEntry; ///< any id
    std::function<bool()> catalogLoading;
    std::function<bool(const QString& entryId)> isInstalled;
    std::function<QString(const QString& entryId)> activeJobId; ///< empty when none
    std::function<QVector<Offer>(const QString& entryId)> offers;
    /** DLC the user would be asked to pick from; nullopt while the list still loads. */
    std::function<std::optional<int>(const QString& entryId)> addonCount;
    /** A dialog the UI would show before any install: "library", "proton", or empty. */
    std::function<QString()> blockingChoice;
    std::function<void(const QString& entryId)> openGamePage;
    /** Starts the install like the details page does; returns the job id, empty on failure. */
    std::function<QString(const QString& entryId, const QString& sourceId)> startInstall;
};

/**
 * Resolve the request and start the install. The answer always has `status` and `message`:
 * started (jobId), matches (matches[]), sources (sources[]), not_found, installed,
 * downloading (jobId), needs_choice (reason; the game's page was opened), busy (try again),
 * usage, error.
 */
QJsonObject run(const Request& request, const Hooks& hooks);

/** Process exit code for an answer (0 only when the install started). */
int exitCode(const QJsonObject& result);

/** The answer for what the primary replied; nullopt means no Sprout was listening. */
QJsonObject interpretReply(const std::optional<QString>& reply);

} // namespace arachnel::core::cli_install
