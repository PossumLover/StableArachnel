#include "mod_manager.h"
#include "mod_packs.h"
#include "mod_placement.h"
#include "mod_providers.h"
#include "mod_store.h"
#include "mod_workshop.h"

#include "core_controller.h"
#include "launch_resolver.h"
#include "library_facade.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QStandardPaths>
#include <QtConcurrentRun>

namespace arachnel::mods {
namespace {

QString installRoot(const core::LibraryGame* game)
{
    if (!game || game->installPath.isEmpty() || !QDir::isAbsolutePath(game->installPath))
        return {};
    const QDir root(game->installPath);
    return root.isRoot() || !root.exists() ? QString() : root.canonicalPath();
}

QString modRoot(const core::LibraryGame* game)
{
    const auto install = installRoot(game);
    if (!install.isEmpty() && core::realSteamAppId(*game) == "108600") {
        const QFileInfo local(QDir::home(), "Zomboid");
        return local.isDir() && !local.isSymLink() && !local.isJunction()
            ? local.canonicalFilePath() : QString();
    }
#ifdef Q_OS_WIN
    if (!install.isEmpty() && core::realSteamAppId(*game) == "1167630") {
        // Teardown distinguishes built-in content from editable local mods.
        const QDir documents(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation));
        const QFileInfo local(documents, "Teardown");
        if (local.isDir() && !local.isSymLink() && !local.isJunction())
            return local.canonicalFilePath();
        return {};
    }
#endif
    return install;
}

QString dataPath(const QString& id)
{
    const auto key = QCryptographicHash::hash(id.toUtf8(), QCryptographicHash::Sha256).toHex();
    const QDir data(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation));
    return data.filePath("SproutModLibrary/" + QString::fromLatin1(key));
}

} // namespace

ModManager& ModManager::instance()
{
    static ModManager manager;
    return manager;
}

ModManager::ModManager()
{
    connect(&m_watcher, &QFutureWatcher<ModTask>::finished, this, [this] {
        const auto task = m_watcher.result();
        m_busy = m_writing = false;
        m_failed = !task.result.ok;
        m_message = m_failed ? task.result.error : m_success;
        if (m_job == Job::Search)
            m_results = task.items;
        else if (m_job == Job::Preview && !m_failed)
            m_stage = task.stage;
        else if (m_job == Job::Write) {
            if (!m_failed)
                m_stage = {};
            reload();
        }
        emit changed();
    });
}

void ModManager::finishWrites()
{
    if (m_writing)
        m_watcher.waitForFinished();
}

bool ModManager::fail(const QString& message)
{
    m_failed = true;
    m_message = message;
    emit changed();
    return false;
}

bool ModManager::selectGame(const QString& id)
{
    if (m_busy)
        return false;
    m_ctx = {};
    m_stage = {};
    m_options.clear();
    m_installed.clear();
    m_profiles.clear();
    m_results.clear();
    m_targets.clear();
    const auto* game = core::CoreController::instance().library()->gameById(id);
    const auto path = modRoot(game);
    if (path.isEmpty() && !installRoot(game).isEmpty())
        return fail(tr("Start the game once to create its local mod folder, then reopen Mods."));
    if (id.isEmpty() || path.isEmpty())
        return fail(tr("Install the game before managing mods."));
    m_ctx = {id, core::realSteamAppId(*game), path, dataPath(id)};
    refresh();
    return true;
}

bool ModManager::ready(bool writing)
{
    if (m_busy)
        return false;
    auto& core = core::CoreController::instance();
    const auto* game = core.library()->gameById(gameId());
    if (gameId().isEmpty() || modRoot(game) != m_ctx.gameRoot
        || core::realSteamAppId(*game) != appId())
        return fail(tr("The installation changed. Reopen Mods."));
    if (!writing)
        return true;
    const auto* library = core.libraryFacade();
    if (library->runningGameId() == gameId() || library->runtimeSetupGameId() == gameId()
        || library->launchPendingForMods() || core.jobs()->jobForEntry(gameId()).value("inProgress").toBool())
        return fail(tr("Close the game and finish any pending launch or update before changing mods."));
    return true;
}

void ModManager::reload()
{
    QString error;
    m_installed = installedMods(m_ctx, &error);
    m_profiles = profileNames(m_ctx);
    m_targets = modTargets(m_ctx);
    if (!error.isEmpty()) {
        m_message = error;
        m_failed = true;
    }
}

