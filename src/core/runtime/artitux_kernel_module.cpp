#include "artitux_service.h"

#include "artitux_release.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>

#include <utility>

namespace arachnel::core {

namespace {

QByteArray installedMakefile(const artitux::Source& pin)
{
    // DKMS keeps the upstream Makefile. Older Sprout builds also cached it locally.
    const QDir src(QStringLiteral("/usr/src"));
    QStringList paths;
    for (const auto& name : src.entryList({QStringLiteral("artitux-kmod-*")}, QDir::Dirs))
        paths << src.filePath(name + QStringLiteral("/Makefile"));
    const QDir data(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation));
    const QDir cache(data.filePath(QStringLiteral("artitux")));
    for (const auto& name : cache.entryList({QStringLiteral("kmod-v*")}, QDir::Dirs))
        paths << cache.filePath(name + QStringLiteral("/Makefile"));
    for (const auto& path : paths) {
        QFile file(path);
        if (!QFileInfo(path).isFile() || !file.open(QIODevice::ReadOnly))
            continue;
        const auto bytes = file.read(pin.size + 1);
        if (pin.matches(bytes))
            return bytes;
    }
    return {};
}

} // namespace

QString artitux::moduleStagingScript(const QVector<Source>& files)
{
    // Only compile-time paths and pins enter the command. The unprivileged client
    // sends one base64 line per file. Never evaluate a user-owned build tree.
    QString script = QStringLiteral(R"sh(set -euo pipefail
export PATH=/usr/sbin:/usr/bin:/sbin:/bin
umask 077
work=$(mktemp -d /var/tmp/sprout-artitux.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
cd "$work"
mkdir modules-load.d
receive() {
    local data
    IFS= read -r data
    printf '%s' "$data" | base64 --decode > "$1"
    printf '%s  %s\n' "$2" "$1" | sha256sum --check --strict -
}
)sh");
    for (const auto& file : files)
        script += QStringLiteral("receive %1 %2\n")
                      .arg(QString::fromLatin1(file.path), QString::fromLatin1(file.sha256));
    return script + QStringLiteral("umask 022\n");
}

void ArtituxService::installKernelModule()
{
#if defined(Q_OS_LINUX)
    if (beginAction(Action::ModuleInstall, tr("Downloading Artitux kernel module sources…")))
        downloadNextFile();
#else
    if (!busy())
        failAction(tr("The Artitux kernel module is only available on Linux."));
#endif
}

void ArtituxService::removeKernelModule()
{
#if defined(Q_OS_LINUX)
    if (!beginAction(Action::ModuleRemove, tr("Checking the installed module sources…")))
        return;
    for (const auto& pin : artitux::removalMakefiles) {
        const QByteArray file = installedMakefile(pin);
        if (!file.isEmpty()) {
            m_sources.append(file);
            startKmodProcess(artitux::moduleStagingScript({pin}));
            return;
        }
    }
    failAction(tr("No verified Artitux Makefile found. Check the installed DKMS sources."));
#else
    if (!busy())
        failAction(tr("The Artitux kernel module is only available on Linux."));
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
}

void ArtituxService::startKmodProcess(const QString& staging)
{
    const bool install = m_action == Action::ModuleInstall;
    const QString pkexec = QStringLiteral("/usr/bin/pkexec");
    if (!QFileInfo(pkexec).isExecutable()) {
        failAction(tr("Install polkit (pkexec) to manage the kernel module."));
        return;
    }
    const QString timeout = QStringLiteral("/usr/bin/timeout");
    if (!QFileInfo(timeout).isExecutable()) {
        failAction(tr("Install GNU coreutils to manage the kernel module."));
        return;
    }
    m_statusText = install ? tr("Installing the Artitux kernel module (authorization required)…")
                           : tr("Removing the Artitux kernel module (authorization required)…");
    const QString command = staging
        + (install ? QStringLiteral("make install-dkms") : QStringLiteral("make uninstall-dkms"));
    // The authorized supervisor can signal the whole build group. Allow rollback
    // after TERM before enforcing a hard stop. Never kill pkexec from the GUI.
    startProcess(pkexec, {QStringLiteral("--disable-internal-agent"), timeout,
                          QStringLiteral("--kill-after=120s"), QStringLiteral("600s"),
                          QStringLiteral("/bin/bash"), QStringLiteral("-c"), command}, 0);
    for (const auto& source : std::as_const(m_sources))
        m_process->write(source.toBase64() + '\n');
    m_process->closeWriteChannel();
    m_sources.clear();
}

} // namespace arachnel::core
