#include "artitux_service.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>

#include <algorithm>

namespace arachnel::core {

namespace {

constexpr int kCheckTimeoutMs = 45000;
constexpr int kInstallTimeoutMs = 180000;
constexpr int kSysrootTimeoutMs = 1800000;
constexpr int kKmodTimeoutMs = 600000;
constexpr int kDownloadTimeoutMs = 60000;
constexpr int kOutputTailLines = 10;
constexpr int kStatusLineMaxChars = 200;

struct KmodSourceFile {
    const char* path;
    const char* sha256;
};

const QVector<KmodSourceFile>& kmodSourceFiles()
{
    static const QVector<KmodSourceFile> files = {
        {"artitux_kmod.h",
         "42c1098dd692ec4d0e01921733e5f28d464288ef725500a943a2944c873ac509"},
        {"main.c",
         "2a5bdc6ad0fdcec15c42ee6153f2ce16e697dd0e6fab3854283afb6af4e37ef5"},
        {"Makefile",
         "9c40d40b8154eec1287eb392796f8db5cc2c49ead28a116075415586085f614c"},
        {"dkms.conf",
         "03bd6393b989dbfbe043eee8bcaad3ffa3da1690c59a001e8c1617831227d5a4"},
        {"install-dkms.sh",
         "70ebe890a7893df629f511164789822749208f5c0c8948dcc01d31d846b15198"},
        {"modules-load.d/artitux.conf",
         "920c0316c85382fdce61f689adefcfe8f2c0dc3b37a9073c4b49701a04af655c"},
    };
    return files;
}

QString artituxTag()
{
    return QStringLiteral("v1.1.10");
}

QString artituxVersion()
{
    return QStringLiteral("1.1.10");
}

QString artituxInstallerUrl()
{
    return QStringLiteral("https://raw.githubusercontent.com/Lumice/artitux/v1.1.10/install.sh");
}

QString kmodRawBaseUrl()
{
    return QStringLiteral("https://raw.githubusercontent.com/Lumice/artitux/v1.1.10/kmod/");
}

QString kmodSourceDir()
{
    const QString appData = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return QDir(appData).filePath(QStringLiteral("artitux/kmod-%1").arg(artituxTag()));
}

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
    const QStringList lines = output.split(QLatin1Char('\n'));
    for (int i = lines.size() - 1; i >= 0; --i) {
        const QString line = lines.at(i).trimmed();
        if (!line.isEmpty())
            return line.right(kStatusLineMaxChars);
    }
    return {};
}

QString installerScriptPath()
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dir);
    return QDir(dir).filePath(QStringLiteral("artitux-install-%1.sh").arg(artituxVersion()));
}

} // namespace

QString findArtituxWrapper()
{
#if defined(Q_OS_LINUX)
    const QString overridePath = qEnvironmentVariable("SPROUT_ARTITUX_WRAPPER").trimmed();
    const QStringList candidates = {
        overridePath,
        QDir::homePath() + QStringLiteral("/.local/bin/artitux"),
        QStringLiteral("/usr/local/bin/artitux"),
        QStringLiteral("/usr/bin/artitux"),
    };
    for (const QString& candidate : candidates) {
        if (candidate.isEmpty())
            continue;
        const QFileInfo info(candidate);
        if (info.isFile() && info.isExecutable())
            return info.absoluteFilePath();
    }
    const QString onPath = QStandardPaths::findExecutable(QStringLiteral("artitux"));
    return onPath.isEmpty() ? QString() : QFileInfo(onPath).absoluteFilePath();
#else
    return {};
#endif
}

QVector<ArtituxCheck> parseArtituxChecks(const QString& output, QString* versionOut)
{
    if (versionOut)
        versionOut->clear();
    static const QRegularExpression lineRe(
        QStringLiteral("^\\s+(\\S+)\\s+(ok|FAIL|info|unknown|history)\\s+(.*)$"));
    QVector<ArtituxCheck> checks;
    for (QString line : output.split(QLatin1Char('\n'))) {
        if (line.endsWith(QLatin1Char('\r')))
            line.chop(1);
        if (line.startsWith(QStringLiteral("artitux "))) {
            if (versionOut && versionOut->isEmpty()) {
                const QStringList parts = line.trimmed().split(QLatin1Char(' '), Qt::SkipEmptyParts);
                if (parts.size() >= 2)
                    *versionOut = parts.at(1);
            }
            continue;
        }
        const QRegularExpressionMatch match = lineRe.match(line);
        if (!match.hasMatch())
            continue;
        checks.append({match.captured(1), match.captured(2), match.captured(3).trimmed()});
    }
    return checks;
}

