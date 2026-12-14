#include "mod_manager.h"
#include "mod_archive.h"
#include "mod_packs.h"
#include "mod_placement.h"
#include "mod_providers.h"
#include "mod_store.h"
#include "mod_workshop.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDirIterator>
#include <QDateTime>
#include <QFile>
#include <QRegularExpression>
#include <QSet>

namespace arachnel::mods {
namespace {

ModTask rejected(const QString& reason)
{
    return {{false, reason}, {}, {}};
}

QString localId(const QString& name)
{
    const auto digest = QCryptographicHash::hash(name.trimmed().toCaseFolded().toUtf8(),
                                                 QCryptographicHash::Sha256);
    return "local-" + QString::fromLatin1(digest.toHex().left(20));
}

bool allowedDestination(const QString& path)
{
    if (path.isEmpty() || !QDir::isRelativePath(path) || path.contains(':')
        || path.contains('\\') || QDir::cleanPath(path) != path)
        return false;
    for (const auto& part : path.toLower().split('/')) {
        if (part == ".." || part.startsWith(".sprout") || part.startsWith(".arachnel")
            || part == "steam_api.dll" || part == "steam_api64.dll" || part == "steam_appid.txt")
            return false;
    }
    return true;
}

struct Review {
    QSet<QString> destinations;
    QCryptographicHash hash{QCryptographicHash::Sha256};
    qint64 total = 0;
};

QString inspectFile(const ModContext& ctx, Review& review, const QString& dest, const QString& source)
{
    const QString key = dest.normalized(QString::NormalizationForm_C).toCaseFolded();
    if (!allowedDestination(dest) || review.destinations.contains(key))
        return QCoreApplication::translate("Mods", "Reserved or duplicate destination: %1").arg(dest);
    review.destinations.insert(key);
    const QFileInfo existing(QDir(ctx.gameRoot), dest);
    if (existing.isSymLink() || existing.isJunction() || existing.isDir())
        return QCoreApplication::translate("Mods", "Cannot replace %1.").arg(dest);
    QFile file(source);
    review.total += file.size();
    if (review.total > 8LL * 1024 * 1024 * 1024 || review.destinations.size() > 50000)
        return QCoreApplication::translate("Mods", "The installation exceeds 8 GiB or 50,000 files.");
    review.hash.addData(dest.toUtf8());
    review.hash.addData(QByteArray::number(existing.exists() ? existing.size() : -1));
    review.hash.addData(QByteArray::number(existing.lastModified().toMSecsSinceEpoch()));
    QCryptographicHash contents(QCryptographicHash::Sha256);
    if (!file.open(QIODevice::ReadOnly) || !contents.addData(&file))
        return QCoreApplication::translate("Mods", "Could not read %1.").arg(dest);
    review.hash.addData(contents.result());
    return {};
}

QString inspectPackage(const ModContext& ctx, const ModInput& input, bool updating,
                       Review& review, QVariantList& preview)
{
    if (ctx.appId == "108600" && (input.target != "mods/" + input.id
        || !(QFileInfo(QDir(input.folder), "mod.info").isFile()
            || QFileInfo(QDir(input.folder), "42/mod.info").isFile())))
        return QCoreApplication::translate("Mods", "Select a single Project Zomboid mod with mod.info.");
    if (ctx.appId == "1167630" && (input.target != "mods/" + input.id
        || !QFileInfo(QDir(input.folder), "info.txt").isFile()))
        return QCoreApplication::translate("Mods", "Teardown requires an individual mod folder with info.txt.");
    const QDir dir(input.folder);
    const qint64 start = review.total;
    int replacements = 0;
    QStringList files;
    QDirIterator it(dir.path(), QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const auto entry = it.nextFileInfo();
        if (entry.isSymLink() || entry.isJunction() || (!entry.isDir() && !entry.isFile()))
            return QCoreApplication::translate("Mods", "Links and special files cannot be installed.");
        if (entry.isDir())
            continue;
        const auto path = dir.relativeFilePath(entry.filePath());
        const auto dest = input.target.isEmpty() ? path : input.target + '/' + path;
        const auto error = inspectFile(ctx, review, dest, entry.filePath());
        if (!error.isEmpty())
            return error;
        files.append(dest);
        replacements += QFileInfo::exists(QDir(ctx.gameRoot).filePath(dest));
    }
    if (files.isEmpty())
        return QCoreApplication::translate("Mods", "The mod has no files.");
    files.sort();
    preview.append(QVariantMap{{"id", input.id}, {"name", input.name}, {"version", input.version},
        {"source", input.source}, {"target", input.target}, {"files", files},
        {"dependencies", input.dependencies}, {"updating", updating},
        {"replacements", replacements}, {"bytes", review.total - start}});
    return {};
}

ModResult inspect(const ModContext& ctx, StagedMods& stage)
{
    QString error;
    const auto mods = installedMods(ctx, &error);
    if (!error.isEmpty())
        return {false, error};
    QSet<QString> installed;
    for (const auto& item : mods)
        installed.insert(item.toMap().value("id").toString());
    Review review;
    stage.preview.clear();
    for (const auto& input : std::as_const(stage.inputs)) {
        error = inspectPackage(ctx, input, installed.contains(input.id), review, stage.preview);
        if (!error.isEmpty())
            return {false, error};
    }
    stage.fingerprint = review.hash.result();
    return previewInstall(ctx, stage.inputs, stage.enableAll, stage.preview);
}

ModTask prepare(const ModContext& ctx, StagedMods stage, ModInput input, const QString& target)
{
    const auto result = prepareMod(ctx, input, target);
    if (!result.ok)
        return rejected(result.error);
    stage.inputs.append(input);
    return {inspect(ctx, stage), {}, stage};
}

QString invalidSource()
{
    return QCoreApplication::translate("Mods", "Choose a mod folder, ZIP, 7z or DLL file.");
}

} // namespace

ModTask stageLocal(const ModContext& ctx, const QString& path, const QString& target,
                   const QString& name, bool pack)
{
    const QFileInfo file(path);
    if (!file.exists() || file.isSymLink() || file.isJunction() || !file.isAbsolute())
        return rejected(invalidSource());
    StagedMods stage;
    stage.directory = std::make_shared<QTemporaryDir>();
    if (!stage.directory->isValid())
        return rejected(stage.directory->errorString());
    const auto dest = stage.directory->path();
    if (pack) {
        stage.enableAll = true;
        const auto result = preparePack(ctx, path, dest, stage.inputs);
        if (!result.ok)
            return rejected(result.error);
        return {inspect(ctx, stage), {}, stage};
    }
    ModInput input;
    input.name = name.trimmed().isEmpty() ? file.completeBaseName() : name.trimmed();
    input.id = localId(input.name);
    input.source = "local";
    input.folder = dest;
    if (file.isDir()) {
        input.folder = file.canonicalFilePath();
    } else if (file.suffix().toLower() == "dll") {
        if (!QFile::copy(path, QDir(dest).filePath(file.fileName())))
            return rejected(invalidSource());
    } else {
        const auto result = extractModArchive(path, dest);
        if (!result.ok)
            return rejected(result.error);
    }
    return prepare(ctx, stage, input, target);
}

ModTask stageDownload(const ModContext& ctx, const QVariantMap& item,
                      const QVariantMap& options, const QString& target)
{
    StagedMods stage;
    stage.directory = std::make_shared<QTemporaryDir>();
    if (!stage.directory->isValid())
        return rejected(stage.directory->errorString());
    ModInput input{item.value("id").toString(), item.value("name").toString(),
                   item.value("version").toString(), item.value("source").toString(),
                   item.value("sourceId").toString(), stage.directory->filePath("content"),
                   {}, item.value("dependencies").toStringList()};
    if (!QDir().mkpath(input.folder))
        return rejected(invalidSource());
    ModResult result;
    if (input.source == "workshop") {
        result = downloadWorkshop(ctx, item, options, input.folder);
    } else {
        const auto archive = stage.directory->filePath("mod.zip");
        result = downloadMod(ctx, item, options, archive);
        if (result.ok)
            result = extractModArchive(archive, input.folder);
    }
    if (!result.ok)
        return rejected(result.error);
    return prepare(ctx, stage, input, target);
}

ModResult installReviewed(const ModContext& ctx, const StagedMods& stage)
{
    auto checked = stage;
    const auto result = inspect(ctx, checked);
    if (!result.ok)
        return result;
    if (stage.fingerprint.isEmpty() || stage.fingerprint != checked.fingerprint
        || stage.preview != checked.preview)
        return {false, QCoreApplication::translate("Mods", "Files changed after review. Import again.")};
    return installMods(ctx, checked.inputs, checked.enableAll);
}

} // namespace arachnel::mods
