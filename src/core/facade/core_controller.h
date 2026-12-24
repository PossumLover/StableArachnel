#pragma once

#include "catalog_model.h"
#include "job_model.h"
#include "job_store.h"
#include "library_store.h"
#include "library_model.h"
#include "library_view_model.h"
#include "notification_model.h"
#include "settings_store.h"
#include "social_controller.h"
#include "source_plugin_model.h"
#include "app_updater.h"
#include "artitux_service.h"
#include "plugin_catalog_service.h"

#include <QObject>
#include <QFuture>
#include <QHash>
#include <QMutex>
#include <QReadWriteLock>
#include <QSet>
#include <QUrl>
#include <QVariant>
#include <QVector>
#include <functional>
#include <memory>
#include <optional>

class QTimer;
class QQmlEngine;
class QJSEngine;

class CoreFlowTests;

namespace arachnel::core {

struct InstallContext;
struct GameMoveWork;
class ISourcePlugin;

class CatalogController;
class CatalogCoverCoordinator;
class CoverImageCache;
class FriendsModel;
class GameMetadataService;
class HttpDownloadSession;
class JobOrchestrator;
class InstallKindProbeService;
class InstallAnalyzer;
class InstallSessionService;
class LibraryController;
class CatalogFacade;
class InstallFacade;
class LibraryFacade;
class LibraryMaintenanceService;
class GameUpdateService;
class LaunchController;
class PluginHost;
class ProtonManager;
class SteamlessService;
class TorrentSession;
class TorBoxCacheService;

/** QML singleton façade (`Arachnel.Core`). Bodies live in domain TUs. */
class CoreController : public QObject
{
    Q_OBJECT
    Q_PROPERTY(LibraryModel* library READ library CONSTANT)
    Q_PROPERTY(LibraryViewModel* libraryView READ libraryView CONSTANT)
    Q_PROPERTY(SourcePluginModel* sources READ sources CONSTANT)
    Q_PROPERTY(CatalogModel* catalog READ catalog CONSTANT)
    Q_PROPERTY(JobModel* jobs READ jobs CONSTANT)
    Q_PROPERTY(NotificationModel* notifications READ notifications CONSTANT)
    Q_PROPERTY(SettingsStore* settings READ settings CONSTANT)
    Q_PROPERTY(QString userNotice READ userNotice NOTIFY userNoticeChanged)
    Q_PROPERTY(int userNoticeSerial READ userNoticeSerial NOTIFY userNoticeChanged)
    Q_PROPERTY(int pluginCount READ pluginCount NOTIFY pluginsChanged)
    Q_PROPERTY(QString pluginsUserDir READ pluginsUserDir CONSTANT)
    Q_PROPERTY(QString pluginsBundleDir READ pluginsBundleDir CONSTANT)
    Q_PROPERTY(QString lastPluginError READ lastPluginError NOTIFY lastPluginErrorChanged)
    Q_PROPERTY(bool pluginInstallBusy READ pluginInstallBusy NOTIFY pluginInstallBusyChanged)
    Q_PROPERTY(bool pluginRemoveBusy READ pluginRemoveBusy NOTIFY pluginRemoveBusyChanged)
    Q_PROPERTY(bool pluginAutoUpdating READ pluginAutoUpdating NOTIFY pluginAutoUpdatingChanged)
    Q_PROPERTY(bool gamingMode READ gamingMode CONSTANT)
    Q_PROPERTY(bool protonDownloadInProgress READ protonDownloadInProgress NOTIFY protonDownloadChanged)
    Q_PROPERTY(int protonDownloadProgress READ protonDownloadProgress NOTIFY protonDownloadChanged)
    Q_PROPERTY(QString protonDownloadStatus READ protonDownloadStatus NOTIFY protonDownloadChanged)
    Q_PROPERTY(QString protonLatestRelease READ protonLatestRelease NOTIFY protonLatestReleaseChanged)
    Q_PROPERTY(bool protonReady READ protonReady NOTIFY protonStateChanged)
    Q_PROPERTY(QString protonVersion READ protonVersion NOTIFY protonStateChanged)
    Q_PROPERTY(QVariantList availableProtons READ availableProtons NOTIFY availableProtonsChanged)
    Q_PROPERTY(AppUpdater* appUpdater READ appUpdater CONSTANT)
    Q_PROPERTY(ArtituxService* artitux READ artitux CONSTANT)
    Q_PROPERTY(PluginCatalogService* pluginCatalog READ pluginCatalog CONSTANT)
    Q_PROPERTY(QObject* social READ social CONSTANT)
    Q_PROPERTY(QString pendingDeepLinkGameId READ pendingDeepLinkGameId NOTIFY pendingDeepLinkChanged)

public:
    ~CoreController() override;
    static CoreController* create(QQmlEngine*, QJSEngine*);
    static CoreController& instance();
    static void setCrashReporterMode(bool);

    CatalogFacade* catalogFacade() const { return m_catalogFacade; }
    InstallFacade* installFacade() const { return m_installFacade; }
    LibraryFacade* libraryFacade() const { return m_libraryFacade; }
    LibraryModel* library() { return &m_library; }
    LibraryViewModel* libraryView() { return &m_libraryView; }
    SourcePluginModel* sources() { return &m_sources; }
    CatalogModel* catalog() { return &m_catalog; }
    JobModel* jobs() { return &m_jobs; }
    NotificationModel* notifications() { return &m_notifications; }
    SettingsStore* settings() { return &m_settings; }
    AppUpdater* appUpdater() { return m_appUpdater; }
    ArtituxService* artitux() { return m_artituxService; }
    PluginCatalogService* pluginCatalog() { return m_pluginCatalog; }
    QObject* social() { return m_socialController; }

    QString userNotice() const { return m_userNotice; }
    int userNoticeSerial() const { return m_userNoticeSerial; }
    int pluginCount() const;
    QString pluginsUserDir() const;
    QString pluginsBundleDir() const;
    QString lastPluginError() const { return m_lastPluginError; }
    bool pluginInstallBusy() const { return m_pluginInstallBusy; }
    bool pluginRemoveBusy() const { return m_pluginRemoveBusy; }
    bool pluginAutoUpdating() const { return m_autoUpdatingOfficialPlugins; }
    /** True once the window was closed and the process is on its way out. */
    bool quitRequested() const { return m_quitRequested; }
    bool gamingMode() const;
    bool protonDownloadInProgress() const;
    int protonDownloadProgress() const;
    QString protonDownloadStatus() const;
    QString protonLatestRelease() const;
    bool protonReady() const;
    QString protonVersion() const;
    QVariantList availableProtons() const;

    QString pendingDeepLinkGameId() const;

#include "core_controller_api.h"

signals:
    void userNoticeChanged();
    void pendingDeepLinkChanged();
    void deepLinkRequested(const QString& gameId);
    void activationRequested();
    void pluginsChanged();
    void lastPluginErrorChanged();
    void pluginInstallBusyChanged();
    void pluginRemoveBusyChanged();
    void pluginAutoUpdatingChanged();
    void protonDownloadChanged();
    void protonLatestReleaseChanged();
    void protonStateChanged();
    void availableProtonsChanged();

private:
    friend class ::CoreFlowTests;
#include "core_controller_p.h"
};

void registerCoreTypes();

} // namespace arachnel::core
