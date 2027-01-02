// A source plugin that answers the way real ones do: with string literals, whose
// characters live in this library's image. The tests unload it and then use what the host
// kept from it.
#define ARACHNEL_PLUGIN_BUILD
#include "plugin_api.h"

#include <cstdlib>
#include <cstring>
#include <QDir>
#include <QSemaphore>

using namespace arachnel::core;

namespace {

CatalogComponent literalAddon()
{
    CatalogComponent addon;
    addon.id = QStringLiteral("steam-481");
    addon.title = QStringLiteral("Soundtrack");
    addon.magnetUris = {QStringLiteral("magnet:?xt=urn:btih:eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee")};
    addon.downloadUrl = QStringLiteral("https://cdn.example/soundtrack.zip");
    addon.referer = QStringLiteral("https://source.example/");
    addon.getfileUrl = QStringLiteral("https://source.example/getfile");
    addon.fileSize = QStringLiteral("120 MB");
    addon.uploadDate = QStringLiteral("2026-10-01");
    addon.coverUrl = QStringLiteral("https://cdn.example/soundtrack.jpg");
    addon.screenshotUrls = {QStringLiteral("https://cdn.example/soundtrack-1.jpg")};
    return addon;
}

CatalogEntry literalEntry()
{
    CatalogEntry entry;
    entry.id = QStringLiteral("steam-480");
    entry.title = QStringLiteral("Spacewar");
    entry.coverUrl = QStringLiteral("https://cdn.example/cover.jpg");
    entry.remoteCoverUrl = QStringLiteral("https://cdn.example/remote-cover.jpg");
    entry.sourceId = QStringLiteral("boundary-test");
    entry.sourcePageUrl = QStringLiteral("https://source.example/spacewar");
    entry.version = QStringLiteral("build 41");
    entry.sizeLabel = QStringLiteral("1.2 GB");
    entry.description = QStringLiteral("A game");
    entry.genres = QStringLiteral("Action");
    entry.steamAppId = QStringLiteral("480");
    entry.trailerUrl = QStringLiteral("https://cdn.example/trailer.mp4");
    entry.trailerThumbnailUrl = QStringLiteral("https://cdn.example/trailer.jpg");
    entry.screenshotUrls = {QStringLiteral("https://cdn.example/1.jpg")};
    entry.magnetUris = {QStringLiteral("magnet:?xt=urn:btih:ffffffffffffffffffffffffffffffffffffffff")};
    entry.uploadDate = QStringLiteral("2026-10-02");
    entry.parentEntryId = QStringLiteral("steam-1");
    entry.addons = {literalAddon()};
    entry.titleLower = QStringLiteral("spacewar");
    return entry;
}

class LiteralPlugin final : public ISourcePlugin
{
public:
    // A second build stands in for steamidra, whose DLC lookup the host treats specially.
#ifdef TEST_PLUGIN_STEAMIDRA
    QString id() const override { return QStringLiteral("steamidra"); }
#else
    QString id() const override { return QStringLiteral("boundary-test"); }
#endif
    QString name() const override { return QStringLiteral("Boundary Test Source"); }
    QString description() const override { return QStringLiteral("Answers with string literals"); }
    QString version() const override { return QStringLiteral("1.2.3"); }
    QStringList capabilities() const override
    {
        return {QStringLiteral("owns_download"), QStringLiteral("launch_options")};
    }

    QVector<CatalogEntry> catalog() const override { return {literalEntry()}; }
    QVector<CatalogEntry> search(const QString&) const override { return {literalEntry()}; }
    std::optional<CatalogEntry> entryById(const QString& id) const override
    {
        CatalogEntry entry = literalEntry();
#ifdef TEST_PLUGIN_STEAMIDRA
        // The relay's answers: no DLC, or DLC it has not titled yet ("DLC <appid>").
        entry.addons.clear();
        if (id == QStringLiteral("steam-placeholder-dlc")) {
            CatalogComponent dlc;
            dlc.id = QStringLiteral("steam-481");
            dlc.title = QStringLiteral("DLC 481");
            entry.addons = {dlc};
        }
#else
        Q_UNUSED(id);
#endif
        return entry;
    }