QVariantList artituxChecksToVariantList(const QVector<ArtituxCheck>& checks)
{
    QVariantList list;
    list.reserve(checks.size());
    for (const ArtituxCheck& check : checks) {
        list.append(QVariantMap{
            {QStringLiteral("name"), check.name},
            {QStringLiteral("status"), check.status},
            {QStringLiteral("detail"), check.detail},
        });
    }
    return list;
}

ArtituxService::ArtituxService(QObject* parent)
    : QObject(parent)
{
    m_process = new QProcess(this);
    m_process->setProcessChannelMode(QProcess::MergedChannels);
    m_network = new QNetworkAccessManager(this);
    m_timeout = new QTimer(this);
    m_timeout->setSingleShot(true);

    connect(m_process, &QProcess::readyReadStandardOutput, this, &ArtituxService::onProcessReadyRead);
    connect(m_process, &QProcess::finished, this,
            [this](int exitCode, QProcess::ExitStatus exitStatus) {
                onProcessFinished(exitCode, exitStatus == QProcess::NormalExit);
            });
    connect(m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        onProcessError(static_cast<int>(error));
    });
    connect(m_timeout, &QTimer::timeout, this, &ArtituxService::onTimeout);
    updateKernelModuleState();
}

QString ArtituxService::targetVersion() const
{
    return artituxVersion();
}

bool ArtituxService::beginAction(const QString& action, const QString& status)
{
    if (m_busy)
        return false;
    m_busy = true;
    m_action = action;
    m_statusText = status;
    m_errorText.clear();
    m_processOutput.clear();
    m_cancelRequested = false;
    m_timedOut = false;
    m_kmodPrivileged = false;
    m_kmodIndex = -1;
    emit changed();
    return true;
}

void ArtituxService::endAction()
{
    if (!m_busy)
        return;
    m_busy = false;
    m_action.clear();
    m_cancelRequested = false;
    m_timedOut = false;
    m_kmodPrivileged = false;
    m_kmodIndex = -1;
    m_timeout->stop();
    emit changed();
}

void ArtituxService::startProcess(const QString& program, const QStringList& arguments,
                                  const QProcessEnvironment& environment, const QString& action,
                                  const QString& status, int timeoutMs)
{
    m_action = action;
    m_statusText = status;
    m_processOutput.clear();
    m_process->setProcessEnvironment(environment);
    m_process->setProgram(program);
    m_process->setArguments(arguments);
    m_process->start();
    if (timeoutMs > 0)
        m_timeout->start(timeoutMs);
    emit changed();
}

void ArtituxService::refresh()
{
    if (m_busy)
        return;
    updateKernelModuleState();
    const QString wrapper = findArtituxWrapper();
    m_wrapperPath = wrapper;
    if (wrapper.isEmpty()) {
        m_version.clear();
        m_report.clear();
        m_checksVariant.clear();
        m_checked = false;
        m_ready = false;
        m_sysrootRecommended = false;
        m_statusText = tr("Artitux is not installed.");
        m_errorText.clear();
        emit changed();
        return;
    }
    if (!beginAction(QStringLiteral("check"), tr("Checking Artitux requirements…")))
        return;
    startProcess(wrapper, {QStringLiteral("--check")}, QProcessEnvironment::systemEnvironment(),
                 QStringLiteral("check"), tr("Checking Artitux requirements…"), kCheckTimeoutMs);
}

void ArtituxService::installOrUpdate()
{
    if (m_busy)
        return;
    if (!beginAction(QStringLiteral("install"),
                     tr("Downloading Artitux %1 installer…").arg(artituxVersion())))
        return;

    QNetworkRequest request{QUrl(artituxInstallerUrl())};
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("Sprout/%1").arg(QCoreApplication::applicationVersion()));
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setTransferTimeout(60000);
    m_reply = m_network->get(request);
    connect(m_reply, &QNetworkReply::finished, this,
            [this, reply = m_reply]() { onInstallerDownloaded(reply); });
}

