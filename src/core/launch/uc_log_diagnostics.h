#pragma once

#include <QDateTime>
#include <QStringList>

namespace arachnel::core {

struct UcLogDiagnostics {
    QStringList messages;
    bool hasFailure = false;
};

// The upstream logger appends to the Windows temp directory, shared by all
// UC-ONLINE2 processes. Return only fixed summaries for the selected install.
QStringList ucPluginLogCandidates(const QString& compatDataPath);
UcLogDiagnostics readUcPluginDiagnostics(const QString& path, const QString& installPath,
                                         const QDateTime& started, const QString& compatDataPath = {});

} // namespace arachnel::core
