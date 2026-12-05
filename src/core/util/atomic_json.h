#pragma once

#include <QDateTime>
#include <QDebug>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <optional>
#include <utility>

namespace arachnel::core {
inline bool saveJsonAtomically(const QString& path, const QJsonDocument& doc, QString* error)
{
    QSaveFile file(path);
    if (file.open(QIODevice::WriteOnly)) {
        const QByteArray bytes = doc.toJson(QJsonDocument::Indented);
        if (file.write(bytes) == bytes.size() && file.commit())
            return true;
    }
    *error = QStringLiteral("%1: %2").arg(path, file.errorString());
    qWarning().noquote() << *error;
    return false;
}

/**
 * Reads a file holding a JSON array. An empty file reads as an empty array. Returns
 * nothing when the file cannot be opened or does not hold an array; in that case the
 * next save would write over it, so a copy is kept beside it first.
 */
inline std::optional<QJsonArray> readJsonArrayFile(const QString& path, const char* logTag)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return std::nullopt;
    const QByteArray bytes = file.readAll();
    file.close();
    if (bytes.trimmed().isEmpty())
        return QJsonArray();
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(bytes, &parseError);
    if (doc.isArray())
        return doc.array();
    const QString keep = path + QStringLiteral(".corrupt-")
        + QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"));
    const bool kept = QFile::copy(path, keep);
    qWarning().noquote() << logTag << "unreadable" << path << "-" << parseError.errorString()
                         << (kept ? "- kept a copy at" : "- could not copy it to") << keep;
    return std::nullopt;
}
}