void ArtituxService::generateSysroot()
{
    if (m_busy)
        return;
    const QString wrapper = findArtituxWrapper();
    if (wrapper.isEmpty()) {
        refresh();
        return;
    }
    m_wrapperPath = wrapper;
    if (!beginAction(QStringLiteral("sysroot"),
                     tr("Building Artitux sysroot (downloads and verifies packages)…")))
        return;
    startProcess(wrapper, {QStringLiteral("--sysroot")}, QProcessEnvironment::systemEnvironment(),
                 QStringLiteral("sysroot"),
                 tr("Building Artitux sysroot (downloads and verifies packages)…"),
                 kSysrootTimeoutMs);
}

void ArtituxService::installKernelModule()
{
    if (m_busy)
        return;
#if !defined(Q_OS_LINUX)
    m_statusText = tr("The Artitux kernel module is only available on Linux.");
    m_errorText.clear();
    emit changed();
#else
    startKmodDownload(QStringLiteral("kmod-install"),
                      tr("Downloading Artitux kernel module sources…"));
#endif
}

void ArtituxService::removeKernelModule()
{
    if (m_busy)
        return;
#if !defined(Q_OS_LINUX)
    m_statusText = tr("The Artitux kernel module is only available on Linux.");
    m_errorText.clear();
    emit changed();
#else
    startKmodDownload(QStringLiteral("kmod-remove"),
                      tr("Downloading Artitux kernel module sources…"));
#endif
}

void ArtituxService::updateKernelModuleState()
{
#if defined(Q_OS_LINUX)
    QString state = QStringLiteral("missing");
    if (QDir(QStringLiteral("/sys/module/artitux_kmod")).exists())
        state = QStringLiteral("loaded");
    else if (QFileInfo::exists(QStringLiteral("/etc/modules-load.d/artitux.conf")))
        state = QStringLiteral("installed");
#else
    const QString state = QStringLiteral("missing");
#endif
    if (m_kernelModuleState == state)
        return;
    m_kernelModuleState = state;
    emit changed();
}

void ArtituxService::startKmodDownload(const QString& action, const QString& status)
{
    if (!beginAction(action, status))
        return;
    m_kmodIndex = 0;
    downloadNextKmodFile();
}

void ArtituxService::downloadNextKmodFile()
{
    if (m_kmodIndex < 0)
        return;
    const QVector<KmodSourceFile>& files = kmodSourceFiles();
    if (m_kmodIndex >= files.size()) {
        m_kmodIndex = -1;
        startKmodProcess();
        return;
    }
    if (m_cancelRequested) {
        m_statusText = tr("Cancelled.");
        m_errorText.clear();
        endAction();
        return;
    }
    const KmodSourceFile& file = files.at(m_kmodIndex);
    const QString relativePath = QString::fromLatin1(file.path);
    const QString expectedSha256 = QString::fromLatin1(file.sha256);
    m_statusText = tr("Downloading Artitux kernel module sources (%1/%2)…")
                       .arg(m_kmodIndex + 1).arg(files.size());

    QNetworkRequest request{QUrl(kmodRawBaseUrl() + relativePath)};
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("Sprout/%1").arg(QCoreApplication::applicationVersion()));
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setTransferTimeout(kDownloadTimeoutMs);
    m_kmodReply = m_network->get(request);
    connect(m_kmodReply, &QNetworkReply::finished, this,
            [this, reply = m_kmodReply, relativePath, expectedSha256]() {
                onKmodFileDownloaded(reply, relativePath, expectedSha256);
            });
    emit changed();
}

