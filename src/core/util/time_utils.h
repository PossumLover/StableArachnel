#pragma once

#include <QDateTime>
#include <QString>

namespace arachnel::core {

/** The current UTC time as an ISO-8601 string, the format every stored timestamp uses. */
inline QString isoNow()
{
    return QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
}

} // namespace arachnel::core
