#include "mod_placement.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>

namespace arachnel::mods {
namespace {

QString nativeKey(const ModContext& ctx)
{
    if (ctx.appId == "1167630")
        return "teardown";
    if (ctx.appId == "108600")
        return "zomboid";
    if (ctx.appId == "294100")
        return "rimworld";
    if (ctx.appId == "322330")
        return "dst";
    return {};
}

bool linked(const QFileInfo& info)
{
    return info.isSymLink() || info.isJunction() || info.isShortcut();
}

bool safeName(const QString& name)
{
    static const QRegularExpression invalid(R"([<>:"/\\|?*\x00-\x1f]|[. ]\z)");
    static const QRegularExpression device(R"(^(con|prn|aux|nul|com[0-9¹²³]|lpt[0-9¹²³])(?:\.|$))",
                                           QRegularExpression::CaseInsensitiveOption);
    return !name.isEmpty() && !invalid.match(name).hasMatch() && !device.match(name).hasMatch();
}

bool plainDirectory(const QString& path)
{
    const QFileInfo info(path);
    return info.isAbsolute() && !linked(info) && info.isDir() && info.isReadable();
}

// Check each component before descending, including dangling links and junctions.
bool usableDirectory(QString base, const QString& relative, bool allowMissing)
{
    for (const auto& part : relative.split('/', Qt::SkipEmptyParts)) {
        if (!safeName(part))
            return false;
        base = QDir(base).filePath(part);
        const QFileInfo info(base);
        if (linked(info) || (!info.isDir() && (!allowMissing || info.exists())))
            return false;
    }
    return true;
}

QString unrealTarget(const QString& root)
{
    QStringList candidates{"Content/Paks"};
    const auto dirs = QDir(root).entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks);
    for (const auto& name : dirs) {
        if (name.compare("Engine", Qt::CaseInsensitive) != 0 && safeName(name))
            candidates.append(name + "/Content/Paks");
    }
    QString found;
    for (const auto& path : candidates) {
        if (!usableDirectory(root, path, false))
            continue;
        if (!found.isEmpty())
            return {};
        found = path + "/~mods";
    }
    return found;
}

bool unityGame(const QString& root)
{
    const QDir game(root);
    return QFileInfo(game.filePath("UnityPlayer.dll")).isFile()
        || QFileInfo(game.filePath("UnityPlayer.so")).isFile()
        || usableDirectory(root, "BepInEx/core", false)
        || !game.entryList({"*_Data"}, QDir::Dirs | QDir::NoSymLinks).isEmpty();
}

// Keep original spelling for source paths. Reject ambiguous portable filenames.
bool collectFiles(const QString& path, const QString& prefix, QStringList& files, int depth = 0)
{
    if (depth > 64)
        return false;
    QSet<QString> names;
    const auto entries = QDir(path).entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::System
                                                 | QDir::NoDotAndDotDot, QDir::Unsorted);
    for (const auto& entry : entries) {
        const auto name = entry.fileName();
        if (!safeName(name) || names.contains(name.toCaseFolded()) || linked(entry) || !entry.isReadable())
            return false;
        names.insert(name.toCaseFolded());
        if (entry.isDir()) {
            if (!collectFiles(entry.filePath(), prefix + name + '/', files, depth + 1))
                return false;
        } else if (entry.isFile()) {
            files.append(prefix + name);
        } else {
            return false;
        }
    }
    return true;
}

bool metadata(const QString& file)
{
    static const QRegularExpression pattern(
        R"(^(?:(?:readme|license|changelog)(?:\.(?:txt|md))?|manifest\.json|icon\.png|\.DS_Store)\z)",
        QRegularExpression::CaseInsensitiveOption);
    return pattern.match(file).hasMatch();
}

struct Package {
    QString folder;
    QStringList files;

    bool has(const QString& path) const { return files.contains(path, Qt::CaseInsensitive); }

    bool pakLayout() const
    {
        bool found = false;
        for (const auto& file : files) {
            if (metadata(file))
                continue;
            if (file.contains('/'))
                return false;
            const auto suffix = file.section('.', -1).toLower();
            if (suffix == "pak" && file.contains('.'))
                found = true;
            else if (suffix != "ucas" && suffix != "utoc" && suffix != "sig")
                return false;
        }
        return found;
    }

    bool under(const QString& prefix) const
    {
        for (const auto& file : files) {
            if (file.startsWith(prefix, Qt::CaseInsensitive))
                return true;
        }
        return false;
    }

    // Only peel a common directory. Never silently pick one of several payloads.
    bool descend()
    {
        QString child;
        QStringList nested;
        for (const auto& file : files) {
            if (metadata(file))
                continue;
            const auto slash = file.indexOf('/');
            if (slash < 0)
                return false;
            if (child.isEmpty())
                child = file.left(slash);
            if (child != file.left(slash))
                return false;
            nested.append(file.mid(slash + 1));
        }
        if (nested.isEmpty())
            return false;
        folder = QDir(folder).filePath(child);
        files = nested;
        return true;
    }
};

