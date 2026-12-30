#pragma once

#include "catalog_types.h"
#include "library_model.h"
#include "storage_library.h"
#include <QSet>

#include <QHash>
#include <QStringList>
#include <QVariantMap>
#include <functional>
#include <memory>

namespace arachnel::core {

class CatalogModel;
class GameMetadataService;
class JobStore;
class LibraryStore;
class PluginHost;
class SettingsStore;
struct JobEntry;

/** A game folder move, carried out off the UI thread by the moveGameAsync hook. */
struct GameMoveWork {
    QString gameId;
    QString title;
    QString coverUrl;
    QString sourceId;
    QString fromPath;
    QString toPath;
    QString sourceLibraryId;
    QString targetLibraryId;
};

class LibraryController
{
public:
    struct Hooks {
        std::function<void()> syncLibrary;
        std::function<void(const QString&)> removeJobs;
        std::function<void(const QString&)> notice;
        /** Delete game folders off the UI thread. Paths are unique; title for notices. */
        std::function<void(const QStringList& paths, const QString& title)> deleteGameFilesAsync;
        /** Cross-drive copy/move off the UI thread with Downloads progress. */
        std::function<void(const GameMoveWork&)> moveGameAsync;
        std::function<const CatalogEntry*(const QString&)> findCatalogEntry;
        std::function<const JobEntry*(const QString&)> findLatestJob;
        std::function<QString(const QString&)> sourceWebsiteFor;
        std::function<InstallKind(const QString&, const QString&)> detectInstallKind;
        std::function<bool(const QString&)> gameInUse;
    };

    LibraryController(LibraryModel* library, CatalogModel* catalog, LibraryStore* store,
                      JobStore* jobs, SettingsStore* settings, PluginHost* plugins,
                      GameMetadataService* metadata, Hooks hooks);

    bool isEntryPlayable(const QString& entryId) const;
    bool isEntryDownloadComplete(const QString& entryId) const;
    bool entryDownloadFilesExist(const QString& entryId) const;
    QVariantMap entryDetails(const QString& entryId) const;
    void invalidateInstallProbe(const QString& entryId) { m_fsProbe.remove(entryId); }
    void setGameAutoUpdate(const QString& entryId, bool enabled);
    void setGameForceVrFloor(const QString& entryId, bool enabled);
    void setGameLaunchArgs(const QString& entryId, const QString& args);
    void setGameExecutableOverride(const QString& entryId, const QString& path);
    void setGameProtonId(const QString& entryId, const QString& protonId);
    /** Artitux override: empty inherits the global setting, else "on" or "off". */
    void setGameArtituxMode(const QString& entryId, const QString& mode);
    void setGameOnlineFixEnabled(const QString& entryId, bool enabled);
    void setGameSteamOverlayForced(const QString& entryId, bool forced);
    /** Store optional [EOS] plugin settings and update the active UC-ONLINE2 ini live. */
    bool setGameUcEosConfig(const QString& entryId, const UcEosConfig& config);
    /** Store optional Photon plugin settings and update the active UC-ONLINE2 ini live. */
    bool setGameUcPhotonConfig(const QString& entryId, const UcPhotonConfig& config);
    /// Replace the game's Online Fix with SteamFix (Online Fix files are backed up).
    void switchGameToSteamFix(const QString& entryId);
    /** Unsteam: the second Steam compatibility layer. Installs the payload on first use. */
    void setGameUnsteamEnabled(const QString& entryId, bool enabled);
    void setGameAddonEnabled(const QString& entryId, const QString& addonId, bool enabled);
    /** Mark selected owns_download DLC as installed when the flag was left false. */
    void healInstalledAddons(const QString& entryId);
    void removeGame(const QString& gameId, bool deleteFiles);
    void removeEntry(const QString& entryId, bool deleteFiles);
    void moveGame(const QString& gameId, const QString& targetLibraryId);
    /** Apply library paths after a successful async filesystem move. */
    void finalizeMovedGame(const QString& gameId, const QString& targetLibraryId,
                           const QString& fromPath, const QString& toPath);
    QVariantList gamesOnLibrary(const QString& libraryId) const;
    /** Remove a storage drive. If games remain and force is false, returns false.
     *  With force, reassigns games to another drive (no file moves) then removes the drive. */
    bool removeStorageLibrary(const QString& libraryId, bool force);
    /** Scan storage roots for on-disk installs missing from library.json. Returns newly added count. */
    int scanInstalledGames();
    /** Filesystem-only discovery (safe off the UI thread). */
    struct ScanCandidate {
        QString id;
        QString folderName;
        QString installPath;
        QString executable;
        QString libraryId;
        QString sourceId;
        bool sourceIdFromMarker = false;
        bool versionFromMarker = false;
        QString version;
        QString uploadDate;
    };
    struct ScanReport {
        int skipped = 0;
        int inaccessible = 0;
        int scanned = 0;
        int unavailable = 0;
    };
    struct ScanInput {
        QVector<StorageLibrary> libraries;
        QSet<QString> knownIds;
        QSet<QString> knownPaths;
        std::shared_ptr<ScanReport> report;
    };
    /** Reserve discovery until the snapshot is released. A null report means busy. */
    ScanInput scanInput();
    static QVector<ScanCandidate> discoverInstallCandidates(const ScanInput& input);
    /** Apply discover results on the UI thread (catalog hooks / store). */
    int commitScanCandidates(const QVector<ScanCandidate>& candidates, ScanReport* report = nullptr);

