#include "artitux_service.h"

#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QProcess>
#include <QTimer>

#if defined(Q_OS_LINUX)
#include <signal.h>
#endif

namespace arachnel::core {

namespace {

constexpr int kCheckTimeoutMs = 45000;
constexpr int kSysrootTimeoutMs = 1800000;
constexpr int kOutputTailLines = 10;
constexpr int kStatusLineMaxChars = 200;

QString outputTail(const QString& output)
{
    const QStringList lines = output.split(QLatin1Char('\n'));
    QStringList tail;
    for (int i = lines.size() - 1; i >= 0 && tail.size() < kOutputTailLines; --i) {
        const QString line = lines.at(i).trimmed();
        if (!line.isEmpty())
            tail.prepend(line);
    }
    return tail.join(QLatin1Char('\n')).right(2000);
}

QString lastOutputLine(const QString& output)
{
    // Bound work per notification regardless of the size of the saved report.
    const auto tail = QStringView(output).right(2 * kStatusLineMaxChars).trimmed();
    return tail.sliced(tail.lastIndexOf(QLatin1Char('\n')) + 1).trimmed()
        .right(kStatusLineMaxChars).toString();
}

} // namespace

ArtituxService::ArtituxService(QObject* parent)
    : QObject(parent)
{
    m_process = new QProcess(this);
#if defined(Q_OS_LINUX)
    m_process->setUnixProcessParameters(QProcess::UnixProcessFlag::CreateNewSession);
#endif
    m_process->setProcessChannelMode(QProcess::MergedChannels);
    m_network = new QNetworkAccessManager(this);
    m_timeout = new QTimer(this);
    m_timeout->setSingleShot(true);

    connect(m_process, &QProcess::started, this, [this] {
        if (m_cancelRequested || m_timedOut)
            stopUserProcess();
        else if (m_action != Action::Check && !moduleAction())
            clearChecks();
    });
    connect(m_process, &QProcess::readyReadStandardOutput, this, &ArtituxService::onProcessReadyRead);
    connect(m_process, &QProcess::finished, this,
            [this](int exitCode, QProcess::ExitStatus exitStatus) {
                onProcessFinished(exitCode, exitStatus == QProcess::NormalExit);
            });
    connect(m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (busy() && error == QProcess::FailedToStart)
            failAction(tr("Could not start %1.").arg(m_process->program()), m_process->errorString());
    });
    connect(m_timeout, &QTimer::timeout, this, [this] {
        m_timedOut = true;
        if (m_reply)
            m_reply->abort();
        else
            stopUserProcess();
    });
    updateKernelModuleState();
}

QString ArtituxService::action() const
{
    switch (m_action) {
    case Action::Check: return QStringLiteral("check");
    case Action::Install: return QStringLiteral("install");
    case Action::Sysroot: return QStringLiteral("sysroot");
    case Action::ModuleInstall: return QStringLiteral("kmod-install");
    case Action::ModuleRemove: return QStringLiteral("kmod-remove");
    case Action::Idle: return {};
    }
    return {};
}

bool ArtituxService::moduleAction() const
{
    return m_action == Action::ModuleInstall || m_action == Action::ModuleRemove;
}

bool ArtituxService::cancellable() const
{
    return busy() && (!moduleAction() || m_reply);
}

bool ArtituxService::beginAction(Action action, const QString& status)
{
    if (busy())
        return false;
    m_action = action;
    m_statusText = status;
    m_errorText.clear();
    m_processOutput.clear();
    m_cancelRequested = false;
    m_timedOut = false;
    return true;
}

void ArtituxService::endAction()
{
    m_timeout->stop();
    m_sources.clear();
    m_action = Action::Idle;
    emit changed();
}

void ArtituxService::failAction(const QString& status, const QString& detail)
{
    m_statusText = status;
    m_errorText = detail.isEmpty() ? outputTail(m_processOutput) : detail;
    endAction();
}