bool nativePackage(const Package& pkg, const QString& key)
{
    if (key == "teardown")
        return pkg.has("info.txt");
    if (key == "zomboid")
        return pkg.has("mod.info") || pkg.has("42/mod.info");
    if (key == "rimworld")
        return pkg.has("About/About.xml");
    if (key == "dst")
        return pkg.has("modinfo.lua") && pkg.has("modmain.lua");
    return false;
}

bool loaderPackage(const Package& pkg)
{
    const bool core = pkg.has("BepInEx/core/BepInEx.dll") || pkg.has("BepInEx/core/BepInEx.Core.dll");
    const bool windows = pkg.has("winhttp.dll") && pkg.has("doorstop_config.ini");
    const bool linuxPackage = pkg.has("run_bepinex.sh")
        && (pkg.has("libdoorstop.so") || pkg.has("doorstop_libs/libdoorstop_x64.so")
            || pkg.has("doorstop_libs/libdoorstop_x86.so"));
    if (!core || windows == linuxPackage)
        return false;
    // Recognize the distribution layout, not a bundle of unrelated game-root files.
    for (const auto& file : pkg.files) {
        const auto path = file.toLower();
        if (metadata(path) || path.startsWith("bepinex/core/") || path == ".doorstop_version")
            continue;
        if (windows && (path == "winhttp.dll" || path == "doorstop_config.ini"))
            continue;
        if (linuxPackage && (path == "run_bepinex.sh" || path == "libdoorstop.so"
                             || path.startsWith("doorstop_libs/")))
            continue;
        return false;
    }
    return true;
}

bool loaderPart(const QString& name)
{
    return name == "winhttp.dll" || name == "doorstop_config.ini" || name == "run_bepinex.sh"
        || name == ".doorstop_version"
        || name.startsWith("libdoorstop") || name == "bepinex.dll" || name == "bepinex.core.dll";
}

bool pluginPackage(const Package& pkg, bool allowNested)
{
    bool found = false;
    for (const auto& file : pkg.files) {
        const auto name = file.section('/', -1).toLower();
        if (loaderPart(name) || file.startsWith("BepInEx/", Qt::CaseInsensitive))
            return false;
        if (name.endsWith(".dll") && (allowNested || !file.contains('/')))
            found = true;
    }
    return found;
}

QString identify(const ModContext& ctx, Package& pkg, const QString& requested)
{
    const auto native = nativeKey(ctx);
    const bool automatic = requested == "auto";
    const bool unity = automatic && unityGame(ctx.gameRoot);
    do {
        if ((automatic || requested == native) && nativePackage(pkg, native))
            return native;
        if ((unity || requested == "bepinex-loader") && loaderPackage(pkg))
            return "bepinex-loader";
        if (pkg.under("BepInEx/plugins/")) {
            // Strip both known components only when no sibling payload would be lost.
            if (!pkg.descend() || !pkg.descend())
                return {};
            while (pkg.descend()) {
                // Keep any supporting files beside their plugin.
            }
            if ((automatic || requested == "bepinex-plugin") && pluginPackage(pkg, true))
                return "bepinex-plugin";
            return {};
        }
    } while (pkg.descend());

    if ((automatic || requested == "unreal") && pkg.pakLayout())
        return "unreal";
    if ((requested == "bepinex-plugin" || unity) && pluginPackage(pkg, !automatic))
        return "bepinex-plugin";
    return {};
}

ModResult chooseTarget(const ModContext& ctx, ModInput& input, Package& pkg, const QString& requested)
{
    input.target.clear();
    QString key = requested;
    if (key != "mods" && key != "root" && key != "uc-workshop")
        key = identify(ctx, pkg, requested);
    if (key.isEmpty() && input.source == "workshop" && (requested.isEmpty() || requested == "auto"))
        key = "uc-workshop";
    if (key.isEmpty())
        return {false, QCoreApplication::translate("Mods", "Package layout not recognized. Select a placement that matches the mod.")};
    if (key == "uc-workshop" && input.source != "workshop")
        return {false, QCoreApplication::translate("Mods", "This target is only available for Workshop items.")};

    if (key == "bepinex-loader") {
        if (!input.source.isEmpty() && input.source != "local")
            return {false, QCoreApplication::translate("Mods", "Import the official BepInEx loader from a local package.")};
        input.id = "bepinex";
        input.dependencies.removeAll(input.id);
    } else if (input.id.compare("bepinex", Qt::CaseInsensitive) == 0) {
        return {false, QCoreApplication::translate("Mods", "The bepinex ID is reserved for the BepInEx loader package.")};
    } else if (key == "bepinex-plugin") {
        input.target = "BepInEx/plugins/" + input.id;
    } else if (key == "unreal") {
        input.target = unrealTarget(ctx.gameRoot);
        if (input.target.isEmpty())
            return {false, QCoreApplication::translate("Mods", "Could not identify a unique Content/Paks folder. Select another placement.")};
    } else if (key == "uc-workshop") {
        input.target = "mods/workshop/" + input.sourceId;
    } else if (key != "root") {
        input.target = (key == "rimworld" ? "Mods/" : "mods/") + input.id;
    }
    if ((key == "bepinex-plugin" || (key == "root" && pkg.under("BepInEx/plugins/")))
        && !input.dependencies.contains("bepinex"))
        input.dependencies.append("bepinex");
    input.folder = pkg.folder;
    return {true, {}};
}

