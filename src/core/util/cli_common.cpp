#include "cli_common.h"

#include <QJsonDocument>
#include <QJsonParseError>

namespace arachnel::core::cli {

QString normalizedTitle(const QString& title)
{
    QString out;
    out.reserve(title.size());
    for (const QChar ch : title) {
        if (ch.isLetterOrNumber())
            out.append(ch.toCaseFolded());
    }
    return out;
}

QJsonObject answer(const QString& status, const QString& message)
{
    QJsonObject result;
    result.insert(QStringLiteral("status"), status);
    result.insert(QStringLiteral("message"), message);
    return result;
}

std::optional<QString> flagValue(const QStringList& arguments, const QString& flag)
{
    const int at = arguments.indexOf(flag);
    if (at < 0)
        return std::nullopt;
    if (at + 1 < arguments.size() && !arguments.at(at + 1).startsWith(QStringLiteral("--")))
        return arguments.at(at + 1).trimmed();
    return QString();
}

QString encodePayload(const QString& prefix, const QJsonObject& fields)
{
    return prefix + QString::fromUtf8(QJsonDocument(fields).toJson(QJsonDocument::Compact));
}

std::optional<QJsonObject> decodePayload(const QString& prefix, const QString& payload)
{
    if (!payload.startsWith(prefix))
        return std::nullopt;
    QJsonParseError error{};
    const QJsonDocument doc = QJsonDocument::fromJson(payload.mid(prefix.size()).toUtf8(), &error);
    if (error.error != QJsonParseError::NoError || !doc.isObject())
        return std::nullopt;
    return doc.object();
}

QJsonObject interpretReply(const std::optional<QString>& reply, const QString& flag,
                           const QString& notRunningMessage)
{
    if (!reply || reply->trimmed() == QStringLiteral("quitting"))
        return answer(QStringLiteral("not_running"), notRunningMessage);
    const QJsonDocument doc = QJsonDocument::fromJson(reply->trimmed().toUtf8());
    if (doc.isObject() && doc.object().contains(QStringLiteral("status")))
        return doc.object();
    return answer(QStringLiteral("error"),
                  QStringLiteral("The running Sprout did not understand %1. Update it, "
                                 "or restart it after updating.")
                      .arg(flag));
}

} // namespace arachnel::core::cli
