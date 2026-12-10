#include "library_facade.h"

#include "cover_image_cache.h"
#include "game_metadata_service.h"
#include "install_heuristics.h"
#include "job_store.h"
#include "library_store.h"
#include "runtime_dependency_service.h"

#include <QDir>
#include <QFileInfo>

namespace arachnel::core {

LibraryFacade::LibraryFacade(Services services, Hooks hooks, QObject* parent)
    : QObject(parent), m_services(services), m_hooks(std::move(hooks))
{
    if (m_services.launchController) {
        m_runtimeDependencyService = new RuntimeDependencyService(this);
        wireAchievements();
        wireLaunchSignals();
    }
}

void LibraryFacade::syncLibraryFromStore()
{
    QVector<LibraryGame> games = m_services.libraryStore.games();
    bool storeDirty = false;
    for (auto& game : games) {
        // FreeTP promo stub was sometimes saved as the launch exe - drop it.
        if (!game.executableOverride.isEmpty()
            && isExcludedGameExecutable(QFileInfo(game.executableOverride).fileName())) {
            game.executableOverride.clear();
            m_services.libraryStore.upsertGame(game);
            storeDirty = true;
        }
        // Older versions saved a typed file name as it was, which made the game look uninstalled.
        if (!game.executableOverride.isEmpty() && QDir::isRelativePath(game.executableOverride)
            && QFileInfo(game.installPath).isDir()) {
            game.executableOverride = resolveTypedExecutable(game.installPath, game.executableOverride);
            m_services.libraryStore.upsertGame(game);
            storeDirty = true;
        }
        enrichLibraryGameCover(game);
    }
    if (storeDirty)
        m_services.libraryStore.save();
    m_services.library.setGamesIncremental(std::move(games));
    syncLibraryHealth();
}

void LibraryFacade::enrichLibraryGameCover(LibraryGame& game) const
{
    // Keep only existing local covers; drop remotes and stale file: paths.
    const QString existing = m_services.coverCache->localUrlFor(game.coverUrl);
    if (!existing.isEmpty()) {
        game.coverUrl = existing;
        return;
    }
    game.coverUrl.clear();

    if (const JobEntry* job = m_services.jobStore.findLatestJobForEntry(game.id)) {
        const QString jobLocal = m_services.coverCache->localUrlFor(job->coverUrl);
        if (!jobLocal.isEmpty()) {
            game.coverUrl = jobLocal;
            return;
        }
    }

    const GameMetadata metadata = m_services.metadataService->metadataForTitle(game.title);
    if (metadata.coverUrl.isEmpty())
        return;

    const QString local = m_services.coverCache->localUrlFor(metadata.coverUrl);
    if (!local.isEmpty())
        game.coverUrl = local;
}

} // namespace arachnel::core
