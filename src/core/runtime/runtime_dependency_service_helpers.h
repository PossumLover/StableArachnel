namespace {

constexpr auto kSteamCmdInfo = "https://api.steamcmd.net/v1/info/";

#if defined(Q_OS_WIN)
void hideProcessWindow(QProcess& process)
{
    process.setCreateProcessArgumentsModifier(
        [](QProcess::CreateProcessArguments* args) { args->flags |= CREATE_NO_WINDOW; });
}
#endif

// Blocking GET that must NOT run a nested event loop on the GUI/QML thread.
// Nested QEventLoop::exec() from Button.onClicked / property bindings aborts with:
// "Object destroyed while one of its QML signal handlers is in progress".
QByteArray httpGetBlocking(QNetworkAccessManager* network, const QUrl& url, int timeoutMs,
                           QString* errorOut, const std::atomic_bool* cancelled = nullptr)
{
    if ((cancelled && cancelled->load()) || QThread::isMainThread()) {
        if (errorOut) *errorOut = QStringLiteral("Runtime request not started");
        return {};
    }
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Arachnel/0.1"));
    request.setTransferTimeout(timeoutMs);
    QScopedPointer<QNetworkReply> reply(network->get(request));
    QEventLoop loop;
    QTimer poll;
    QObject::connect(reply.data(), &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
        if (cancelled && cancelled->load()) loop.quit();
    });
    poll.start(100);
    QTimer::singleShot(timeoutMs, &loop, &QEventLoop::quit);
    if (!reply->isFinished()) loop.exec();
    if (!reply->isFinished()) reply->abort();
    if (reply->error() == QNetworkReply::NoError) return reply->readAll();
    if (errorOut) *errorOut = reply->errorString();
    return {};
}

/** Windows programs start with "MZ"; a login or error page saved under an .exe name does not. */
bool isWindowsProgram(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) && file.read(2) == "MZ";
}

bool downloadInstallerBlocking(QNetworkAccessManager* network, const QUrl& url,
                               const QString& destination, QString* errorOut, const std::atomic_bool* cancelled)
{
    const QByteArray body = httpGetBlocking(network, url, 120000, errorOut, cancelled);
    if (body.isEmpty())
        return false;
    if (!body.startsWith("MZ")) {
        if (errorOut)
            *errorOut = QCoreApplication::translate("Core", "The download from %1 is not an installer. Check your "
                                                            "internet connection and try again.").arg(url.host());
        return false;
    }

    QSaveFile file(destination);
    if (!file.open(QIODevice::WriteOnly) || file.write(body) != body.size() || !file.commit()) {
        if (errorOut)
            *errorOut = QCoreApplication::translate("Core", "Could not write file: %1")
                            .arg(destination);
        return false;
    }
    return true;
}

bool installerExitOk(int exitCode, const QString& installerPath = {})
{
    if (exitCode == 0 || exitCode == 1638 || exitCode == 3010)
        return true;
    // DXSETUP often returns 247 under Proton/Wine even when DLLs were registered.
    if (exitCode == 247 && installerPath.toLower().contains(QStringLiteral("dxsetup.exe")))
        return true;
    return false;
}

bool runSilentInstaller(const QString& program, const QStringList& args, const QString& workDir,
                        const QProcessEnvironment& env, int* exitCodeOut, QString* errorOut,
                        const QString& errorLabel, const std::atomic_bool* cancelled)
{
    const QString label = errorLabel.isEmpty() ? program : errorLabel;
    QProcess process;
    process.setProgram(program);
    process.setArguments(args);
    process.setProcessEnvironment(env);
    if (!workDir.isEmpty())
        process.setWorkingDirectory(workDir);
#if defined(Q_OS_WIN)
    hideProcessWindow(process);
#endif
    process.start();
    if (!process.waitForStarted(15000)) {
        if (errorOut)
            *errorOut = QCoreApplication::translate("Core", "Could not start installer: %1")
                            .arg(label);
        return false;
    }
    if (!waitForRuntimeInstaller(process, cancelled, QDeadlineTimer(600000))) {
        if (errorOut) {
            *errorOut = cancelled && cancelled->load()
                ? QCoreApplication::translate("Core", "Installer cancelled: %1").arg(label)
                : QCoreApplication::translate("Core", "Installer timed out: %1").arg(label);
        }
        return false;
    }
    const int code = process.exitCode();
    if (exitCodeOut)
        *exitCodeOut = code;
    if (!installerExitOk(code, label)) {
        if (errorOut)
            *errorOut = QCoreApplication::translate("Core", "Installer failed (%1): %2")
                            .arg(code)
                            .arg(label);
        return false;
    }
    return true;
}

