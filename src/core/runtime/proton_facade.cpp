#include "core_controller_impl.h"

namespace arachnel::core {

void CoreController::refreshAvailableProtons()
{
    if (!m_protonManager)
        return;
    m_protonManager->availableEntries(true);
    syncProtonCatalog();
    emit availableProtonsChanged();
}

void CoreController::moveProtonInPriority(const QString& protonId, int delta)
{
    const QString id = protonId.trimmed();
    if (id.isEmpty() || delta == 0)
        return;

    QStringList priority = m_settings.protonPriority();
    const int index = priority.indexOf(id);
    if (index < 0)
        return;

    const int target = index + delta;
    if (target < 0 || target >= priority.size())
        return;

    priority.move(index, target);
    m_settings.setProtonPriority(priority);
}

QString CoreController::protonNameForId(const QString& protonId) const
{
    return m_protonManager ? m_protonManager->nameForId(protonId) : QString();
}

QVariantList CoreController::availableProtons() const
{
    QVariantList result;
    if (!m_protonManager)
        return result;

    const QString defaultId = m_settings.defaultProtonId();
    const QStringList priority = m_settings.protonPriority();
    QSet<QString> emitted;

    const auto appendEntry = [&](const ProtonEntry& entry) {
        if (emitted.contains(entry.id))
            return;
        emitted.insert(entry.id);
        result.append(QVariantMap{
            {QStringLiteral("id"), entry.id},
            {QStringLiteral("name"), entry.name},
            {QStringLiteral("source"), entry.source},
            {QStringLiteral("sourceLabel"), entry.sourceLabel},
            {QStringLiteral("installDir"), entry.installDir},
            {QStringLiteral("isDefault"), entry.id == defaultId},
            {QStringLiteral("priorityIndex"), priority.indexOf(entry.id)},
        });
    };

    for (const QString& id : priority) {
        for (const ProtonEntry& entry : m_protonManager->availableEntries()) {
            if (entry.id == id)
                appendEntry(entry);
        }
    }

    for (const ProtonEntry& entry : m_protonManager->availableEntries())
        appendEntry(entry);

    return result;
}

void CoreController::syncProtonCatalog()
{
    if (!m_protonManager)
        return;

    const QVector<ProtonEntry> entries = m_protonManager->availableEntries(true);
    QStringList priority = m_settings.protonPriority();
    bool priorityChanged = false;

    for (const ProtonEntry& entry : entries) {
        if (!priority.contains(entry.id)) {
            priority.append(entry.id);
            priorityChanged = true;
        }
    }

    if (priorityChanged)
        m_settings.setProtonPriority(priority);

    if (!m_settings.legacyProtonPath().isEmpty()) {
        const QString legacyId = m_protonManager->idForInstallDir(m_settings.legacyProtonPath());
        if (!legacyId.isEmpty() && m_settings.defaultProtonId().isEmpty())
            m_settings.setDefaultProtonId(legacyId);
        m_settings.clearLegacyProtonPath();
    }

    if (m_settings.defaultProtonId().isEmpty() && !entries.isEmpty())
        m_settings.setDefaultProtonId(entries.first().id);
}

void CoreController::downloadProtonGe()
{
    if (!m_protonManager)
        return;
    m_protonManager->downloadLatestGe();
}

void CoreController::refreshProtonLatestRelease()
{
    if (m_protonManager)
        m_protonManager->refreshLatestGeRelease();
}

bool CoreController::needsProtonOnPlatform() const
{
#if defined(Q_OS_LINUX)
    return true;
#else
    return false;
#endif
}

bool isProtonReady(const SettingsStore& settings, ProtonManager* manager)
{
#ifdef Q_OS_LINUX
    return manager && !manager->executableForId(settings.resolvedProtonId({}, *manager)).isEmpty();
#else
    Q_UNUSED(settings);
    Q_UNUSED(manager);
    return true;
#endif
}

bool CoreController::protonReady() const
{
    return isProtonReady(m_settings, m_protonManager);
}

QString CoreController::protonVersion() const
{
    if (!m_protonManager)
        return {};
    const QString protonId = m_settings.resolvedProtonId(QString(), *m_protonManager);
    return m_protonManager->nameForId(protonId);
}

QString CoreController::protonLatestRelease() const
{
    return m_protonManager ? m_protonManager->latestGeReleaseName() : QString();
}

QString protonInstallRequirement(const SettingsStore& settings, ProtonManager* manager)
{
    if (isProtonReady(settings, manager))
        return {};
    if (manager)
        manager->refreshLatestGeRelease();
    const QString latest = manager ? manager->latestGeReleaseName() : QString();
    if (latest.isEmpty())
        return QCoreApplication::translate(
            "Core", "Install Proton-GE in Settings → Launch before downloading games");
    return QCoreApplication::translate(
        "Core", "Install %1 (Proton-GE) in Settings → Launch before downloading games").arg(latest);
}

bool CoreController::ensureProtonReady()
{
    const QString message = protonInstallRequirement(m_settings, m_protonManager);
    if (message.isEmpty())
        return true;
    showNotice(message);
    return false;
}

bool CoreController::protonDownloadInProgress() const
{
    return m_protonManager && m_protonManager->isDownloading();
}

int CoreController::protonDownloadProgress() const
{
    return m_protonManager ? m_protonManager->downloadProgress() : 0;
}

QString CoreController::protonDownloadStatus() const
{
    return m_protonManager ? m_protonManager->downloadStatus() : QString();
}

} // namespace arachnel::core