bool protectedFile(const QString& name)
{
    return name.startsWith("steam_api") || name.startsWith("steamclient") || name.startsWith("onlinefix")
        || name.contains(".arachnel") || name == "steam_appid.txt" || name == "steam_emu.ini";
}

ModResult checkDestination(const QString& root, const ModInput& input, const Package& pkg)
{
    if (!usableDirectory(root, input.target, true))
        return {false, QCoreApplication::translate("Mods", "The mod destination is not a safe game folder.")};
    const QDir destination(input.target.isEmpty() ? root : QDir(root).filePath(input.target));
    for (const auto& file : pkg.files) {
        const auto name = file.section('/', -1).toLower();
        const QFileInfo out(destination.filePath(file));
        if (!usableDirectory(destination.path(), file.left(file.lastIndexOf('/') + 1), true)
            || linked(out) || out.isDir())
            return {false, QCoreApplication::translate("Mods", "A mod file has an unsafe destination.")};
        if (protectedFile(name) || (input.target.isEmpty() && loaderPart(name) && input.id != "bepinex"))
            return {false, QCoreApplication::translate("Mods", "The package contains a reserved compatibility or loader file.")};
        if (input.target.isEmpty() && out.exists()
            && (loaderPart(name) || name.endsWith(".dll") || name.endsWith(".so") || name.endsWith(".exe")))
            return {false, QCoreApplication::translate("Mods", "The package would overwrite an existing game or loader file.")};
    }
    return {true, {}};
}

} // namespace

QVariantList modTargets(const ModContext& ctx)
{
    QVariantList result;
    const auto add = [&result](const QString& key, const QString& label) {
        result.append(QVariantMap{{"key", key}, {"label", label}});
    };
    add("auto", QCoreApplication::translate("Mods", "Automatic"));
    const auto native = nativeKey(ctx);
    if (native == "teardown") {
#ifdef Q_OS_WIN
        add(native, QCoreApplication::translate("Mods", "Teardown (Documents/Teardown/mods)"));
#else
        add(native, QCoreApplication::translate("Mods", "Teardown (game folder: mods/<id>)"));
#endif
        return result;
    }
    if (native == "zomboid") {
        add(native, QCoreApplication::translate("Mods", "Project Zomboid (Zomboid/mods)"));
        return result;
    }
    if (native == "rimworld")
        add(native, QCoreApplication::translate("Mods", "RimWorld (Mods/<id>)"));
    else if (native == "dst")
        add(native, QCoreApplication::translate("Mods", "Don't Starve Together (mods/<id>)"));
    add("bepinex-plugin", QCoreApplication::translate("Mods", "BepInEx plugin (requires BepInEx)"));
    add("bepinex-loader", QCoreApplication::translate("Mods", "BepInEx loader (official local package)"));
    add("unreal", QCoreApplication::translate("Mods", "Unreal Engine (Content/Paks/~mods)"));
    add("uc-workshop", QCoreApplication::translate("Mods", "UC-ONLINE2 Workshop (mods/workshop/<publishedFileId>)"));
    add("mods", QCoreApplication::translate("Mods", "Generic (mods/<id>)"));
    add("root", QCoreApplication::translate("Mods", "Game root (reviewed packages only)"));
    return result;
}

ModResult prepareMod(const ModContext& ctx, ModInput& input, const QString& targetKey)
{
    static const QRegularExpression idPattern(R"(\A[A-Za-z0-9_-]{1,96}\z)");
    if (!idPattern.match(input.id).hasMatch() || !safeName(input.id))
        return {false, QCoreApplication::translate("Mods", "Invalid mod ID.")};
    if (!plainDirectory(ctx.gameRoot) || !plainDirectory(input.folder))
        return {false, QCoreApplication::translate("Mods", "Select valid game and extracted package folders.")};
    Package pkg{QDir(input.folder).absolutePath(), {}};
    if (!collectFiles(pkg.folder, {}, pkg.files) || pkg.files.isEmpty())
        return {false, QCoreApplication::translate("Mods", "The package is empty or contains unsafe files.")};

    ModInput prepared = input;
    const auto choice = chooseTarget(ctx, prepared, pkg, targetKey);
    if (!choice.ok)
        return choice;
    const auto check = checkDestination(ctx.gameRoot, prepared, pkg);
    if (check.ok)
        input = prepared;
    return check;
}

} // namespace arachnel::mods