bool isWindowsRuntimeDepot(const RuntimeDepotRef& depot)
{
    const QString os = depot.osList.trimmed().toLower();
    return os.isEmpty() || os == QStringLiteral("windows");
}

#if defined(Q_OS_WIN)
bool isVcRedist2015Installed(bool wantX64)
{
    const QStringList roots = {
        QStringLiteral("HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall"),
        QStringLiteral(
            "HKEY_LOCAL_MACHINE\\SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Uninstall"),
    };
    const QString needle =
        wantX64 ? QStringLiteral("Microsoft Visual C++ 2015-2022 Redistributable (x64)")
                : QStringLiteral("Microsoft Visual C++ 2015-2022 Redistributable (x86)");

    for (const QString& root : roots) {
        QSettings settings(root, QSettings::NativeFormat);
        for (const QString& key : settings.childGroups()) {
            settings.beginGroup(key);
            const QString name = settings.value(QStringLiteral("DisplayName")).toString();
            settings.endGroup();
            if (name.contains(needle))
                return true;
        }
    }
    return false;
}

bool isDepotInstalledInRegistry(const QString& depotId)
{
    QSettings commonRedist(
        QStringLiteral("HKEY_LOCAL_MACHINE\\SOFTWARE\\WOW6432Node\\Valve\\Steam\\Apps\\CommonRedist"),
        QSettings::NativeFormat);
    if (commonRedist.contains(depotId))
        return commonRedist.value(depotId).toInt() != 0;

    QSettings commonRedistNative(
        QStringLiteral("HKEY_LOCAL_MACHINE\\SOFTWARE\\Valve\\Steam\\Apps\\CommonRedist"),
        QSettings::NativeFormat);
    if (commonRedistNative.contains(depotId))
        return commonRedistNative.value(depotId).toInt() != 0;
    return false;
}
#endif

QString steamCommonRedistRoot()
{
    const QString discovered = findSteamworksCommonRedistRoot();
    if (!discovered.isEmpty())
        return discovered;
#if defined(Q_OS_WIN)
    QSettings steam(QStringLiteral("HKEY_CURRENT_USER\\Software\\Valve\\Steam"),
                    QSettings::NativeFormat);
    const QString steamPath = steam.value(QStringLiteral("SteamPath")).toString();
    if (steamPath.isEmpty())
        return {};
    return QDir(steamPath).filePath(
        QStringLiteral("steamapps/common/Steamworks Shared/_CommonRedist"));
#else
    return {};
#endif
}

bool downloadCdnFallbackInstaller(QNetworkAccessManager* network, const QString& depotId,
                                  const QString& destination, QString* errorOut, const std::atomic_bool* cancelled)
{
    QUrl url;
    // VC only: Steam's bundled 2015-era packages are stale for modern depots; use aka.ms.
    if (RuntimeDepotCatalog::isX64VcDepotId(depotId)
        || RuntimeDepotCatalog::isModernVcDepotId(depotId))
        url = QUrl(QStringLiteral("https://aka.ms/vs/17/release/vc_redist.x64.exe"));
    else if (RuntimeDepotCatalog::isVcDepotId(depotId))
        url = QUrl(QStringLiteral("https://aka.ms/vs/17/release/vc_redist.x86.exe"));
    else
        return false;

    return downloadInstallerBlocking(network, url, destination, errorOut, cancelled);
}

