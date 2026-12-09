#include "library_facade.h"

#include "cli_launch.h"
#include "crash_log.h"
#include "job_status.h"
#include "job_store.h"
#include "launch_controller.h"
#include "library_store.h"

#include <QJsonDocument>

namespace arachnel::core {

QString LibraryFacade::answerCliLaunch(const QString& payload)
{
    const std::optional<cli_launch::Request> request = cli_launch::decodePayload(payload);
    if (!request)
        return {};
    logDiagnostic(QStringLiteral("[cli] launch requested: %1%2")
                      .arg(request->query,
                           request->optionId.isEmpty()
                               ? QString()
                               : QStringLiteral(" (option %1)").arg(request->optionId)));

    cli_launch::Hooks hooks;
    hooks.games = [this]() {
        QVector<cli_launch::Game> games;
        for (const LibraryGame& game : m_services.libraryStore.games())
            games.append({game.id, game.title, !game.installPath.isEmpty()});
        return games;
    };
    hooks.runningGameId = [this]() {
        return m_services.launchController ? m_services.launchController->runningGameId() : QString();
    };
    hooks.launchPending = [this]() {
        return m_services.launchController && m_services.launchController->launchPending();
    };
    hooks.activeJobId = [this](const QString& id) {
        for (const JobEntry& job : m_services.jobStore.jobs()) {
            if (job.entryId == id && isJobInProgress(job.status))
                return job.id;
        }
        return QString();
    };
    // The same list Play counts before it shows its picker.
    hooks.options = [this](const QString& id) {
        QVector<cli_launch::Option> options;
        if (!m_services.launchController)
            return options;
        for (const GameLaunchOption& option : m_services.launchController->availableLaunchOptions(id)) {
            options.append({option.id, option.title, option.executable, option.arguments,
                            option.isDefault});
        }
        return options;
    };
    hooks.savedOptionId = [this](const QString& id) {
        const LibraryGame* game = m_services.libraryStore.gameById(id);
        return game ? game->selectedLaunchOptionId : QString();
    };
    hooks.launch = [this](const QString& id, const QString& optionId) { launchGame(id, optionId); };

    const QJsonObject result = cli_launch::run(*request, hooks);
    logDiagnostic(QStringLiteral("[cli] launch %1: %2")
                      .arg(result.value(QStringLiteral("status")).toString(),
                           result.value(QStringLiteral("message")).toString()));
    return QString::fromUtf8(QJsonDocument(result).toJson(QJsonDocument::Compact));
}

} // namespace arachnel::core
