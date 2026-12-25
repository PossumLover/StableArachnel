#include "artitux_service.h"
#include "artitux_policy.h"

#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStandardPaths>

#include <algorithm>

namespace arachnel::core {

bool ArtituxService::requested(const QString& mode, bool flagged, bool enabled) const
{
    return artituxRequested(mode, flagged, enabled);
}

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

void ArtituxService::clearChecks()
{
    m_version.clear();
    m_report.clear();
    m_checksVariant.clear();
    m_checked = false;
    m_ready = false;
    m_sysrootRecommended = false;
}

void ArtituxService::finishCheck(int exitCode, bool normalExit)
{
    clearChecks();
    const auto checks = parseArtituxChecks(m_processOutput, &m_version);
    m_report = m_processOutput;
    m_checksVariant = artituxChecksToVariantList(checks);
    m_checked = true;
    const bool hasFail = std::any_of(checks.cbegin(), checks.cend(), [](const ArtituxCheck& check) {
        return check.status == QStringLiteral("FAIL");
    });
    if (!normalExit || checks.isEmpty() || (exitCode != 0 && !(exitCode == 1 && hasFail))) {
        failAction(tr("Artitux check failed (exit code %1).").arg(exitCode));
        return;
    }
    m_sysrootRecommended = std::any_of(checks.cbegin(), checks.cend(), [](const ArtituxCheck& check) {
        if (check.name == QStringLiteral("sysroot") && check.status == QStringLiteral("FAIL"))
            return true;
        return check.name == QStringLiteral("XCR0") && check.status == QStringLiteral("info")
            && check.detail.contains(QStringLiteral("sysroot"), Qt::CaseInsensitive);
    });
    m_ready = !hasFail;
    if (hasFail)
        m_statusText = tr("Some Artitux requirements are missing.");
    else if (m_sysrootRecommended)
        m_statusText = tr("Artitux is ready. Generate the sysroot for VBS 2.0 games.");
    else
        m_statusText = tr("Artitux requirements are met.");
    endAction();
}

} // namespace arachnel::core