    InstallResult installFromDownload(const InstallContext& ctx) const override
    {
        if (ctx.downloadPath.endsWith(QStringLiteral("/bad-game")))
            return {false, {}, QStringLiteral("broken game")};
        InstallResult installed = result();
        installed.installPath = ctx.targetPath;
        return installed;
    }
    InstallResult installAddonFromDownload(const AddonInstallContext& ctx) const override
    {
        if (ctx.downloadPath.endsWith(QStringLiteral("/bad-addon")))
            return {};
        return result();
    }
    InstallAnalysis analyzeDownload(const InstallContext&) const override { return analysis(); }
    InstallAnalysis analyzeFileNames(const QStringList&) const override { return analysis(); }

    std::optional<QString> detectUpdate(const LibraryGame&, const CatalogEntry&) const override
    {
        return QStringLiteral("build 42");
    }

    LaunchInfo launchInfo(const LibraryGame& game) const override
    {
        LaunchInfo info;
        if (game.id.startsWith(QStringLiteral("plugin-launch-option-"))) {
            const QString name = game.id.endsWith(QStringLiteral("-excluded"))
                ? QStringLiteral("dowser.exe") : QStringLiteral("PluginInfo.bin");
            info.executable = QDir(game.installPath).filePath(name);
            return info;
        }
        info.executable = QStringLiteral("/games/spacewar/spacewar.exe");
        info.workingDirectory = QStringLiteral("/games/spacewar");
        info.arguments = {QStringLiteral("-windowed")};
        info.argumentsPrefix = {QStringLiteral("--prefix")};
        info.wineDllOverrides = QStringLiteral("steam_api64=n,b");
        info.environmentExtras.insert(QStringLiteral("SteamAppId"), QStringLiteral("480"));
        return info;
    }

    InstallResult startOwnedDownload(
        const InstallContext& ctx,
        const std::function<void(const OwnedDownloadProgress&)>& onProgress) const override
    {
        OwnedDownloadProgress progress;
        progress.percent = 50;
        progress.detail = QStringLiteral("Downloading depots");
        progress.status = QStringLiteral("downloading");
        onProgress(progress);
        // Tests read back what a restarted download was given.
        if (ctx.jobId.startsWith(QStringLiteral("echo-")))
            return {false, {}, QStringList{ctx.targetPath, ctx.downloadPath, ctx.magnetUri, ctx.installMode,
                                           ctx.selectedAddonIds.join(QLatin1Char(','))}.join(QLatin1Char('|'))};
        if (ctx.jobId == QStringLiteral("paused-transfer"))
            stopped.tryAcquire(1, 15000);
        return result();
    }

    void cancelOwnedDownload(const QString& id) const override
    {
        if (id == QStringLiteral("paused-transfer"))
            stopped.release();
    }

    QVector<GameLaunchOption> launchOptions(const LibraryGame& game) const override
    {
        if (game.id.startsWith(QStringLiteral("plugin-launch-option-"))) {
            if (game.id.endsWith(QStringLiteral("-empty")))
                return {};
            const QDir dir(game.installPath);
            GameLaunchOption first;
            first.id = QStringLiteral("first");
            first.executable = dir.filePath(QStringLiteral("PluginFirst.bin"));
            GameLaunchOption preferred;
            preferred.id = QStringLiteral("default");
            preferred.executable = dir.filePath(QStringLiteral("PluginDefault.bin"));
            preferred.isDefault = true;
            GameLaunchOption selected;
            selected.id = QStringLiteral("selected");
            selected.executable = dir.filePath(QStringLiteral("dowser.exe"));
            return {first, preferred, selected};
        }
        GameLaunchOption option;
        option.id = QStringLiteral("dx11");
        option.title = QStringLiteral("DirectX 11");
        option.executable = QStringLiteral("/games/spacewar/spacewar.exe");
        option.workingDirectory = QStringLiteral("/games/spacewar");
        option.arguments = {QStringLiteral("-dx11")};
        option.type = QStringLiteral("default");
        option.isDefault = true;
        return {option};
    }

private:
    mutable QSemaphore stopped;
    static InstallResult result()
    {
        InstallResult result;
        result.success = true;
        result.installPath = QStringLiteral("/games/spacewar");
        result.error = QStringLiteral("No error");
        return result;
    }

