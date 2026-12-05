#pragma once

#include <QString>
#include <QStringList>

namespace arachnel::core {

/**
 * Order two version markers the way people read them, not as plain strings.
 *
 * Plain string order put "999" above "1000" and "1.9" above "1.10": an install of the newer
 * build kept the old marker and the game then offered the same update forever. Steam build
 * ids are all digits and grow a digit now and then, so this matters for every game in time.
 *
 * Splits into runs of digits and non-digits; digit runs compare as numbers (leading zeros
 * ignored), the rest as text. Returns <0, 0 or >0.
 */
inline int compareVersionMarkers(const QString& a, const QString& b)
{
    qsizetype i = 0;
    qsizetype j = 0;
    while (i < a.size() && j < b.size()) {
        const bool da = a.at(i).isDigit();
        const bool db = b.at(j).isDigit();
        if (da && db) {
            qsizetype ei = i;
            while (ei < a.size() && a.at(ei).isDigit())
                ++ei;
            qsizetype ej = j;
            while (ej < b.size() && b.at(ej).isDigit())
                ++ej;
            qsizetype si = i;
            while (si < ei - 1 && a.at(si) == QLatin1Char('0'))
                ++si;
            qsizetype sj = j;
            while (sj < ej - 1 && b.at(sj) == QLatin1Char('0'))
                ++sj;
            const qsizetype la = ei - si;
            const qsizetype lb = ej - sj;
            if (la != lb)
                return la < lb ? -1 : 1;
            const int c = QStringView(a).mid(si, la).compare(QStringView(b).mid(sj, lb));
            if (c != 0)
                return c < 0 ? -1 : 1;
            i = ei;
            j = ej;
            continue;
        }
        if (a.at(i) != b.at(j))
            return a.at(i) < b.at(j) ? -1 : 1;
        ++i;
        ++j;
    }
    if (i < a.size())
        return 1;
    if (j < b.size())
        return -1;
    return 0;
}

} // namespace arachnel::core
