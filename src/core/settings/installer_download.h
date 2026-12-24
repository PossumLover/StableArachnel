#pragma once

#include <QCryptographicHash>
#include <QFile>
#include <QRegularExpression>

namespace arachnel::core {

// The release also offers SproutLauncher-Setup.exe, but sha256sum lists
// only the versioned name. Never accept the hash of a different asset.
inline QByteArray installerChecksum(const QByteArray& manifest, const QString& version)
{
    const auto name = "SproutLauncher-" + version.toUtf8() + "-Setup.exe";
    static const QRegularExpression hex(QStringLiteral("^[0-9a-fA-F]{64}$"));
    QByteArray expected;
    for (const auto& line : manifest.split('\n')) {
        const auto record = line.trimmed();
        if (record.mid(66) != name || (record.mid(64, 2) != "  " && record.mid(64, 2) != " *"))
            continue;
        const auto hash = record.left(64);
        if (!expected.isEmpty() || !hex.match(QString::fromLatin1(hash)).hasMatch())
            return {};
        expected = hash.toLower();
    }
    return expected;
}

inline bool writeInstallerChunk(QIODevice& out, const QByteArray& chunk)
{
    return chunk.isEmpty() || out.write(chunk) == chunk.size();
}

inline bool installerMatches(const QString& path, const QByteArray& expected)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() <= 0)
        return false;
    QCryptographicHash hash(QCryptographicHash::Sha256);
    return hash.addData(&file) && file.error() == QFileDevice::NoError
        && hash.result().toHex() == expected;
}

} // namespace arachnel::core
