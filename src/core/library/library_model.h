#pragma once

#include "install_kind.h"
#include "uc_eos_config.h"
#include "uc_photon_config.h"

#include <QAbstractListModel>
#include <QString>
#include <QVariantMap>
#include <QVector>

namespace arachnel::core {

struct InstalledComponent {
    QString id;
    QString title;
    QString uploadDate;
    bool installed = false;
    /** Unlock for the game (steamidra lua). Off keeps files on disk. */
    bool enabled = true;
};

struct GameLaunchOption {
    QString id;
    QString title;
    QString executable;
    QString workingDirectory;
    QStringList arguments;
    QString type;
    bool isDefault = false;
};

/**
 * Crosses the plugin DLL boundary by const reference (launchInfo, detectUpdate,
 * applySelectedDlc, updateMayBreakDlc, launchOptions). Plugins built against an
 * older SDK read members at the offsets they were compiled with, so the layout up
 * to `launchOptions` is frozen: append new host-only fields at the end, never in
 * the middle. plugin_host.cpp static_asserts the frozen prefix.
 */
struct LibraryGame {
    QString id;
    QString title;
    QString coverUrl;
    QString sourceId;
    QString sourceName;
    QString version;
    QString installPath;
    QString description;
    QString genres;
    QString sizeLabel;
    InstallKind installKind = InstallKind::PortableArchive;
    bool hasUpdate = false;
    bool autoUpdate = true;
    QString uploadDate;
    QString magnetUri;
    QString downloadPath;
    QString libraryId;
    QString lastPlayedAt;
    QString launchArgs;
    QString executableOverride;
    QString protonId;
    QString steamAppId;
    QVector<InstalledComponent> components;
    QString selectedLaunchOptionId;
    QVector<GameLaunchOption> launchOptions;
    // ---- end of the plugin-visible layout; host-only fields below ----
    QString playStatus;
    qint64 playtimeMs = 0;
    qint64 lastSessionMs = 0;
    /** Optional [EOS] settings for the bundled UC-ONLINE2 plugin. */
    UcEosConfig ucEosConfig;
    /** Optional Photon settings for the bundled photon_universal plugin. */
    UcPhotonConfig ucPhotonConfig;
    /** Artitux override: empty follows the global setting, else "on" / "off". */
    QString artituxMode;
    /** Catalog marks the game with the DRM token (Denuvo/Artifact style releases). */
    bool drmFlagged = false;
    bool forceVrFloor = false;
};

class LibraryModel : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    enum Role {
        GameIdRole = Qt::UserRole + 1,
        TitleRole,
        CoverUrlRole,
        SourceIdRole,
        SourceNameRole,
        VersionRole,
        InstallPathRole,
        DescriptionRole,
        GenresRole,
        SizeLabelRole,
        InstallKindRole,
        InstallKindLabelRole,
        HasUpdateRole,
        UploadDateRole,
        DownloadPathRole,
        LibraryIdRole,
        ComponentCountRole,
        InstalledComponentCountRole,
        PlaytimeMsRole,
        LastPlayedAtRole,
        PlayStatusRole,
    };
    Q_ENUM(Role)

    explicit LibraryModel(QObject* parent = nullptr);

    int rowCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    int count() const { return m_games.size(); }

    void setGames(QVector<LibraryGame> games);
    /** Prefer dataChanged over reset when ids/order match; falls back to setGames. */
    void setGamesIncremental(QVector<LibraryGame> games);
    // Surgical update — avoids beginResetModel() which can crash QML mid-click.
    bool replaceGame(const LibraryGame& game);
    const LibraryGame* gameById(const QString& id) const;
    Q_INVOKABLE QVariantMap gameAt(int row) const;
    Q_INVOKABLE QVariantMap mostRecentGame() const;
    Q_INVOKABLE QVariantMap gameInfo(const QString& id) const;
    Q_INVOKABLE int updateCount() const;

signals:
    void countChanged();
    void libraryChanged();

private:
    QVariantMap toMap(const LibraryGame& game) const;

    QVector<LibraryGame> m_games;
};

} // namespace arachnel::core
