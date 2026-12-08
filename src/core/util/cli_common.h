#pragma once

#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QVector>

#include <algorithm>
#include <optional>

/** What `--install` and `--launch` share: title matching, answers, and the socket payload. */
namespace arachnel::core::cli {

/** Lowercase letters and digits only: "The Witcher 3: Wild Hunt" == "the witcher 3 wild hunt". */
QString normalizedTitle(const QString& title);

/** `{status, message}`, the shape every answer starts from. */
QJsonObject answer(const QString& status, const QString& message);

/** The value after `flag`, empty when it is missing or is another flag; nullopt without `flag`. */
std::optional<QString> flagValue(const QStringList& arguments, const QString& flag);

/** `prefix` followed by `fields` as compact JSON. */
QString encodePayload(const QString& prefix, const QJsonObject& fields);

/** The JSON object after `prefix`, or nullopt when the payload is not one of ours. */
std::optional<QJsonObject> decodePayload(const QString& prefix, const QString& payload);

/**
 * The running Sprout's answer as printed by the shell side: its JSON object, `not_running`
 * when nothing answered or it is quitting, and `error` naming `flag` when the reply is not
 * an answer (an older Sprout).
 */
QJsonObject interpretReply(const std::optional<QString>& reply, const QString& flag,
                           const QString& notRunningMessage);

constexpr int kMaxMatches = 10;

template <typename Row>
struct TitleMatch
{
    std::optional<Row> game;
    QVector<Row> candidates;
};

/**
 * One exact title picks a game; anything looser is only offered, closest titles first
 * ("Portal" before "Portal 2: Complete"). `Row` needs `title`. Ids are the caller's to check.
 */
template <typename Row>
TitleMatch<Row> matchTitle(const QString& query, const QVector<Row>& rows)
{
    const QString wanted = normalizedTitle(query);
    if (wanted.isEmpty())
        return {};
    QVector<Row> exact;
    QVector<Row> partial;
    for (const Row& row : rows) {
        const QString title = normalizedTitle(row.title);
        if (title == wanted)
            exact.append(row);
        else if (title.contains(wanted))
            partial.append(row);
    }
    if (exact.size() == 1)
        return {exact.first(), {}};
    if (!exact.isEmpty())
        return {std::nullopt, exact.mid(0, kMaxMatches)};
    std::stable_sort(partial.begin(), partial.end(),
                     [](const Row& a, const Row& b) { return a.title.size() < b.title.size(); });
    return {std::nullopt, partial.mid(0, kMaxMatches)};
}

} // namespace arachnel::core::cli