    static InstallAnalysis analysis()
    {
        InstallAnalysis analysis;
        analysis.methodId = QStringLiteral("portable");
        analysis.detail = QStringLiteral("Looks portable");
        analysis.confidence = 10;
        analysis.canInstall = true;
        return analysis;
    }
};

} // namespace

extern "C" {

ARACHNEL_PLUGIN_EXPORT int arachnel_plugin_source_ext_version()
{
    return qEnvironmentVariableIsSet("SPROUT_TEST_DESCRIPTOR") ? ARACHNEL_PLUGIN_SOURCE_EXT_VERSION : 0;
}

static int returnJson(const QByteArray& json, char** out, size_t* len)
{
    *len = static_cast<size_t>(json.size());
    *out = static_cast<char*>(std::malloc(*len + 1));
    std::memcpy(*out, json.constData(), *len + 1);
    return 0;
}

ARACHNEL_PLUGIN_EXPORT int arachnel_plugin_catalog_source(ISourcePlugin*, char** out, size_t* len)
{
    return returnJson(qgetenv("SPROUT_TEST_DESCRIPTOR"), out, len);
}

ARACHNEL_PLUGIN_EXPORT int arachnel_plugin_normalize_rows(ISourcePlugin*, const char* rows,
                                                         size_t size, char** out, size_t* len)
{
    return returnJson("{\"supersedes\":[\"old\"],\"entries\":" + QByteArray(rows, size) + '}', out, len);
}

ARACHNEL_PLUGIN_EXPORT void arachnel_plugin_source_free(char* p)
{
    std::free(p);
}

// Optional installed-update probe, opt-in via env so the default fixture still behaves like an
// old plugin that does not export the extension.
ARACHNEL_PLUGIN_EXPORT int arachnel_plugin_update_probe_ext_version()
{
    return qEnvironmentVariableIntValue("SPROUT_TEST_UPDATE_PROBE") > 0
               ? ARACHNEL_PLUGIN_UPDATE_PROBE_EXT_VERSION
               : 0;
}

ARACHNEL_PLUGIN_EXPORT int arachnel_plugin_probe_update(ISourcePlugin*, const char*, size_t,
                                                        char** out, size_t* len)
{
    if (!out || !len)
        return -1;
    *out = nullptr;
    *len = 0;
    if (qEnvironmentVariableIsSet("SPROUT_TEST_UPDATE_PROBE_FAIL"))
        return -7;
    QByteArray result = qgetenv("SPROUT_TEST_UPDATE_PROBE_RESULT");
    if (result.isEmpty())
        result = "{\"result\":\"error\"}";
    return returnJson(result, out, len);
}

ARACHNEL_PLUGIN_EXPORT int arachnel_plugin_api_version()
{
    return ARACHNEL_PLUGIN_API_VERSION;
}

ARACHNEL_PLUGIN_EXPORT int arachnel_plugin_catalog_entry_size()
{
    return static_cast<int>(sizeof(CatalogEntry));
}

ARACHNEL_PLUGIN_EXPORT int arachnel_plugin_interface_revision()
{
    return ARACHNEL_PLUGIN_INTERFACE_REVISION;
}

ARACHNEL_PLUGIN_EXPORT void arachnel_plugin_abi_sizes(ArachnelAbiSizes* out)
{
    arachnel_fill_abi_sizes(out);
    if (qEnvironmentVariableIsSet("SPROUT_TEST_WRONG_OPTION_SIZE"))
        ++out->gameLaunchOption;
}

ARACHNEL_PLUGIN_EXPORT ISourcePlugin* arachnel_plugin_create(const char*)
{
    return new LiteralPlugin();
}

ARACHNEL_PLUGIN_EXPORT void arachnel_plugin_destroy(ISourcePlugin* plugin)
{
    delete plugin;
}

ARACHNEL_PLUGIN_EXPORT int arachnel_plugin_catalog_json(ISourcePlugin*, char** out_utf8,
                                                       size_t* out_len)
{
    static const char json[] = R"({"entries":[]})";
    *out_utf8 = static_cast<char*>(std::malloc(sizeof(json)));
    std::memcpy(*out_utf8, json, sizeof(json));
    *out_len = sizeof(json) - 1;
    return 0;
}

ARACHNEL_PLUGIN_EXPORT void arachnel_plugin_catalog_json_free(char* p)
{
    std::free(p);
}

} // extern "C"