    /** Recheck after cancellation, once the old library record is gone. */
    bool canWipePaths(const QStringList& paths) const;

private:
    void sync() const;
    void stampKnownInstalls();
    void applyCatalogToRecoveredGame(LibraryGame& game, const ScanCandidate& c,
                                     const CatalogEntry& entry) const;
    /** Of `paths`, those an uninstall of `gameId` must not wipe (shared or library folders). */
    QStringList pathsHoldingOtherData(const QString& gameId, const QStringList& paths) const;

    /** Cached results of the expensive per-install disk probes (see entryDetails). */
    struct FsProbe {
        QString key;
        qint64 atMs = 0;
        QVariantMap fixInfo;
        QVariantMap unsteamInfo;
        QVariantMap steamlessInfo;
        QString defaultExe;
    };
    struct ExeProbe {
        qint64 atMs = 0;
        bool found = false;
    };
    const FsProbe& fsProbeFor(const QString& entryId, const QString& installPath,
                              const LibraryGame* game) const;
    struct PluginExecutable {
        QString path;
        bool hasOptions = false;
    };
    QString computeDefaultExecutable(const LibraryGame& game) const;
    PluginExecutable pluginExecutableFor(const LibraryGame& game) const;
    static QString persistedExecutableFor(const LibraryGame& game);
    static QString markerExecutableFor(const LibraryGame& game);
    bool hasGameExecutableCached(const QString& installPath) const;

    static void mergeCatalogDetails(QVariantMap& info, const QVariantMap& catalogInfo);
    void fillCachedMetadata(QVariantMap& info) const;
    void addStoreLinks(QVariantMap& info) const;
    void addCatalogFeatures(QVariantMap& info, const QString& entryId) const;
    void addInstallDetails(QVariantMap& info, const QString& entryId) const;

    std::weak_ptr<ScanReport> m_activeScan;
    mutable QHash<QString, FsProbe> m_fsProbe;
    mutable QHash<QString, ExeProbe> m_exeProbe;
    LibraryModel* m_library;
    CatalogModel* m_catalog;
    LibraryStore* m_store;
    JobStore* m_jobs;
    SettingsStore* m_settings;
    PluginHost* m_plugins;
    GameMetadataService* m_metadata;
    Hooks m_hooks;
};

} // namespace arachnel::core