void ArtituxService::startProcess(const QString& program, const QStringList& arguments,
                                  int timeoutMs, const QProcessEnvironment& environment)
{
    m_process->setProcessEnvironment(environment);
    m_timeout->stop();
    if (timeoutMs > 0)
        m_timeout->start(timeoutMs);
    m_process->start(program, arguments);
    emit changed();
}

void ArtituxService::refresh()
{
    if (!beginAction(Action::Check, tr("Checking Artitux requirements…")))
        return;
    updateKernelModuleState();
    m_wrapperPath = findArtituxWrapper();
    if (!available()) {
        clearChecks();
        m_statusText = tr("Artitux is not installed.");
        endAction();
        return;
    }
    startProcess(m_wrapperPath, {QStringLiteral("--check")}, kCheckTimeoutMs);
}

void ArtituxService::generateSysroot()
{
    if (busy())
        return;
    m_wrapperPath = findArtituxWrapper();
    if (!available()) {
        refresh();
        return;
    }
    beginAction(Action::Sysroot, tr("Building Artitux sysroot (downloads and verifies packages)…"));
    startProcess(m_wrapperPath, {QStringLiteral("--sysroot")}, kSysrootTimeoutMs);
}

void ArtituxService::cancel()
{
    if (!cancellable())
        return;
    m_cancelRequested = true;
    if (m_reply)
        m_reply->abort();
    else
        stopUserProcess();
}

void ArtituxService::stopUserProcess()
{
    if (moduleAction() || m_process->state() != QProcess::Running)
        return;
#if defined(Q_OS_LINUX)
    // CreateNewSession makes the child the leader of its own process group.
    const auto pid = m_process->processId();
    if (pid > 1 && ::kill(-static_cast<pid_t>(pid), SIGKILL) == 0)
        return;
#endif
    m_process->kill();
}

void ArtituxService::onProcessReadyRead()
{
    if (!busy())
        return;
    m_processOutput += QString::fromUtf8(m_process->readAllStandardOutput());
    if (m_processOutput.size() > 512 * 1024)
        m_processOutput = m_processOutput.right(512 * 1024);
    if (m_action != Action::Check) {
        const QString line = lastOutputLine(m_processOutput);
        if (!line.isEmpty() && line != m_statusText) {
            m_statusText = line;
            emit changed();
        }
    }
}

void ArtituxService::onProcessFinished(int exitCode, bool normalExit)
{
    if (!busy())
        return;
    m_timeout->stop();
    m_processOutput += QString::fromUtf8(m_process->readAllStandardOutput());
    const bool module = moduleAction();
    if (module) {
        const auto previous = m_kernelModuleState;
        updateKernelModuleState();
        if (previous != m_kernelModuleState)
            clearChecks();
    }
    if (m_cancelRequested) {
        m_statusText = tr("Cancelled.");
        endAction();
    } else if (m_timedOut) {
        failAction(tr("Artitux operation timed out."));
    } else if (m_action == Action::Check) {
        finishCheck(exitCode, normalExit);
    } else if (!normalExit || exitCode != 0) {
        if (module && (!normalExit || exitCode == 124 || exitCode == 137)) {
            clearChecks();
            failAction(tr("Kernel module operation interrupted. Check DKMS status before retrying."));
        } else if (module && exitCode == 126)
            failAction(tr("Administrator authentication was dismissed."));
        else if (module && normalExit && exitCode == 127)
            failAction(tr("Could not start the administrator command."));
        else
            failAction(tr("Artitux operation failed (exit code %1).").arg(exitCode));
    } else {
        clearChecks();
        emit operationSucceeded(action());
        // Transition directly to the check without publishing a stale idle state.
        if (module && findArtituxWrapper().isEmpty()) {
            m_wrapperPath.clear();
            m_statusText = m_action == Action::ModuleRemove ? tr("Artitux kernel module removed.")
                                                           : tr("Artitux kernel module installed.");
            endAction();
            return;
        }
        m_action = Action::Idle;
        refresh();
    }
}

} // namespace arachnel::core
