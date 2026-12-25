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
    Q_PROPERTY(bool cancellable READ cancellable NOTIFY changed)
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
    bool busy() const { return m_action != Action::Idle; }
    QString action() const;
    bool cancellable() const;
    Q_INVOKABLE bool requested(const QString& mode, bool flagged, bool enabled) const;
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
    void operationSucceeded(const QString& action);

private:
    enum class Action { Idle, Check, Install, Sysroot, ModuleInstall, ModuleRemove };
    bool beginAction(Action action, const QString& status);
    bool moduleAction() const;
    void stopUserProcess();
    void endAction();
    void failAction(const QString& status, const QString& detail = {});
    void startProcess(const QString& program, const QStringList& arguments, int timeoutMs,
                      const QProcessEnvironment& environment = QProcessEnvironment::systemEnvironment());
    void onProcessReadyRead();
    void onProcessFinished(int exitCode, bool normalExit);
    void clearChecks();
    void finishCheck(int exitCode, bool normalExit);
    void updateKernelModuleState();
    void startKmodProcess(const QString& staging);
    void downloadNextFile();
    void onDownloaded(QNetworkReply* reply);
    void startInstaller(const QByteArray& script);

    Action m_action = Action::Idle;
    QString m_wrapperPath;
    QString m_version;
    QString m_statusText;
    QString m_errorText;
    QString m_report;
    QString m_processOutput;
    QVariantList m_checksVariant;
    QString m_kernelModuleState = QStringLiteral("missing");
    bool m_checked = false;
    bool m_ready = false;
    bool m_sysrootRecommended = false;
    bool m_cancelRequested = false;
    bool m_timedOut = false;
    QList<QByteArray> m_sources;

    QProcess* m_process = nullptr;
    QNetworkAccessManager* m_network = nullptr;
    QNetworkReply* m_reply = nullptr;
    QTimer* m_timeout = nullptr;
};

} // namespace arachnel::core
