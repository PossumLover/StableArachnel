#pragma once

#include <QObject>
#include <QProcessEnvironment>
#include <QString>
#include <QVariantList>
#include <QVector>

class QNetworkAccessManager;
class QNetworkReply;
class QProcess;
class QTimer;

namespace arachnel::core {

struct ArtituxCheck {
    QString name;
    QString status;
    QString detail;
};

/** Path of the installed Artitux wrapper, or empty when it is not installed. */
QString findArtituxWrapper();

/** Parse the output of `artitux --check`; versionOut receives the header version. */
QVector<ArtituxCheck> parseArtituxChecks(const QString& output, QString* versionOut = nullptr);

QVariantList artituxChecksToVariantList(const QVector<ArtituxCheck>& checks);

/**
 * Installs, checks and runs Artitux (https://github.com/Lumice/artitux) on Linux.
 * Artitux is a separate AGPL-3.0 program; Sprout only invokes its own wrapper.
 */
class ArtituxService : public QObject
{
    Q_OBJECT

    Q_PROPERTY(bool available READ available NOTIFY changed)
    Q_PROPERTY(QString wrapperPath READ wrapperPath NOTIFY changed)
    Q_PROPERTY(QString version READ version NOTIFY changed)
    Q_PROPERTY(QString targetVersion READ targetVersion CONSTANT)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString action READ action NOTIFY changed)
    Q_PROPERTY(QString statusText READ statusText NOTIFY changed)
    Q_PROPERTY(QString errorText READ errorText NOTIFY changed)
    Q_PROPERTY(QVariantList checks READ checks NOTIFY changed)
    Q_PROPERTY(bool checked READ checked NOTIFY changed)
    Q_PROPERTY(bool ready READ ready NOTIFY changed)
    Q_PROPERTY(bool sysrootRecommended READ sysrootRecommended NOTIFY changed)
    Q_PROPERTY(QString report READ report NOTIFY changed)
    Q_PROPERTY(QString kernelModuleState READ kernelModuleState NOTIFY changed)

public:
    explicit ArtituxService(QObject* parent = nullptr);

    bool available() const { return !m_wrapperPath.isEmpty(); }
    QString wrapperPath() const { return m_wrapperPath; }
    QString version() const { return m_version; }
    QString targetVersion() const;
    bool busy() const { return m_busy; }
    QString action() const { return m_action; }
    QString statusText() const { return m_statusText; }
    QString errorText() const { return m_errorText; }
    QVariantList checks() const { return m_checksVariant; }
    bool checked() const { return m_checked; }
    bool ready() const { return m_ready; }
    bool sysrootRecommended() const { return m_sysrootRecommended; }
    QString report() const { return m_report; }
    QString kernelModuleState() const { return m_kernelModuleState; }

    Q_INVOKABLE void refresh();
    Q_INVOKABLE void installOrUpdate();
    Q_INVOKABLE void generateSysroot();
    Q_INVOKABLE void installKernelModule();
    Q_INVOKABLE void removeKernelModule();
    Q_INVOKABLE void cancel();

signals:
    void changed();

private:
    bool beginAction(const QString& action, const QString& status);
    void endAction();
    void startProcess(const QString& program, const QStringList& arguments,
                      const QProcessEnvironment& environment, const QString& action,
                      const QString& status, int timeoutMs);
    void onProcessReadyRead();
    void onProcessFinished(int exitCode, bool normalExit);
    void onProcessError(int error);
    void onTimeout();
    void finishCheck(int exitCode, bool ok);
    void finishInstall(int exitCode, bool ok);
    void finishSysroot(int exitCode, bool ok);
    void finishKmod(int exitCode, bool ok);
    void onInstallerDownloaded(QNetworkReply* reply);
    void updateKernelModuleState();
    void startKmodDownload(const QString& action, const QString& status);
    void downloadNextKmodFile();
    void onKmodFileDownloaded(QNetworkReply* reply, const QString& relativePath,
                              const QString& expectedSha256);
    void startKmodProcess();
    void failAction(const QString& status);
    void updateChecks(const QString& output);

    QString m_wrapperPath;
    QString m_version;
    QString m_action;
    QString m_statusText;
    QString m_errorText;
    QString m_report;
    QString m_processOutput;
    QString m_installerPath;
    QVariantList m_checksVariant;
    QString m_kernelModuleState = QStringLiteral("missing");
    bool m_checked = false;
    bool m_ready = false;
    bool m_sysrootRecommended = false;
    bool m_busy = false;
    bool m_cancelRequested = false;
    bool m_timedOut = false;
    bool m_kmodPrivileged = false;
    int m_kmodIndex = -1;

    QProcess* m_process = nullptr;
    QNetworkAccessManager* m_network = nullptr;
    QNetworkReply* m_reply = nullptr;
    QNetworkReply* m_kmodReply = nullptr;
    QTimer* m_timeout = nullptr;
};

} // namespace arachnel::core
