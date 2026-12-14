#include "external_games.h"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QPromise>
#include <QSet>
#include <QSettings>
#include <QThreadPool>
#include <algorithm>
#include <optional>
#include <utility>

namespace arachnel::core {
namespace {

const QString settingsKey = QStringLiteral("library/externalShortcutsV1");

// Text KeyValues: read only quoted fields, retaining object boundaries so that
// nested fields (notably the library's "apps" table) cannot become game IDs.
class KeyValues {
public:
    explicit KeyValues(QString text) : m_text(std::move(text)) {}

    QVariantMap read(const QString& section)
    {
        if (quoted().compare(section, Qt::CaseInsensitive) != 0)
            return {};
        const auto result = object(0);
        skipSpace();
        return result && m_pos == m_text.size() ? *result : QVariantMap{};
    }

private:
    void skipSpace()
    {
        while (m_pos < m_text.size()) {
            if (m_text.at(m_pos).isSpace()) {
                ++m_pos;
            } else if (QStringView(m_text).mid(m_pos, 2) == u"//") {
                while (m_pos < m_text.size() && m_text.at(m_pos) != u'\n')
                    ++m_pos;
            } else {
                break;
            }
        }
    }

    bool next(QChar ch)
    {
        skipSpace();
        return m_pos < m_text.size() && m_text.at(m_pos) == ch;
    }

    QString quoted()
    {
        if (!next(u'"'))
            return {};
        ++m_pos;
        QString value = QStringLiteral("");
        while (m_pos < m_text.size()) {
            const auto ch = m_text.at(m_pos++);
            if (ch == u'"')
                return value;
            if (ch == u'\\' && m_pos < m_text.size()
                && (m_text.at(m_pos) == u'\\' || m_text.at(m_pos) == u'"'))
                value += m_text.at(m_pos++);
            else
                value += ch;
        }
        return {};
    }

    std::optional<QVariantMap> object(int depth)
    {
        if (depth > 24 || !next(u'{'))
            return {};
        ++m_pos;
        QVariantMap fields;
        while (!next(u'}')) {
            const QString name = quoted().toLower();
            if (name.isNull())
                return {};
            if (next(u'{')) {
                const auto child = object(depth + 1);
                if (!child)
                    return {};
                fields.insert(name, *child);
            } else {
                const QString value = quoted();
                if (value.isNull())
                    return {};
                fields.insert(name, value);
            }
        }
        ++m_pos;
        return fields;
    }