void ArtituxService::onKmodFileDownloaded(QNetworkReply* reply, const QString& relativePath,
                                           const QString& expectedSha256)
{
    if (!reply)
        return;
    if (reply != m_kmodReply) {
        reply->deleteLater();
        return;
    }
    m_kmodReply = nullptr;
    const QNetworkReply::NetworkError error = reply->error();
    const QString errorString = reply->errorString();
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QByteArray data = reply->readAll();
    reply->deleteLater();

    if (m_cancelRequested) {
        m_statusText = tr("Cancelled.");
        m_errorText.clear();
        endAction();
        return;
    }
    if (error != QNetworkReply::NoError) {
        m_errorText = tr("Could not download %1: %2").arg(relativePath, errorString);
        failAction(tr("Could not download the Artitux kernel module sources."));
        return;
    }
    if (status < 200 || status >= 300 || data.isEmpty()) {
        m_errorText = tr("Could not download %1 (HTTP %2).").arg(relativePath).arg(status);
        failAction(tr("Could not download the Artitux kernel module sources."));
        return;
    }
    const QString actual = QString::fromLatin1(
        QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
    if (actual.compare(expectedSha256, Qt::CaseInsensitive) != 0) {
        m_errorText = tr("%1 did not match its pinned SHA-256 checksum.").arg(relativePath);
        failAction(tr("Artitux kernel module download failed verification."));
        return;
    }
    const QString target = QDir(kmodSourceDir()).filePath(relativePath);
    if (!QDir().mkpath(QFileInfo(target).absolutePath())) {
        m_errorText = tr("Could not create the kernel module source directory.");
        failAction(tr("Could not save the Artitux kernel module sources."));
        return;
    }
    QFile file(target);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate) || file.write(data) != data.size()) {
        m_errorText = tr("Could not write %1.").arg(relativePath);
        failAction(tr("Could not save the Artitux kernel module sources."));
        return;
    }
    file.close();
    ++m_kmodIndex;
    downloadNextKmodFile();
}

void ArtituxService::startKmodProcess()
{
    if (m_action != QStringLiteral("kmod-install") && m_action != QStringLiteral("kmod-remove"))
        return;
    const bool install = m_action == QStringLiteral("kmod-install");
    const QString makePath = QStandardPaths::findExecutable(QStringLiteral("make"));
    if (makePath.isEmpty()) {
        m_errorText = tr("The 'make' command is required to build the kernel module. Install base-devel (CachyOS/Arch) or your distribution's build tools.");
        failAction(tr("Could not find make."));
        return;
    }
    const QString pkexecPath = QStandardPaths::findExecutable(QStringLiteral("pkexec"));
    if (pkexecPath.isEmpty()) {
        m_errorText = tr("pkexec (polkit) is required to run the kernel module installer with administrator rights.");
        failAction(tr("Could not find pkexec."));
        return;
    }
    const QString sourceDir = kmodSourceDir();
    if (!QFileInfo::exists(QDir(sourceDir).filePath(QStringLiteral("Makefile")))) {
        m_errorText = tr("The kernel module sources were not downloaded correctly.");
        failAction(tr("Could not prepare the Artitux kernel module build."));
        return;
    }
    const QString target = install ? QStringLiteral("install-dkms")
                                   : QStringLiteral("uninstall-dkms");
    m_kmodPrivileged = true;
    startProcess(pkexecPath, {makePath, QStringLiteral("-C"), sourceDir, target},
                 QProcessEnvironment::systemEnvironment(), m_action,
                 install ? tr("Installing the Artitux kernel module (administrator authorization required)…")
                         : tr("Removing the Artitux kernel module (administrator authorization required)…"),
                 kKmodTimeoutMs);
}

void ArtituxService::cancel()
{
    if (!m_busy)
        return;
    if (m_kmodPrivileged)
        return;
    m_cancelRequested = true;
    if (m_reply) {
        m_reply->abort();
        return;
    }
    if (m_kmodReply) {
        m_kmodReply->abort();
        return;
    }
    if (m_process && m_process->state() != QProcess::NotRunning) {
        m_process->kill();
        return;
    }
    m_statusText = tr("Cancelled.");
    endAction();
}

void ArtituxService::onProcessReadyRead()
{
    if (!m_busy)
        return;
    m_processOutput += QString::fromUtf8(m_process->readAllStandardOutput());
    if (m_processOutput.size() > 512 * 1024)
        m_processOutput = m_processOutput.right(512 * 1024);
    if (m_action == QStringLiteral("install") || m_action == QStringLiteral("sysroot")
        || m_action == QStringLiteral("kmod-install")
        || m_action == QStringLiteral("kmod-remove")) {
        const QString line = lastOutputLine(m_processOutput);
        if (!line.isEmpty() && line != m_statusText) {
            m_statusText = line;
            emit changed();
        }
    }
}