QProcessEnvironment protonEnvForGame(ProtonManager* protonManager, SettingsStore* settings,
                                     const QString& gameId, const QString& gameProtonId = {})
{
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.remove(QStringLiteral("LD_LIBRARY_PATH"));
    env.remove(QStringLiteral("STEAM_RUNTIME"));
    env.remove(QStringLiteral("STEAM_RUNTIME_LIBRARY_PATH"));
    env.insert(QStringLiteral("STEAM_COMPAT_CLIENT_INSTALL_PATH"),
               protonManager->steamCompatClientPath());
    env.insert(QStringLiteral("STEAM_COMPAT_DATA_PATH"),
               protonManager->compatDataPathForGame(gameId));
    env.insert(QStringLiteral("WINEDEBUG"), QStringLiteral("-all"));
    const QString protonId = settings->resolvedProtonId(gameProtonId, *protonManager);
    const QString installDir = protonManager->installDirForId(protonId);
    if (!installDir.isEmpty())
        env.insert(QStringLiteral("PROTON_PATH"), installDir);
    return env;
}

QStringList silentArgsForInstaller(const QString& installerPath)
{
    const QString lower = installerPath.toLower();
    if (lower.contains(QStringLiteral("dxsetup.exe")))
        return {QStringLiteral("/silent")};
    if (lower.contains(QStringLiteral("websetup"))
        || lower.contains(QStringLiteral("dxwebsetup")))
        return {};
    if (lower.contains(QStringLiteral("oalinst")))
        return {QStringLiteral("/s")};
    if (lower.contains(QStringLiteral("ndp48")) || lower.contains(QStringLiteral("dotnet")))
        return {QStringLiteral("/q"), QStringLiteral("/norestart")};
    return {QStringLiteral("/install"), QStringLiteral("/quiet"), QStringLiteral("/norestart")};
}