void ModManager::refresh()
{
    if (!ready(false))
        return;
    m_message.clear();
    m_failed = false;
    reload();
    emit changed();
}

void ModManager::run(Job job, std::function<ModTask()> work, const QString& success)
{
    if (!ready(job == Job::Write))
        return;
    m_job = job;
    m_writing = job == Job::Write;
    m_busy = true;
    m_failed = false;
    m_message.clear();
    m_success = success;
    m_watcher.setFuture(QtConcurrent::run(std::move(work)));
    emit changed();
}

void ModManager::update(std::function<ModResult()> work, const QString& success)
{
    run(Job::Write, [work = std::move(work)] { return ModTask{work(), {}, {}}; }, success);
}

void ModManager::clearSearch()
{
    m_options.clear();
    m_results.clear();
    emit changed();
}

void ModManager::search(const QString& provider, const QString& query, const QVariantMap& options)
{
    if (m_busy)
        return;
    m_results.clear();
    m_options = options;
    run(Job::Search, [ctx = m_ctx, provider, query, options] {
        QString error;
        auto items = provider == "workshop" ? searchWorkshop(ctx, query.trimmed(), options, &error)
                                            : searchMods(ctx, provider, query.trimmed(), options, &error);
        if (items.isEmpty() && error.isEmpty() && provider != "workshop")
            error = tr("No items found. Try another search or paste an item link.");
        return ModTask{{error.isEmpty(), error}, items, {}};
    });
}

void ModManager::fetch(int index, const QString& targetKey)
{
    if (index < 0 || index >= m_results.size())
        return;
    const auto item = m_results[index].toMap();
    if (!item.value("downloadable").toBool())
        return;
    run(Job::Preview, [ctx = m_ctx, item, options = m_options, targetKey] {
        return stageDownload(ctx, item, options, targetKey);
    });
    if (m_busy && item.value("source") == "workshop" && !item.value("installed").toBool()
        && !item.value("cached").toBool() && item.value("fileUrl").toUrl().isEmpty()) {
        m_message = QCoreApplication::translate("Mods", "Downloading with SteamCMD. First-time setup and updates may take a few minutes.");
        emit changed();
    }
}

void ModManager::importLocal(const QUrl& file, const QString& targetKey, const QString& name)
{
    run(Job::Preview, [ctx = m_ctx, file, targetKey, name] {
        return stageLocal(ctx, file.toLocalFile(), targetKey, name, false);
    });
}

void ModManager::importPack(const QUrl& file)
{
    run(Job::Preview, [ctx = m_ctx, file] {
        return stageLocal(ctx, file.toLocalFile(), {}, {}, true);
    });
}

void ModManager::discard()
{
    if (!m_busy) {
        m_stage = {};
        m_failed = false;
        m_message.clear();
        emit changed();
    }
}

void ModManager::confirm()
{
    if (m_stage.preview.isEmpty())
        return;
    update([ctx = m_ctx, stage = m_stage] { return installReviewed(ctx, stage); },
           tr("Installation complete."));
}

void ModManager::setEnabled(const QString& id, bool enabled)
{
    update([ctx = m_ctx, id, enabled] { return setModEnabled(ctx, id, enabled); },
           enabled ? tr("Mod enabled.") : tr("Mod disabled."));
}

void ModManager::remove(const QString& id)
{
    update([ctx = m_ctx, id] { return removeMod(ctx, id); }, tr("Mod removed."));
}

void ModManager::saveProfile(const QString& name)
{
    update([ctx = m_ctx, name] { return mods::saveProfile(ctx, name.trimmed()); }, tr("Profile saved."));
}

void ModManager::activateProfile(const QString& name)
{
    update([ctx = m_ctx, name] { return mods::activateProfile(ctx, name); }, tr("Profile activated."));
}

void ModManager::deleteProfile(const QString& name)
{
    update([ctx = m_ctx, name] { return mods::deleteProfile(ctx, name); }, tr("Profile deleted."));
}

void ModManager::exportPack(const QUrl& file, bool includeConfig)
{
    auto path = file.toLocalFile();
    if (path.isEmpty()) {
        fail(tr("Choose a local ZIP destination."));
        return;
    }
    if (!path.endsWith(".zip", Qt::CaseInsensitive))
        path += ".zip";
    update([ctx = m_ctx, path, includeConfig] { return mods::exportPack(ctx, path, includeConfig); },
           tr("Modpack exported."));
}

} // namespace arachnel::mods