void ArtituxService::onProcessFinished(int exitCode, bool normalExit)
{
    if (!m_busy)
        return;
    m_timeout->stop();
    m_processOutput += QString::fromUtf8(m_process->readAllStandardOutput());
    const bool ok = normalExit && exitCode == 0 && !m_timedOut && !m_cancelRequested;
    if (m_action == QStringLiteral("check"))
        finishCheck(exitCode, ok);
    else if (m_action == QStringLiteral("install"))
        finishInstall(exitCode, ok);
    else if (m_action == QStringLiteral("sysroot"))
        finishSysroot(exitCode, ok);
    else if (m_action == QStringLiteral("kmod-install")
             || m_action == QStringLiteral("kmod-remove"))
        finishKmod(exitCode, ok);
}

void ArtituxService::onProcessError(int error)
{
    if (!m_busy || error != static_cast<int>(QProcess::FailedToStart))
        return;
    m_timeout->stop();
    m_kmodPrivileged = false;
    if (m_action == QStringLiteral("install") && !m_installerPath.isEmpty()) {
        QFile::remove(m_installerPath);
        m_installerPath.clear();
    }
    const QString detail = m_process->errorString();
    failAction(tr("Could not start %1: %2").arg(QFileInfo(m_process->program()).fileName(), detail));
}

void ArtituxService::onTimeout()
{
    if (!m_busy)
        return;
    m_timedOut = true;
    if (m_process && m_process->state() != QProcess::NotRunning)
        m_process->kill();
}

void ArtituxService::failAction(const QString& status)
{
    m_statusText = status;
    const QString tail = outputTail(m_processOutput);
    if (!tail.isEmpty())
        m_errorText = tail;
    m_ready = false;
    endAction();
}

void ArtituxService::updateChecks(const QString& output)
{
    QString version;
    const QVector<ArtituxCheck> checks = parseArtituxChecks(output, &version);
    if (!version.isEmpty())
        m_version = version;
    m_report = output;
    m_checksVariant = artituxChecksToVariantList(checks);
    m_checked = true;
    m_sysrootRecommended = std::any_of(checks.cbegin(), checks.cend(), [](const ArtituxCheck& check) {
        if (check.name == QStringLiteral("sysroot") && check.status == QStringLiteral("FAIL"))
            return true;
        return check.name == QStringLiteral("XCR0") && check.status == QStringLiteral("info")
            && check.detail.contains(QStringLiteral("sysroot"), Qt::CaseInsensitive);
    });
}

void ArtituxService::finishCheck(int exitCode, bool ok)
{
    updateChecks(m_processOutput);
    const bool hasFail = std::any_of(m_checksVariant.cbegin(), m_checksVariant.cend(),
                                     [](const QVariant& item) {
                                         return item.toMap().value(QStringLiteral("status")).toString()
                                             == QStringLiteral("FAIL");
                                     });
    const bool haveChecks = !m_checksVariant.isEmpty();
    const bool plausibleExit = exitCode == 0 || (exitCode == 1 && hasFail);
    m_ready = haveChecks && !hasFail && plausibleExit && !m_timedOut && !m_cancelRequested;
    if (m_cancelRequested) {
        m_statusText = tr("Cancelled.");
        m_errorText.clear();
    } else if (m_timedOut) {
        m_statusText = tr("Checking Artitux requirements timed out.");
        m_errorText = outputTail(m_processOutput);
    } else if (!haveChecks) {
        m_statusText = tr("Could not read Artitux check output (exit code %1).").arg(exitCode);
        m_errorText = outputTail(m_processOutput);
    } else if (hasFail) {
        m_statusText = tr("Some Artitux requirements are missing.");
        m_errorText.clear();
    } else if (m_sysrootRecommended) {
        m_statusText = tr("Artitux is ready. Generate the sysroot for VBS 2.0 games.");
        m_errorText.clear();
    } else {
        m_statusText = tr("Artitux requirements are met.");
        m_errorText.clear();
    }
    Q_UNUSED(ok);
    endAction();
}