QString resolveSteamAppIdFromTitle(QNetworkAccessManager* network, const QString& title, const std::atomic_bool* cancelled)
{
    if (title.trimmed().isEmpty())
        return {};

    QUrl url(QStringLiteral("https://store.steampowered.com/api/storesearch/"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("term"), title.trimmed());
    query.addQueryItem(QStringLiteral("l"), QStringLiteral("english"));
    query.addQueryItem(QStringLiteral("cc"), QStringLiteral("US"));
    url.setQuery(query);

    QString error;
    const QByteArray body = httpGetBlocking(network, url, 15000, &error, cancelled);
    if (body.isEmpty())
        return {};

    const QJsonObject root = QJsonDocument::fromJson(body).object();
    const QJsonArray items = root.value(QStringLiteral("items")).toArray();
    const QString titleLower = title.trimmed().toLower();
    for (const QJsonValue& value : items) {
        const QJsonObject item = value.toObject();
        if (item.value(QStringLiteral("name")).toString().trimmed().toLower() == titleLower)
            return QString::number(item.value(QStringLiteral("id")).toInt());
    }
    if (!items.isEmpty())
        return QString::number(items.first().toObject().value(QStringLiteral("id")).toInt());
    return {};
}

QStringList installerNamesForDepot(const QString& depotId)
{
    // Secondary tree-walk fallback + VC CDN filename only.
    if (depotId == QStringLiteral("228990"))
        return {QStringLiteral("DXSETUP.exe")};
    if (RuntimeDepotCatalog::isModernVcDepotId(depotId)
        || RuntimeDepotCatalog::isX64VcDepotId(depotId))
        return {QStringLiteral("vc_redist.x64.exe")};
    if (RuntimeDepotCatalog::isVcDepotId(depotId))
        return {QStringLiteral("vc_redist.x86.exe"), QStringLiteral("vcredist_x86.exe")};
    if (RuntimeDepotCatalog::isOpenALDepotId(depotId))
        return {QStringLiteral("oalinst.exe")};
    return {};
}

bool depotHasCdnFallback(const QString& depotId)
{
    return RuntimeDepotCatalog::isVcDepotId(depotId);
}

QString findInstallerInTree(const QString& root, const QString& depotId)
{
    const QStringList names = installerNamesForDepot(depotId);
    if (names.isEmpty())
        return {};

    for (const QString& name : names) {
        QDirIterator it(root, {name}, QDir::Files, QDirIterator::Subdirectories);
        if (it.hasNext())
            return it.next();
    }
    return {};
}

QString findSteamCommonRedistInstaller(const QString& depotId)
{
    // Bundled Steam _CommonRedist VC is stale for modern unified 2015-2022 depots.
    if (RuntimeDepotCatalog::isModernVcDepotId(depotId))
        return {};

    const QString root = steamCommonRedistRoot();
    if (root.isEmpty())
        return {};

    for (const QString& name : installerNamesForDepot(depotId)) {
        QDirIterator it(root, {name}, QDir::Files, QDirIterator::Subdirectories);
        if (it.hasNext())
            return it.next();
    }
    return {};
}

bool prefixFileExists(const QString& prefixDir, const QString& wineRelativePath)
{
    const QString base = prefixDir + QStringLiteral("/drive_c/");
    const QStringList candidates = {
        base + wineRelativePath,
        base + wineRelativePath.toLower(),
    };
    for (const QString& path : candidates) {
        if (QFileInfo::exists(path))
            return true;
    }

    const QString fileName = QFileInfo(wineRelativePath).fileName();
    if (fileName.isEmpty())
        return false;

    QDirIterator it(prefixDir + QStringLiteral("/drive_c"), {fileName}, QDir::Files,
                    QDirIterator::Subdirectories);
    return it.hasNext();
}

/** Real MSVC CRT DLLs are ~80KB+; Proton/Wine often ships tiny stubs that pass existence checks. */
bool prefixHasRealCrtDll(const QString& prefixDir, const QString& wineRelativePath)
{
    constexpr qint64 kMinRealCrtBytes = 40 * 1024;
    // Only this folder counts: the 32-bit and 64-bit DLLs share their names, and programs bring
    // copies of their own. Its case varies.
    QStringList paths{prefixDir + QStringLiteral("/drive_c")};
    for (const QString& part : wineRelativePath.split(QLatin1Char('/'), Qt::SkipEmptyParts)) {
        QStringList next;
        for (const QString& path : std::as_const(paths)) {
            const QStringList names = QDir(path).entryList(QDir::AllEntries | QDir::Hidden | QDir::System
                                                           | QDir::NoDotAndDotDot);
            for (const QString& name : names) {
                if (name.compare(part, Qt::CaseInsensitive) == 0)
                    next.append(path + QLatin1Char('/') + name);
            }
        }
        paths = next;
    }
    return std::any_of(paths.cbegin(), paths.cend(), [](const QString& path) {
        const QFileInfo info(path);
        return info.isFile() && info.size() >= kMinRealCrtBytes;
    });
}

bool isVcRedist2015InstalledInPrefix(const QString& prefixDir, bool wantX64)
{
    const QStringList needles =
        wantX64 ? QStringList{QStringLiteral("Microsoft Visual C++ 2015-2022 Redistributable (x64)"),
                              QStringLiteral("Visual C++ 2022 X64 Minimum Runtime"),
                              QStringLiteral("Visual C++ 2019 X64 Minimum Runtime")}
                : QStringList{QStringLiteral("Microsoft Visual C++ 2015-2022 Redistributable (x86)"),
                              QStringLiteral("Visual C++ 2022 X86 Minimum Runtime"),
                              QStringLiteral("Visual C++ 2019 X86 Minimum Runtime")};

    bool regHit = false;
    for (const QString& regName :
         {QStringLiteral("user.reg"), QStringLiteral("system.reg")}) {
        QFile file(prefixDir + QLatin1Char('/') + regName);
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString regText = QString::fromUtf8(file.readAll());
        for (const QString& needle : needles) {
            if (regText.contains(needle)) {
                regHit = true;
                break;
            }
        }
        if (regHit)
            break;
    }

    // Proton 10 often ships stub vcruntime140.dll; require real CRT sizes, not placeholders.
    const QString sys = wantX64 ? QStringLiteral("Windows/System32/")
                                : QStringLiteral("Windows/SysWOW64/");
    const QStringList required = {
        sys + QStringLiteral("vcruntime140.dll"),
        sys + QStringLiteral("msvcp140.dll"),
    };
    for (const QString& rel : required) {
        if (!prefixHasRealCrtDll(prefixDir, rel))
            return false;
    }
    // Prefer extended CRT when present; uninstall registration alone is also enough
    // once the core DLLs are real (not stubs).
    const bool hasExtended =
        prefixHasRealCrtDll(prefixDir, sys + QStringLiteral("vcruntime140_1.dll"))
        || prefixHasRealCrtDll(prefixDir, sys + QStringLiteral("msvcp140_1.dll"));
    return regHit || hasExtended;
}

bool isDirectXRedistInstalledInPrefix(const QString& prefixDir)
{
    return prefixFileExists(prefixDir, QStringLiteral("Windows/System32/d3dx9_43.dll"));
}

bool isDotNetInstalledInPrefix(const QString& prefixDir)
{
    // Wine-Mono / Framework 4.x - either layout is enough for Stardew-class titles.
    const QStringList markers = {
        QStringLiteral("Windows/Microsoft.NET/Framework64/v4.0.30319/mscorlib.dll"),
        QStringLiteral("Windows/Microsoft.NET/Framework/v4.0.30319/mscorlib.dll"),
        QStringLiteral("windows/Microsoft.NET/Framework64/v4.0.30319/mscorlib.dll"),
        QStringLiteral("windows/Microsoft.NET/Framework/v4.0.30319/mscorlib.dll"),
    };
    for (const QString& rel : markers) {
        if (prefixFileExists(prefixDir, rel))
            return true;
    }
    return false;
}

bool isOpenALInstalledInPrefix(const QString& prefixDir)
{
    return prefixFileExists(prefixDir, QStringLiteral("Windows/System32/OpenAL32.dll"))
           || prefixFileExists(prefixDir, QStringLiteral("Windows/SysWOW64/OpenAL32.dll"));
}

bool isDepotSatisfiedByHasRunKey(const QString& depotId, const QString& prefixDir)
{
    const RedistInstallPlan plan = buildRedistInstallPlan(depotId);
    // Plan may have empty steps if installers are missing; still parse HasRunKey from script.
    if (plan.scriptAbsolutePath.isEmpty())
        return false;
    QFile file(plan.scriptAbsolutePath);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    const QVector<RedistInstallStep> steps =
        parseInstallScriptRunProcess(QString::fromUtf8(file.readAll()));
    for (const RedistInstallStep& step : steps) {
        if (!step.hasRunKey.isEmpty() && prefixHasRunKey(prefixDir, step.hasRunKey))
            return true;
    }
    return false;
}

/** Present once the depot's installers have succeeded in this prefix. It is kept inside the prefix
 *  so that it disappears along with what they installed. */
QString depotMarkerInPrefix(const QString& depotId, const QString& prefixDir)
{
    return prefixDir + QStringLiteral("/.sprout-runtimes/") + depotId;
}

bool isDepotInstalledInPrefix(const RuntimeDepotRef& depot, const QString& prefixDir)
{
    // Steam's own record. Modern VC++ is installed from Microsoft instead, so it has to be looked for.
    if (!RuntimeDepotCatalog::isModernVcDepotId(depot.depotId)
        && isDepotSatisfiedByHasRunKey(depot.depotId, prefixDir))
        return true;
    if (RuntimeDepotCatalog::isVcDepotId(depot.depotId))
        return isVcRedist2015InstalledInPrefix(prefixDir,
                                               RuntimeDepotCatalog::isX64VcDepotId(depot.depotId));
    // Written when the installers succeeded but left nothing the checks below can find.
    if (QFileInfo::exists(depotMarkerInPrefix(depot.depotId, prefixDir)))
        return true;
    if (depot.depotId == QStringLiteral("228990"))
        return isDirectXRedistInstalledInPrefix(prefixDir);
    if (RuntimeDepotCatalog::isDotNetDepotId(depot.depotId))
        return isDotNetInstalledInPrefix(prefixDir);
    if (RuntimeDepotCatalog::isOpenALDepotId(depot.depotId))
        return isOpenALInstalledInPrefix(prefixDir);
    return false;
}

} // namespace
