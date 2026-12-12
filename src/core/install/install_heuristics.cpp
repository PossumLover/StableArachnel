#include "install_heuristics.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>

#include <algorithm>
#include <functional>

namespace arachnel::core {

namespace {

QStringList archiveSuffixes()
{
    return {QStringLiteral(".zip"), QStringLiteral(".7z"), QStringLiteral(".rar")};
}

bool pathHasArchive(const QString& rootDir)
{
    QDirIterator it(rootDir, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        for (const QString& suffix : archiveSuffixes()) {
            if (path.endsWith(suffix, Qt::CaseInsensitive))
                return true;
        }
    }
    return false;
}

} // namespace

namespace {

// What is never the game itself. Names are compared in lowercase.
struct ExcludedNames {
    QStringList exact;     // whole file name
    QStringList contains;  // anywhere in the file name
    QStringList prefixes;  // start of the file name
    QStringList stemExact; // name without ".exe"
    QStringList stemEnds;  // end of the name without ".exe"
    QStringList stemContains;
};

const ExcludedNames& excludedNames()
{
    static const ExcludedNames names{
        // Shell stubs, debuggers, archivers, media and download tools, runtimes.
        {QStringLiteral("cmd.exe"), QStringLiteral("powershell.exe"), QStringLiteral("cmd_stub.exe"),
         QStringLiteral("conhost.exe"), QStringLiteral("ffmpeg.exe"), QStringLiteral("ffprobe.exe"),
         QStringLiteral("ffplay.exe"), QStringLiteral("yt-dlp.exe"), QStringLiteral("youtube-dl.exe"),
         QStringLiteral("texconv.exe"), QStringLiteral("7z.exe"), QStringLiteral("7za.exe"),
         QStringLiteral("7zr.exe"), QStringLiteral("rar.exe"), QStringLiteral("unrar.exe"),
         QStringLiteral("curl.exe"), QStringLiteral("wget.exe"), QStringLiteral("quickhash.exe"),
         QStringLiteral("openvr_api.exe"), QStringLiteral("steam.exe"), QStringLiteral("gdb.exe"),
         QStringLiteral("gdbserver.exe"), QStringLiteral("lldb.exe"), QStringLiteral("elevate.exe"),
         QStringLiteral("launcher_helper.exe"), QStringLiteral("register.exe"),
         // Paradox's launcher bootstrapper: opaque name, ships beside the real game exe.
         QStringLiteral("dowser.exe"), QStringLiteral("dotnet.exe")},
        // Uninstallers, setup, redistributables, crash handlers, injectors.
        {QStringLiteral("unins"), QStringLiteral("setup"), QStringLiteral("redist"),
         QStringLiteral("oalinst"), QStringLiteral("unitycrashhandler"), QStringLiteral("crashpad"),
         QStringLiteral("crashreport"), QStringLiteral("crashhandler"), QStringLiteral("prereq"),
         QStringLiteral("easyhook")},
        {QStringLiteral("steamless"), QStringLiteral("steamstub"),
         QStringLiteral("windowsdesktop-runtime")},
        // Tools Steam ships next to the game (Craft The World Editor.exe, dedicated servers, ...).
        {QStringLiteral("dedicated"), QStringLiteral("unrealversionselector")},
        {QStringLiteral("editor"), QStringLiteral("server"), QStringLiteral("config"),
         QStringLiteral("configuration"), QStringLiteral("settings")},
        {QStringLiteral("dedicatedserver")},
    };
    return names;
}

bool matchesAny(const QStringList& needles, const std::function<bool(const QString&)>& match)
{
    return std::any_of(needles.cbegin(), needles.cend(), match);
}

QString lettersAndDigits(const QString& text)
{
    QString out;
    for (const QChar& c : text) {
        if (c.isLetterOrNumber())
            out.append(c.toLower());
    }
    return out;
}

constexpr qint64 kMiB = 1024LL * 1024;

// How well the executable's name matches the game title, both reduced to letters and digits.
qint64 titleMatchBonus(const QString& stem, const QString& title)
{
    const QString cleanStem = lettersAndDigits(stem);
    if (title.isEmpty() || cleanStem.isEmpty())
        return 0;
    if (cleanStem == title)
        return 600 * kMiB;
    if (title.startsWith(cleanStem) && cleanStem.length() >= 4)
        return 500 * kMiB;
    if (cleanStem.startsWith(title) && title.length() >= 4)
        return 500 * kMiB;
    if (title.contains(cleanStem) && cleanStem.length() >= 4)
        return 350 * kMiB;
    return 0;
}

// Engine and Steam files beside an executable that mark it as the game.
qint64 neighbourBonus(const QFileInfo& info)
{
    const QString dir = info.absolutePath() + QLatin1Char('/');
    const auto has = [&](const QString& name) { return QFileInfo::exists(dir + name); };
    qint64 bonus = 0;
    if (has(info.completeBaseName() + QStringLiteral("_Data")))
        bonus += 400 * kMiB; // Unity
    if (has(QStringLiteral("steam_api64.dll")) || has(QStringLiteral("steam_api.dll")))
        bonus += 200 * kMiB;
    if (has(QStringLiteral("SteamFix64.dll")) || has(QStringLiteral("winmm.dll"))
        || has(QStringLiteral("OnlineFix64.dll")))
        bonus += 300 * kMiB;
    return bonus;
}

bool isVrBuildStem(const QString& stem)
{
    return stem.endsWith(QStringLiteral("_vr")) || stem.endsWith(QStringLiteral("-vr"))
        || stem == QStringLiteral("vr") || stem.contains(QStringLiteral("_vr_"))
        || stem.endsWith(QStringLiteral("vr"));
}

// Higher is more likely the game: size (capped, so big tools don't win), closeness
// to the install root, a name like the title, and engine or Steam files beside it.
qint64 scoreGameExecutable(const QFileInfo& info, const QString& rootDir, const QString& title)
{
    const QString relative = QDir(rootDir).relativeFilePath(info.filePath());
    const int depth = relative.count(QLatin1Char('/')) + relative.count(QLatin1Char('\\'));
    const QString stem = info.completeBaseName().toLower();

    qint64 score = qMin(info.size(), 200 * kMiB);
    score -= depth * 20 * kMiB;
    score += titleMatchBonus(stem, title);
    if (stem.contains(QStringLiteral("shipping")))
        score += 400 * kMiB; // Unreal
    score += neighbourBonus(info);
    if (title.contains(QStringLiteral("vr")) && isVrBuildStem(stem))
        score += 250 * kMiB;
    if (stem.contains(QStringLiteral("launcher")) || stem.contains(QStringLiteral("bootstrap"))
        || stem.contains(QStringLiteral("patcher")))
        score -= 50 * kMiB;
    return score;
}

} // namespace

bool isExcludedGameExecutable(const QString& fileName)
{
    const QString lower = fileName.toLower();
    QString stem = lower;
    if (stem.endsWith(QStringLiteral(".exe")))
        stem.chop(4);
    const ExcludedNames& names = excludedNames();
    return names.exact.contains(lower)
        || matchesAny(names.contains, [&](const QString& s) { return lower.contains(s); })
        || matchesAny(names.prefixes, [&](const QString& s) { return lower.startsWith(s); })
        || names.stemExact.contains(stem)
        || matchesAny(names.stemEnds, [&](const QString& s) { return stem.endsWith(s); })
        || matchesAny(names.stemContains, [&](const QString& s) { return stem.contains(s); });
}

namespace {

struct ScoredExecutable {
    QString path;
    qint64 score = 0;
};

ScoredExecutable bestGameExecutableInTree(const QString& rootDir, const QString& gameTitle,
                                          int entryLimit)
{
    const QString title = lettersAndDigits(gameTitle);
    QString bestPath;
    qint64 bestScore = 0;

    // Bounded callers must count all entries, including directories without executables.
    const auto filters = entryLimit < 0 ? QDir::Filters(QDir::Files)
        : QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks;
    const QStringList patterns = entryLimit < 0 ? QStringList{QStringLiteral("*.exe")} : QStringList{};
    QDirIterator it(rootDir, patterns, filters, QDirIterator::Subdirectories);
    for (int visited = 0; (entryLimit < 0 || visited < entryLimit) && it.hasNext(); ++visited) {
        const QFileInfo info(it.next());
        if (entryLimit >= 0 && (info.suffix().compare(QLatin1String("exe"), Qt::CaseInsensitive)
                                   != 0 || !info.isFile()))
            continue;
        if (isExcludedGameExecutable(info.fileName()))
            continue;
        const qint64 score = scoreGameExecutable(info, rootDir, title);
        // Small games in subfolders score below zero and still beat finding nothing.
        if (bestPath.isEmpty() || score > bestScore) {
            bestScore = score;
            bestPath = info.filePath();
        }
    }
    return {bestPath, bestScore};
}

/** Whether a download already holds its game. A small exe in a subfolder is more likely a tool
 *  beside an archive, so only a score of zero or more counts here. */
bool hasConfidentGameExecutable(const QString& rootDir)
{
    const ScoredExecutable best = bestGameExecutableInTree(rootDir, {}, -1);
    return !best.path.isEmpty() && best.score >= 0;
}

} // namespace

QString findGameExecutableInTree(const QString& rootDir, const QString& gameTitle, int entryLimit)
{
    return bestGameExecutableInTree(rootDir, gameTitle, entryLimit).path;
}

QString resolveTypedExecutable(const QString& installPath, const QString& typed)
{
    QString path = typed.trimmed();
    // Windows' "Copy as path" wraps the path in quotes.
    if (path.size() > 1 && path.startsWith(QLatin1Char('"')) && path.endsWith(QLatin1Char('"')))
        path = path.mid(1, path.size() - 2).trimmed();
    if (path.isEmpty())
        return {};
    if (QDir::isAbsolutePath(path))
        return QFileInfo(path).isFile() ? path : QString();
    if (installPath.isEmpty())
        return {};

    path.replace(QLatin1Char('\\'), QLatin1Char('/'));
    const QFileInfo inside(QDir(installPath).absoluteFilePath(path));
    if (inside.isFile())
        return inside.absoluteFilePath();
    if (path.contains(QLatin1Char('/')))
        return {};

    const QString withSuffix = path + QStringLiteral(".exe");
    QString best;
    qsizetype bestDepth = 0;
    QDirIterator it(installPath, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString candidate = it.next();
        const QString name = it.fileName();
        if (name.compare(path, Qt::CaseInsensitive) != 0
            && name.compare(withSuffix, Qt::CaseInsensitive) != 0)
            continue;
        const qsizetype depth = candidate.count(QLatin1Char('/'));
        if (best.isEmpty() || depth < bestDepth) {
            best = candidate;
            bestDepth = depth;
        }
    }
    return best;
}

QString findSetupExecutableInTree(const QString& rootDir)
{
    QString bestPath;
    int bestDepth = 9999;

    QDirIterator it(rootDir, {QStringLiteral("*.exe")}, QDir::Files,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        const QFileInfo info(path);
        const QString lower = info.fileName().toLower();
        if (lower == QStringLiteral("unins000.exe")
            || lower == QStringLiteral("uninstall.exe"))
            continue;

        const bool isSetup = lower == QStringLiteral("setup.exe")
                             || lower.contains(QStringLiteral("setup"));
        if (!isSetup)
            continue;

        const QString relative = QDir(rootDir).relativeFilePath(path);
        const int depth = relative.count(QLatin1Char('/')) + relative.count(QLatin1Char('\\'));
        if (depth < bestDepth || (depth == bestDepth && lower == QStringLiteral("setup.exe"))) {
            bestDepth = depth;
            bestPath = path;
        }
    }

    return bestPath;
}

bool isInnoSetupExecutable(const QString& setupPath)
{
    QFile file(setupPath);
    if (!file.open(QIODevice::ReadOnly))
        return false;

    const QByteArray header = file.read(1024 * 1024);
    return header.contains("Inno Setup");
}

QString findDownloadContentRoot(const QString& downloadPath)
{
    QDir dir(downloadPath);
    if (!dir.exists())
        return {};

    if (hasConfidentGameExecutable(downloadPath))
        return downloadPath;

    if (pathHasArchive(downloadPath))
        return downloadPath;

    const QStringList children = dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    if (children.size() == 1)
        return dir.absoluteFilePath(children.constFirst());

    return downloadPath;
}

InstallAnalysis analyzeDownloadPath(const QString& downloadPath)
{
    const QString contentRoot = findDownloadContentRoot(downloadPath);
    if (contentRoot.isEmpty() || !QDir(contentRoot).exists()) {
        return makeInstallAnalysis(InstallKind::PortableArchive, QStringLiteral("unknown"), 0,
                                   QStringLiteral("Download path not found"), false);
    }

    const QString setupExe = findSetupExecutableInTree(contentRoot);
    if (!setupExe.isEmpty() && isInnoSetupExecutable(setupExe)) {
        return makeInstallAnalysis(InstallKind::Installer, QStringLiteral("inno-setup"), 95,
                                   QStringLiteral("Inno Setup installer detected"), false);
    }

    if (!setupExe.isEmpty()) {
        return makeInstallAnalysis(InstallKind::Installer, QStringLiteral("setup-exe"), 55,
                                   QStringLiteral("Setup executable found"), false);
    }

    if (hasConfidentGameExecutable(contentRoot)) {
        return makeInstallAnalysis(InstallKind::PortableArchive, QStringLiteral("portable-ready"),
                                   90, QStringLiteral("Game executable already present"), true);
    }

    if (pathHasArchive(contentRoot)) {
        return makeInstallAnalysis(InstallKind::PortableArchive, QStringLiteral("portable-archive"),
                                   80, QStringLiteral("Archive files detected"), true);
    }

    return makeInstallAnalysis(InstallKind::PortableArchive, QStringLiteral("unknown"), 15,
                               QStringLiteral("Could not determine install method"), true);
}

InstallAnalysis analyzeTorrentFileNames(const QStringList& fileNames)
{
    bool hasSetup = false;
    bool hasArchive = false;
    bool hasFtpChunk = false;

    for (const QString& path : fileNames) {
        const QString fileName = QFileInfo(path).fileName().toLower();
        if (fileName == QStringLiteral("setup.exe") || fileName.contains(QStringLiteral("setup")))
            hasSetup = true;
        if (fileName.endsWith(QStringLiteral(".ftp")))
            hasFtpChunk = true;
        for (const QString& suffix : archiveSuffixes()) {
            if (fileName.endsWith(suffix))
                hasArchive = true;
        }
    }

    if (hasFtpChunk) {
        return makeInstallAnalysis(InstallKind::Installer, QStringLiteral("chunked-installer"), 85,
                                   QStringLiteral("Multi-part installer torrent"), false);
    }

    if (hasSetup) {
        return makeInstallAnalysis(InstallKind::Installer, QStringLiteral("setup-exe"), 75,
                                   QStringLiteral("Setup executable in torrent"), false);
    }

    if (hasArchive) {
        return makeInstallAnalysis(InstallKind::PortableArchive, QStringLiteral("portable-archive"),
                                   70, QStringLiteral("Archive files in torrent"), true);
    }

    return makeInstallAnalysis(InstallKind::PortableArchive, QStringLiteral("unknown"), 20,
                               QStringLiteral("No install hints in torrent file list"), true);
}

} // namespace arachnel::core
