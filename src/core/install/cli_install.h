#pragma once

#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>
#include <optional>

/**
 * `SproutLauncher --install <id or title> [--source <sourceId>] [--dlc all|none|<id,id>]`:
 * install a catalog game
 * through the running instance, from a shell (a person or a local model driving Sprout).
 *
 * The second process forwards an `arachnel-cli:install/<json>` payload over the
 * single-instance socket and prints the one-line JSON answer the primary sends back.
 * Like `--launch`, it is deliberately NOT an arachnel:// URL verb: web pages reach those
 * links, and a page must not be able to start downloads.
 *
 * Every decision the details page leaves to the user is either handed back to the caller
 * (which game, which source, which DLC: answer again with --source or --dlc) or, when only
 * a dialog can settle it (which library, installing Proton), the game's page is opened in
 * Sprout instead of guessing.
 */
namespace arachnel::core::cli_install {

struct Request
{
    QString query;    ///< catalog id, or a title
    QString sourceId; ///< optional: pick one of several install sources
    QString dlc;      ///< optional: "all", "none", or comma-separated DLC ids
};

/** `--install <query> [--source <id>] [--dlc <choice>]`, or nullopt without `--install`. */
std::optional<Request> parseArguments(const QStringList& arguments);

bool isPayload(const QString& payload);
QString encodePayload(const Request& request);
std::optional<Request> decodePayload(const QString& payload);

struct CatalogRow
{
    QString id;
    QString title;
};

struct Addon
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
    std::function<std::optional<QVector<Addon>>(const QString& entryId)> addons;
    /** DLC ids an installed game already has. */
    std::function<QStringList(const QString& entryId)> installedDlc;
    /** Adds DLC to an installed game; returns the job id, empty on failure. */
    std::function<QString(const QString& entryId, const QStringList& dlcIds)> addDlc;
    /** A dialog the UI would show before any install: "library", "proton", or empty. */
    std::function<QString()> blockingChoice;
    std::function<void(const QString& entryId)> openGamePage;
    /**
     * Starts the install like the details page does, with the chosen DLC ids; returns the
     * job id, empty on failure.
     */
    std::function<QString(const QString& entryId, const QString& sourceId,
                          const QStringList& dlcIds)>
        startInstall;
};

/**
 * Resolve the request and start the install. The answer always has `status` and `message`:
 * started (jobId, dlc[]), matches (matches[]), sources (sources[]), addons (addons[]),
 * not_found, installed (addons[] with an `installed` flag, or addonsLoading while the
 * list is still being fetched), downloading (jobId),
 * needs_choice (reason; the game's page was opened), busy (try again), usage, error.
 *
 * For an installed game, `--dlc` adds the DLC it does not have yet (`started`, dlc[] lists
 * only what is added); `installed` when it already has everything asked for.
 */
QJsonObject run(const Request& request, const Hooks& hooks);

/** Process exit code for an answer (0 only when the install started). */
int exitCode(const QJsonObject& result);

/** The answer for what the primary replied; nullopt means no Sprout was listening. */
QJsonObject interpretReply(const std::optional<QString>& reply);

} // namespace arachnel::core::cli_install