    QString m_text;
    qsizetype m_pos = 0;
};

QVariantMap readSection(const QString& path, const QString& name)
{
    QFile file(path);
    if (!QFileInfo(path).isFile() || !file.open(QIODevice::ReadOnly) || file.size() > 4 * 1024 * 1024)
        return {};
    return KeyValues(QString::fromUtf8(file.readAll())).read(name);
}

QStringList defaultRoots()
{
#ifdef Q_OS_WIN
    QSettings steam(QStringLiteral("HKEY_CURRENT_USER\\Software\\Valve\\Steam"), QSettings::NativeFormat);
    return {steam.value(QStringLiteral("SteamPath")).toString(),
            QDir(qEnvironmentVariable("ProgramFiles(x86)", QStringLiteral("C:/Program Files (x86)")))
                .filePath(QStringLiteral("Steam"))};
#else
    const QDir home = QDir::home();
    return {home.filePath(QStringLiteral(".steam/steam")),
            home.filePath(QStringLiteral(".local/share/Steam")),
            home.filePath(QStringLiteral(".var/app/com.valvesoftware.Steam/.local/share/Steam")),
            home.filePath(QStringLiteral("snap/steam/common/.local/share/Steam"))};
#endif
}

QSet<QString> steamLibraries(const QStringList& roots)
{
    QSet<QString> libraries;
    for (const auto& root : roots) {
        if (root.isEmpty() || !QDir::isAbsolutePath(root))
            continue;
        const QDir installation(root);
        libraries.insert(installation.filePath(QStringLiteral("steamapps")));
        const auto folders = readSection(installation.filePath(QStringLiteral("steamapps/libraryfolders.vdf")),
                                         QStringLiteral("libraryfolders"));
        for (auto it = folders.cbegin(); it != folders.cend(); ++it) {
            bool numeric = false;
            it.key().toUInt(&numeric);
            if (!numeric)
                continue;
            // Older Steam clients stored the path directly under the index.
            const QString path = it.value().toMap().value(QStringLiteral("path"), it.value()).toString();
            if (!path.isEmpty() && QDir::isAbsolutePath(path))
                libraries.insert(QDir(path).filePath(QStringLiteral("steamapps")));
        }
    }
    return libraries;
}

QVariantMap steamEntry(const QDir& apps, const QString& file)
{
    const auto state = readSection(apps.filePath(file), QStringLiteral("AppState"));
    const QString id = state.value(QStringLiteral("appid")).toString();
    const QString name = state.value(QStringLiteral("name")).toString().trimmed();
    const QString dir = state.value(QStringLiteral("installdir")).toString();
    if (ExternalGames::steamUrl(id).isEmpty() || file != QStringLiteral("appmanifest_%1.acf").arg(id)
        || name.isEmpty() || dir.isEmpty() || dir == u"." || dir == u".." || dir.contains(u'/')
        || dir.contains(u'\\') || dir.contains(u':'))
        return {};
    if (state.contains(QStringLiteral("stateflags"))
        && !(state.value(QStringLiteral("stateflags")).toUInt() & 4u))
        return {};
    const QString folder = apps.filePath(QStringLiteral("common/") + dir);
    if (!QFileInfo(folder).isDir())
        return {};
    return {{QStringLiteral("key"), QStringLiteral("steam:") + id}, {QStringLiteral("name"), name},
            {QStringLiteral("appId"), id}, {QStringLiteral("folder"), folder}};
}

QString localKey(QString executable)
{
#ifdef Q_OS_WIN
    executable = executable.toCaseFolded();
#endif
    return QStringLiteral("local:") + executable;
}

QVariantMap localEntry(const QString& folder, const QString& executable)
{
    const QFileInfo root(folder);
    const QFileInfo file(executable);
    if (!root.isAbsolute() || !file.isAbsolute() || !root.isDir() || !file.isFile() || !file.isExecutable())
        return {};
    const QString base = root.canonicalFilePath();
    const QString program = file.canonicalFilePath();
    if (base.isEmpty() || program.isEmpty())
        return {};
#ifdef Q_OS_WIN
    if (!program.endsWith(QStringLiteral(".exe"), Qt::CaseInsensitive))
        return {};
#endif
    const QString relative = QDir(base).relativeFilePath(program);
    if (QDir::isAbsolutePath(relative) || relative.startsWith(QStringLiteral("../")))
        return {};
    return {{QStringLiteral("key"), localKey(program)},
            {QStringLiteral("name"), root.fileName().isEmpty() ? file.completeBaseName() : root.fileName()},
            {QStringLiteral("folder"), base}, {QStringLiteral("executable"), program}};
}

QSet<QString> keysOf(const QVariantList& entries)
{
    QSet<QString> keys;
    for (const auto& entry : entries)
        keys.insert(entry.toMap().value(QStringLiteral("key")).toString());
    return keys;
}

void sortEntries(QVariantList& entries)
{
    std::sort(entries.begin(), entries.end(), [](const QVariant& a, const QVariant& b) {
        return a.toMap().value(QStringLiteral("name")).toString().compare(
                   b.toMap().value(QStringLiteral("name")).toString(), Qt::CaseInsensitive) < 0;
    });
}

} // namespace

ExternalGames& ExternalGames::instance()
{
    static QSettings settings;
    static ExternalGames games(settings);
    return games;
}

ExternalGames::ExternalGames(QSettings& settings) : m_settings(settings)
{
    const auto entries = QJsonDocument::fromJson(settings.value(settingsKey).toByteArray()).array().toVariantList();
    QSet<QString> seen;
    for (const auto& value : entries) {
        const auto entry = value.toMap();
        const QString key = entry.value(QStringLiteral("key")).toString();
        const QString id = entry.value(QStringLiteral("appId")).toString();
        const QString program = entry.value(QStringLiteral("executable")).toString();
        const bool steam = !steamUrl(id).isEmpty() && key == QStringLiteral("steam:") + id && program.isEmpty();
        const bool local = id.isEmpty() && !program.isEmpty() && key == localKey(program);
        if ((!steam && !local) || seen.contains(key) || entry.value(QStringLiteral("name")).toString().isEmpty())
            continue;
        seen.insert(key);
        m_shortcuts.append(entry);
    }
}

QUrl ExternalGames::steamUrl(const QString& appId)
{
    const uint number = appId.toUInt();
    if (!number || QString::number(number) != appId)
        return {};
    return QUrl(QStringLiteral("steam://rungameid/") + appId);
}

QVariantList ExternalGames::discoverSteam(const QStringList& roots)
{
    QVariantList entries;
    QSet<QString> seen;
    const auto libraries = steamLibraries(roots);
    for (const auto& path : libraries) {
        const QDir apps(path);
        const auto manifests = apps.entryList({QStringLiteral("appmanifest_*.acf")}, QDir::Files);
        for (const auto& file : manifests) {
            const auto entry = steamEntry(apps, file);
            const QString key = entry.value(QStringLiteral("key")).toString();
            if (key.isEmpty() || seen.contains(key))
                continue;
            seen.insert(key);
            entries.append(entry);
        }
    }
    sortEntries(entries);
    return entries;
}

void ExternalGames::scanSteam(const QUrl& installation)
{
    if (m_scanning)
        return;
    clearPreview();
    m_scanning = true;
    emit scanningChanged();
    auto* watcher = new QFutureWatcher<QVariantList>(this);
    connect(watcher, &QFutureWatcher<QVariantList>::finished, this, [this, watcher] {
        const auto existing = keysOf(m_shortcuts);
        const auto found = watcher->result();
        watcher->deleteLater();
        for (const auto& entry : found) {
            if (!existing.contains(entry.toMap().value(QStringLiteral("key")).toString()))
                m_preview.append(entry);
        }
        m_skipped = int(found.size() - m_preview.size());
        m_scanning = false;
        emit previewChanged();
        emit scanningChanged();
    });
    QPromise<QVariantList> promise;
    watcher->setFuture(promise.future());
    QThreadPool::globalInstance()->start([installation, promise = std::move(promise)]() mutable {
        promise.start();
        promise.addResult(discoverSteam(installation.isEmpty() ? defaultRoots()
                                                              : QStringList{installation.toLocalFile()}));
        promise.finish();
    });
}

void ExternalGames::clearPreview()
{
    m_preview.clear();
    m_skipped = 0;
    emit previewChanged();
    setError({});
}

void ExternalGames::setError(const QString& message)
{
    if (m_error == message)
        return;
    m_error = message;
    emit errorChanged();
}

bool ExternalGames::save(QVariantList entries)
{
    sortEntries(entries);
    m_settings.setValue(settingsKey, QJsonDocument(QJsonArray::fromVariantList(entries)).toJson(QJsonDocument::Compact));
    m_settings.sync();
    if (m_settings.status() != QSettings::NoError) {
        setError(QCoreApplication::translate("Mods", "Could not save game shortcuts."));
        return false;
    }
    m_shortcuts = std::move(entries);
    emit shortcutsChanged();
    setError({});
    return true;
}

bool ExternalGames::addSteam(const QStringList& keys)
{
    const QSet<QString> selected(keys.cbegin(), keys.cend());
    const auto existing = keysOf(m_shortcuts);
    auto entries = m_shortcuts;
    for (const auto& entry : std::as_const(m_preview)) {
        const QString key = entry.toMap().value(QStringLiteral("key")).toString();
        if (selected.contains(key) && !existing.contains(key))
            entries.append(entry);
    }
    if (entries.size() == m_shortcuts.size() || !save(entries))
        return false;
    clearPreview();
    return true;
}

bool ExternalGames::addLocal(const QUrl& folder, const QUrl& executable)
{
    const auto entry = localEntry(folder.toLocalFile(), executable.toLocalFile());
    if (entry.isEmpty()) {
        setError(QCoreApplication::translate("Mods", "Choose an executable inside the selected game folder."));
        return false;
    }
    if (keysOf(m_shortcuts).contains(entry.value(QStringLiteral("key")).toString())) {
        setError(QCoreApplication::translate("Mods", "This shortcut is already in your library."));
        return false;
    }
    auto entries = m_shortcuts;
    entries.append(entry);
    return save(entries);
}

bool ExternalGames::removeShortcut(const QString& key)
{
    auto entries = m_shortcuts;
    const auto removed = entries.removeIf([&key](const QVariant& value) {
        return value.toMap().value(QStringLiteral("key")).toString() == key;
    });
    return removed && save(entries);
}

bool ExternalGames::play(const QString& key)
{
    setError({});
    for (const auto& value : std::as_const(m_shortcuts)) {
        const auto entry = value.toMap();
        if (entry.value(QStringLiteral("key")).toString() != key)
            continue;
        const auto url = steamUrl(entry.value(QStringLiteral("appId")).toString());
        if (!url.isEmpty()) {
            if (QDesktopServices::openUrl(url))
                return true;
        } else {
            const QString folder = entry.value(QStringLiteral("folder")).toString();
            const QString program = entry.value(QStringLiteral("executable")).toString();
            if (localEntry(folder, program).value(QStringLiteral("key")).toString() == key
                && QProcess::startDetached(program, {}, folder))
                return true;
        }
        break;
    }
    setError(QCoreApplication::translate("Mods", "Could not open this shortcut. Check the game installation."));
    return false;
}

} // namespace arachnel::core
