#pragma once
// Shared declaration of the core flow test class; its tests live in core_flow_tests*.cpp.
#include "catalog_controller.h"
#include "catalog_cover_coordinator.h"
#include "achievement_service.h"
#include "catalog_disk_cache.h"
#include "catalog_feed_loader.h"
#include "hydra_library_directory.h"
#include "catalog_genre_normalize.h"
#include "catalog_model.h"
#include "catalog_snapshot.h"
#include "core_controller.h"
#include "library_facade.h"
#include "install_facade.h"
#include "catalog_facade.h"
#include "cli_install.h"
#include "cli_launch.h"
#include "torbox_cache_service.h"
#include "install_heuristics.h"
#include "install_marker.h"
#include "install_session_service.h"
#include "job_orchestrator.h"
#include "launch_controller.h"
#include "launch_resolver.h"
#include "library_controller.h"
#include "plugin_catalog_json.h"
#include "plugin_host.h"
#include "proton_manager.h"
#include "settings_store.h"
#include "source_plugin_model.h"
#include "vr_service.h"
#include "wine_error_probe.h"
#include "trailer_cache.h"

#include <optional>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QtTest>
#include <limits>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

using namespace arachnel::core;

class CoreFlowTests : public QObject
{
    Q_OBJECT

    struct RuntimeFixture; // core_flow_tests_runtime.cpp

private slots:
#ifdef Q_OS_WIN
    void bundledToolCopyFailure();
#endif
    void externalVrRuntime();
#if defined(Q_OS_LINUX)
    void roomAlignment();
    void floorOverride();
#endif
    void detectVrGameMetadata();
    void detectVrGameFiles_data();
    void detectVrGameFiles();
    void removeGameProtectsSharedPaths_data();
    void removeGameProtectsSharedPaths();
    void moveGameProtectsSharedAndMissingInstalls();
    void removeGameAfterForcedLibraryRemoval_data();
    void removeGameAfterForcedLibraryRemoval();
    void rescanInstallIdentity_data();
    void rescanInstallIdentity();
    void rescanInstallVersion_data();
    void rescanInstallVersion();
    void installCleanupWithLibraryAlias_data();
    void installCleanupWithLibraryAlias();
    void relatedProcessMatching_data();
    void relatedProcessMatching();
    void commitInstallRecordsSelectedAddons();
    void commitInstallRefreshesExistingGame_data();
    void commitInstallRefreshesExistingGame();
    void excludedExecutables_data();
    void excludedExecutables();
    void gameExecutableScoring_data();
    void gameExecutableScoring();
    void gameExecutableEntryLimit();
    void downloadWithSmallExecutable_data();
    void downloadWithSmallExecutable();
    void splitLaunchArguments_data();
    void splitLaunchArguments();
    void resolveNativeLaunch();
#ifdef Q_OS_WIN
    void detachedLaunchUsesChildEnvironment();
#endif
    void resolveProtonLaunch();
    void resolveProtonArtituxLaunch();
    void artituxCheckParsing();
    void artituxCheckLifecycle();
    void artituxReleaseVerification();
    void artituxGameModePersistence();
    void artituxLiveInstallCheck();
    void artituxLiveKernelModule();
#ifdef Q_OS_WIN
    void steamShimBypassesWrapper();
#endif
#ifdef Q_OS_LINUX
    void runtimeDepotInstall_data();
    void runtimeDepotInstall();
    void runtimeDepotFailure();
    void runtimeDownloadThatIsNotAnInstaller();
    void runtimeVcDetection_data();
    void runtimeVcDetection();
    void runtimeSteamInstaller();
    void runtimeOldSteamVcFallsBackToDownload();
    void runtimeRecordedBySteam_data();
    void runtimeRecordedBySteam();
    void runtimeEnsureForLaunch();
    void runtimeOptionalInstallerRunsOnce();
    void runtimeDirectXInstallerRunsOnce();
    void runtimeInstallCancelled();
#endif
    void refuseDifferentGameWhileRunning();
    void managedLaunchModeSelection();
    void launchLogTextBeforeLaunch();
    void launchLogTextWithCapture();
    void launchLogTextWithGameDiagnostics();
    void restoreSteamAfterGameExit();
    void steamExitCleanup();
    void steamStartup();
    void normaliseExecutableOverride_data();
    void normaliseExecutableOverride();
    void reFixExternalInstall();
    void automaticCompatibility();
    void switchCompatibilityModes();
#ifdef Q_OS_WIN
    void eosOnlineLogDiagnostics();
#endif
    void ucPluginLogDiagnostics();
    void ucEosSettings();
    void ucPhotonSettings();
    void setExecutableByName_data();
    void setExecutableByName();
    void savedExecutableNameIsRepaired();
    void detailsUseStoredLaunchOption_data();
    void detailsUseStoredLaunchOption();
    void detailsUsePluginLaunchOption_data();
    void detailsUsePluginLaunchOption();
    void detailsUseMarkerLaunchOption_data();
    void detailsUseMarkerLaunchOption();
    void detailsEnrichMedia();
    void detailsCountCatalogAddons_data();
    void detailsCountCatalogAddons();
    void detailsReportInstallState_data();
    void detailsReportInstallState();
    void detailsWithOptionalServicesAbsent();
    void clearRunning_data();
    void clearRunning();
    void pollRunningGame();
    void downloadCompletion();
    void cancelledInstallDoesNotCommit();
    void artifactInstall_data();
    void artifactInstall();
    void pluginProgress_data();
    void pluginProgress();
    void retryInstall_data();
    void retryInstall();
    void autoUpdateReportsOnlyStartedJobs();
    void updateProbeFlagsAndClears();
    void forceUpdateEntryAndDlcRisk();
    void restartOwnedDownload_data();
    void restartOwnedDownload();
    void resolveEntryFillsGaps();
    void reconcileJobs();
    void ownedCompletionWithoutCatalog_data();
    void ownedCompletionWithoutCatalog();
    void completionUsesJobMarkers_data();
    void completionUsesJobMarkers();
    void mergedCatalogPublication_data();
    void mergedCatalogPublication();
    void catalogMissingPayloadRequiresFullResponse();
    void catalogSourceDiskLoad_data();
    void catalogSourceDiskLoad();
    void steamidraDlcLookupSettles_data();
    void steamidraDlcLookupSettles();
    void installedGameDlc();
    void cachedAddonSelection();
    void missingInstallLink();
    void reusedInstallJob_data();
    void reusedInstallJob();
    void ownedInstallGuards();
    void cliLaunchUsesLibraryStore();
    void cliInstallUsesActiveJob();
    void facadeServiceSignals();
    void catalogSourceResults();
    void facadeHooks();
    void moveJobResult_data();
    void moveJobResult();
    void shutdownIsIdempotent();
    void shutdownAfterDataClear();
};