void ArtituxService::onInstallerDownloaded(QNetworkReply* reply)
{
    if (!reply)
        return;
    if (reply != m_reply) {
        reply->deleteLater();
        return;
    }
    m_reply = nullptr;
    const QNetworkReply::NetworkError error = reply->error();
    const QString errorString = reply->errorString();
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QByteArray script = reply->readAll();
    reply->deleteLater();

    if (m_cancelRequested) {
        m_statusText = tr("Cancelled.");
        m_errorText.clear();
        endAction();
        return;
    }
    if (error != QNetworkReply::NoError) {
        failAction(tr("Could not download the Artitux installer: %1").arg(errorString));
        return;
    }
    if (status < 200 || status >= 300 || script.isEmpty()) {
        failAction(tr("Could not download the Artitux installer (HTTP %1).").arg(status));
        return;
    }

    m_installerPath = installerScriptPath();
    QFile file(m_installerPath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate) || file.write(script) != script.size()) {
        failAction(tr("Could not save the Artitux installer."));
        return;
    }
    file.close();
    QFile::setPermissions(m_installerPath, QFileDevice::ReadOwner | QFileDevice::WriteOwner);

    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("ARTITUX_VERSION"), artituxTag());
    startProcess(QStringLiteral("/bin/bash"), {m_installerPath}, env, QStringLiteral("install"),
                 tr("Running the Artitux installer…"), kInstallTimeoutMs);
}

void ArtituxService::finishInstall(int exitCode, bool ok)
{
    if (!m_installerPath.isEmpty()) {
        QFile::remove(m_installerPath);
        m_installerPath.clear();
    }
    const bool success = ok && exitCode == 0;
    if (m_cancelRequested) {
        m_statusText = tr("Artitux installation cancelled.");
        m_errorText.clear();
        endAction();
        return;
    }
    if (m_timedOut) {
        m_statusText = tr("Artitux installation timed out.");
        m_errorText = outputTail(m_processOutput);
        endAction();
        return;
    }
    if (!success) {
        m_statusText = tr("Artitux installation failed.");
        m_errorText = outputTail(m_processOutput);
        m_ready = false;
        endAction();
        return;
    }
    m_statusText = tr("Artitux installed. Checking requirements…");
    m_checked = false;
    m_ready = false;
    endAction();
    refresh();
}

void ArtituxService::finishKmod(int exitCode, bool ok)
{
    m_kmodPrivileged = false;
    const bool install = m_action == QStringLiteral("kmod-install");
    updateKernelModuleState();
    if (m_cancelRequested) {
        m_statusText = tr("Cancelled.");
        m_errorText.clear();
        endAction();
        return;
    }
    if (m_timedOut) {
        m_statusText = install ? tr("Artitux kernel module installation timed out.")
                               : tr("Artitux kernel module removal timed out.");
        m_errorText = outputTail(m_processOutput);
        endAction();
        return;
    }
    if (!ok || exitCode != 0) {
        m_statusText = install ? tr("Artitux kernel module installation failed.")
                               : tr("Artitux kernel module removal failed.");
        const QString tail = outputTail(m_processOutput);
        if (!tail.isEmpty())
            m_errorText = tail;
        else if (exitCode == 126)
            m_errorText = tr("Administrator authentication was dismissed or not authorized.");
        else if (exitCode == 127)
            m_errorText = tr("pkexec could not start the kernel module build command.");
        else
            m_errorText.clear();
        endAction();
        return;
    }
    m_errorText.clear();
    if (install) {
        m_statusText = tr("Artitux kernel module installed. Checking requirements…");
        if (!findArtituxWrapper().isEmpty()) {
            endAction();
            refresh();
            return;
        }
        m_statusText = tr("Artitux kernel module installed.");
    } else {
        m_statusText = tr("Artitux kernel module removed.");
    }
    endAction();
}

void ArtituxService::finishSysroot(int exitCode, bool ok)
{
    const bool success = ok && exitCode == 0;
    if (m_cancelRequested) {
        m_statusText = tr("Sysroot build cancelled.");
        m_errorText.clear();
        endAction();
        return;
    }
    if (m_timedOut) {
        m_statusText = tr("Sysroot build timed out.");
        m_errorText = outputTail(m_processOutput);
        endAction();
        return;
    }
    if (!success) {
        m_statusText = tr("Sysroot build failed.");
        m_errorText = outputTail(m_processOutput);
        endAction();
        return;
    }
    m_statusText = tr("Sysroot ready. Checking requirements…");
    endAction();
    refresh();
}

} // namespace arachnel::core
