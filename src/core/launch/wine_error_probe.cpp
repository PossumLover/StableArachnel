#include "wine_error_probe.h"

#include "process_tracker.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <QString>

#if defined(Q_OS_WIN)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <tlhelp32.h>
#elif defined(ARACHNEL_HAVE_X11)
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#endif

namespace arachnel::core {

namespace {

bool titleLooksLikeError(const QString& title)
{
    const QString t = title.trimmed();
    if (t.isEmpty())
        return false;
    const QString lower = t.toLower();
    if (lower.contains(QLatin1String("crash")))
        return false;
    // SteamFix splash / injector is not a crash dialog.
    if (lower == QLatin1String("injector"))
        return false;
    return lower == QLatin1String("error")
        || lower.contains(QLatin1String("error code"))
        || lower.contains(QLatin1String("fatal error"))
        || lower.contains(QLatin1String("self-protection"))
        || lower.contains(QLatin1String("protection failed"))
        || lower.contains(QStringLiteral("ошибка"));
}

QString normalizedProcessPath(QString path, bool windows)
{
    if (windows)
        path.replace(QLatin1Char('\\'), QLatin1Char('/'));
    return path.isEmpty() ? QString() : QDir::cleanPath(path);
}

bool processPathInInstall(const QString& path, const QStringList& installRoots, bool windows)
{
    const Qt::CaseSensitivity sensitivity = windows ? Qt::CaseInsensitive : Qt::CaseSensitive;
    const QString normalized = normalizedProcessPath(path, windows);
    if (normalized.isEmpty())
        return false;
    for (const QString& root : installRoots) {
        const QString install = normalizedProcessPath(root, windows);
        if (install.isEmpty())
            continue;
        const QString prefix = install.endsWith(QLatin1Char('/')) ? install : install + QLatin1Char('/');
        if (normalized.compare(install, sensitivity) == 0 || normalized.startsWith(prefix, sensitivity))
            return true;
    }
    return false;
}

bool isWineRuntime(const QString& executable)
{
    const QString name = executable.section(QLatin1Char('/'), -1);
    return name == QLatin1String("wine") || name == QLatin1String("wine64")
        || name == QLatin1String("wine-preloader") || name == QLatin1String("wine64-preloader")
        || name == QLatin1String("wineserver") || name == QLatin1String("proton");
}

bool isNativeInterpreter(const QString& executable)
{
    static const QRegularExpression interpreter(
        QStringLiteral("\\A(?:python|mono|java|bash|sh|node|love)(?:\\.?[0-9]+(?:\\.[0-9]+)*)?\\z"));
    return interpreter.match(executable.section(QLatin1Char('/'), -1)).hasMatch();
}

QString wineArgumentPath(QString argument)
{
    // Wine maps the Unix filesystem to Z: by default.
    if (argument.startsWith(QLatin1String("Z:\\"), Qt::CaseInsensitive)
        || argument.startsWith(QLatin1String("Z:/"), Qt::CaseInsensitive)) {
        argument.remove(0, 2);
        argument.replace(QLatin1Char('\\'), QLatin1Char('/'));
    }
    return argument;
}

bool launchArgumentMatches(const QString& argument, const QString& installCwd,
                           const QStringList& installRoots)
{
    QString path = wineArgumentPath(argument);
    if (path.startsWith(QLatin1Char('/')))
        return processPathInInstall(path, installRoots, false);

    // C: paths inside a Wine prefix are not matched.
    static const QRegularExpression driveLetter(QStringLiteral("^[A-Za-z]:"));
    if (installCwd.isEmpty() || path.startsWith(QLatin1Char('-'))
        || path.startsWith(QLatin1Char('\\')) || driveLetter.match(path).hasMatch()
        || !path.endsWith(QLatin1String(".exe"), Qt::CaseInsensitive))
        return false;

    path.replace(QLatin1Char('\\'), QLatin1Char('/'));
    return processPathInInstall(QDir(installCwd).filePath(path), installRoots, false);
}

#if defined(Q_OS_WIN)
QByteArray winProcessImagePath(DWORD pid)
{
    HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!handle)
        return {};
    wchar_t buf[MAX_PATH * 4] = {};
    DWORD size = MAX_PATH * 4;
    QByteArray out;
    if (QueryFullProcessImageNameW(handle, 0, buf, &size))
        out = QString::fromWCharArray(buf, int(size)).toUtf8();
    CloseHandle(handle);
    return out;
}
#endif

#if !defined(Q_OS_WIN)
QByteArray linuxCmdline(qint64 pid)
{
    QFile file(QStringLiteral("/proc/%1/cmdline").arg(pid));
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return file.readAll();
}

QString linuxProcessLink(qint64 pid, const QString& name)
{
    return QFileInfo(QStringLiteral("/proc/%1/%2").arg(pid).arg(name)).symLinkTarget();
}
#endif

QSet<qint64> relatedPidSet(qint64 launchProcessId, const WineErrorWatchHints& hints)
{
    QSet<qint64> set;
    for (qint64 pid : ProcessTracker::processTreePids(launchProcessId))
        set.insert(pid);

    if (hints.installPath.isEmpty())
        return set;
    QStringList installRoots{hints.installPath};
    const QString canonical = QFileInfo(hints.installPath).canonicalFilePath();
    if (!canonical.isEmpty() && canonical != hints.installPath)
        installRoots.append(canonical);

#if defined(Q_OS_WIN)
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W entry;
        entry.dwSize = sizeof(entry);
        if (Process32FirstW(snap, &entry)) {
            do {
                const qint64 pid = static_cast<qint64>(entry.th32ProcessID);
                if (set.contains(pid))
                    continue;
                const QString exe = QString::fromUtf8(winProcessImagePath(entry.th32ProcessID));
                if (processMatchesLaunch(true, installRoots, exe, {}, {}))
                    set.insert(pid);
            } while (Process32NextW(snap, &entry));
        }
        CloseHandle(snap);
    }
#else
    const QDir proc(QStringLiteral("/proc"));
    const QStringList names = proc.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString& name : names) {
        bool ok = false;
        const qint64 pid = name.toLongLong(&ok);
        if (!ok || pid <= 1 || set.contains(pid))
            continue;
        const QString exe = linuxProcessLink(pid, QStringLiteral("exe"));
        const QString cwd = linuxProcessLink(pid, QStringLiteral("cwd"));
        if (processMatchesLaunch(false, installRoots, exe, cwd, linuxCmdline(pid)))
            set.insert(pid);
    }
#endif
    return set;
}

bool classMatchesHints(const QString& wmClass, const WineErrorWatchHints& hints)
{
    if (wmClass.isEmpty())
        return false;
    const QString lower = wmClass.toLower();
    if (!hints.fakeSteamAppId.isEmpty()) {
        const QString steamClass =
            QStringLiteral("steam_app_%1").arg(hints.fakeSteamAppId.trimmed());
        if (lower.contains(steamClass.toLower()))
            return true;
    }
    QString exe = hints.executableName.trimmed();
    if (exe.endsWith(QLatin1String(".exe"), Qt::CaseInsensitive))
        exe.chop(4);
    if (!exe.isEmpty() && lower.contains(exe.toLower()))
        return true;
    return false;
}

#if defined(Q_OS_WIN)
struct EnumCtx {
    const QSet<qint64>* pids = nullptr;
    const WineErrorWatchHints* hints = nullptr;
    bool found = false;
};

BOOL CALLBACK enumDialogWindows(HWND hwnd, LPARAM lparam)
{
    auto* ctx = reinterpret_cast<EnumCtx*>(lparam);
    if (!ctx || !ctx->pids || ctx->found)
        return FALSE;
    if (!IsWindowVisible(hwnd))
        return TRUE;

    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    const QByteArray image = winProcessImagePath(pid).toLower();
    if (image.contains("unitycrashhandler"))
        return TRUE;
    const bool pidHit = ctx->pids->contains(static_cast<qint64>(pid));

    wchar_t cls[128] = {};
    GetClassNameW(hwnd, cls, 128);
    wchar_t title[512] = {};
    GetWindowTextW(hwnd, title, 512);
    const QString titleStr = QString::fromWCharArray(title);
    const QString classStr = QString::fromWCharArray(cls);
    const bool errorTitle = titleLooksLikeError(titleStr);
    const bool classHit = ctx->hints && classMatchesHints(classStr, *ctx->hints);

    // Only treat error UI from this launch. A random desktop MessageBox with
    // "error" in the title used to kill Super Meat Boy right after Play.
    if (errorTitle && (pidHit || classHit)) {
        ctx->found = true;
        return FALSE;
    }
    return TRUE;
}
#endif

#if defined(Q_OS_WIN)
/** A control's text from another process, without waiting on a hung window. */
QString controlText(HWND control)
{
    if (!control)
        return {};
    wchar_t buffer[1024] = {};
    DWORD_PTR copied = 0;
    if (!SendMessageTimeoutW(control, WM_GETTEXT, 1024, reinterpret_cast<LPARAM>(buffer),
                             SMTO_ABORTIFHUNG | SMTO_BLOCK, 500, &copied))
        return {};
    return QString::fromWCharArray(buffer, static_cast<int>(qMin<DWORD_PTR>(copied, 1023)));
}

BOOL CALLBACK appendStaticText(HWND child, LPARAM lparam)
{
    wchar_t cls[32] = {};
    GetClassNameW(child, cls, 32);
    if (QString::fromWCharArray(cls).compare(QLatin1String("Static"), Qt::CaseInsensitive) == 0)
        reinterpret_cast<QString*>(lparam)->append(QLatin1Char('\n') + controlText(child));
    return TRUE;
}

struct SelfProtectionCtx {
    const QSet<qint64>* pids = nullptr;
    bool found = false;
};

BOOL CALLBACK enumSelfProtectionWindows(HWND hwnd, LPARAM lparam)
{
    auto* ctx = reinterpret_cast<SelfProtectionCtx*>(lparam);
    if (!ctx || !ctx->pids || ctx->found)
        return FALSE;
    if (!IsWindowVisible(hwnd))
        return TRUE;

    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (!ctx->pids->contains(static_cast<qint64>(pid)))
        return TRUE;

    wchar_t cls[64] = {};
    GetClassNameW(hwnd, cls, 64);
    if (QString::fromWCharArray(cls) != QLatin1String("#32770"))
        return TRUE;

    // A MessageBox keeps its message in a Static control. GetWindowText can't read another
    // process's controls, so each one is asked for its text with WM_GETTEXT.
    wchar_t title[512] = {};
    GetWindowTextW(hwnd, title, 512);
    QString text = QString::fromWCharArray(title);
    EnumChildWindows(hwnd, appendStaticText, reinterpret_cast<LPARAM>(&text));
    if (text.contains(QLatin1String("Self-protection"), Qt::CaseInsensitive)) {
        ctx->found = true;
        return FALSE;
    }
    return TRUE;
}
#endif

#if defined(ARACHNEL_HAVE_X11)
/**
 * Swallow X errors for the duration of a scan.
 *
 * The scan walks other programs' windows, and any of them can be destroyed between
 * XQueryTree listing it and XGetWindowProperty reading it - which is exactly what
 * happens when the game being watched dies. That produces BadWindow, and Xlib's
 * DEFAULT error handler reacts by calling exit(). Arachnel then quit from inside
 * pollRunningGame(), ran its static destructors, and deadlocked in ~PluginHost ->
 * waitForCatalogAddonEnrich() waiting on a worker that would never run: a frozen
 * window that never came back (seen 2026-09-24 when Core Keeper crashed).
 *
 * A failed read already returns non-Success and is handled as "not a dialog".
 */
int ignoreXError(Display*, XErrorEvent*)
{
    return 0;
}

bool windowIsDialog(Display* dpy, Window win, Atom typeAtom, Atom dialogAtom)
{
    Atom actualType = None;
    int actualFormat = 0;
    unsigned long nitems = 0;
    unsigned long bytesAfter = 0;
    unsigned char* prop = nullptr;
    if (XGetWindowProperty(dpy, win, typeAtom, 0, 16, False, XA_ATOM, &actualType, &actualFormat,
                           &nitems, &bytesAfter, &prop)
            != Success
        || !prop || actualFormat != 32 || nitems < 1) {
        if (prop)
            XFree(prop);
        return false;
    }
    bool hit = false;
    const auto* atoms = reinterpret_cast<const Atom*>(prop);
    for (unsigned long i = 0; i < nitems; ++i) {
        if (atoms[i] == dialogAtom) {
            hit = true;
            break;
        }
    }
    XFree(prop);
    return hit;
}

qint64 windowPid(Display* dpy, Window win, Atom pidAtom)
{
    Atom actualType = None;
    int actualFormat = 0;
    unsigned long nitems = 0;
    unsigned long bytesAfter = 0;
    unsigned char* prop = nullptr;
    if (XGetWindowProperty(dpy, win, pidAtom, 0, 1, False, XA_CARDINAL, &actualType, &actualFormat,
                           &nitems, &bytesAfter, &prop)
            != Success
        || !prop || actualFormat != 32 || nitems < 1) {
        if (prop)
            XFree(prop);
        return 0;
    }
    const auto pid = static_cast<qint64>(*reinterpret_cast<const unsigned long*>(prop));
    XFree(prop);
    return pid;
}

QString windowTitle(Display* dpy, Window win, Atom netNameAtom)
{
    Atom actualType = None;
    int actualFormat = 0;
    unsigned long nitems = 0;
    unsigned long bytesAfter = 0;
    unsigned char* prop = nullptr;
    if (XGetWindowProperty(dpy, win, netNameAtom, 0, 256, False, AnyPropertyType, &actualType,
                           &actualFormat, &nitems, &bytesAfter, &prop)
            == Success
        && prop && nitems > 0) {
        QString title;
        if (actualFormat == 8)
            title = QString::fromUtf8(reinterpret_cast<const char*>(prop), int(nitems));
        else if (actualFormat == 16)
            title = QString::fromUtf16(reinterpret_cast<const char16_t*>(prop), int(nitems));
        XFree(prop);
        if (!title.isEmpty())
            return title;
    } else if (prop) {
        XFree(prop);
    }

    XTextProperty text = {};
    if (XGetWMName(dpy, win, &text) && text.value) {
        char** list = nullptr;
        int count = 0;
        if (Xutf8TextPropertyToTextList(dpy, &text, &list, &count) >= Success && count > 0 && list
            && list[0]) {
            const QString title = QString::fromUtf8(list[0]);
            XFreeStringList(list);
            if (text.value)
                XFree(text.value);
            return title;
        }
        if (list)
            XFreeStringList(list);
        if (text.value)
            XFree(text.value);
    }
    return {};
}

QString windowClass(Display* dpy, Window win)
{
    XClassHint hint = {};
    if (!XGetClassHint(dpy, win, &hint))
        return {};
    QString out;
    if (hint.res_class)
        out = QString::fromLocal8Bit(hint.res_class);
    else if (hint.res_name)
        out = QString::fromLocal8Bit(hint.res_name);
    if (hint.res_name)
        XFree(hint.res_name);
    if (hint.res_class)
        XFree(hint.res_class);
    return out;
}

bool scanWindowTree(Display* dpy, Window win, const QSet<qint64>& pids,
                    const WineErrorWatchHints& hints, Atom pidAtom, Atom typeAtom, Atom dialogAtom,
                    Atom netNameAtom, int depth)
{
    if (depth > 24)
        return false;

    const qint64 pid = windowPid(dpy, win, pidAtom);
    const bool pidHit = pid > 0 && pids.contains(pid);
    const QString title = windowTitle(dpy, win, netNameAtom);
    const QString cls = windowClass(dpy, win);
    const bool errorTitle = titleLooksLikeError(title);
    const bool classHit = classMatchesHints(cls, hints);
    const bool dialog = typeAtom != None && dialogAtom != None
        && windowIsDialog(dpy, win, typeAtom, dialogAtom);

    // Wine MessageBox is often _NET_WM_WINDOW_TYPE_NORMAL with title "Error".
    if ((dialog || errorTitle) && (pidHit || classHit))
        return true;

    Window root = 0;
    Window parent = 0;
    Window* children = nullptr;
    unsigned int nchildren = 0;
    if (!XQueryTree(dpy, win, &root, &parent, &children, &nchildren))
        return false;
    bool found = false;
    for (unsigned int i = 0; i < nchildren && !found; ++i) {
        found = scanWindowTree(dpy, children[i], pids, hints, pidAtom, typeAtom, dialogAtom,
                               netNameAtom, depth + 1);
    }
    if (children)
        XFree(children);
    return found;
}
#endif

} // namespace

bool processMatchesLaunch(bool windows, const QStringList& installRoots,
                          const QString& executablePath, const QString& workingDirectory,
                          const QByteArray& commandLine)
{
    const bool executableMatches = processPathInInstall(executablePath, installRoots, windows);
    if (windows)
        return executableMatches;

    const auto arguments = commandLine.split('\0');
    const bool wine = isWineRuntime(executablePath)
        || isWineRuntime(QFile::decodeName(arguments.value(0)));
    if (executableMatches && !wine)
        return true;
    if (!wine && isNativeInterpreter(executablePath)) {
        const QString script = QFile::decodeName(arguments.value(1));
        return script.startsWith(QLatin1Char('/')) && processPathInInstall(script, installRoots, false);
    }

    const bool cwdMatches = processPathInInstall(workingDirectory, installRoots, false);
    if (!cwdMatches && !wine)
        return false;

    const QString installCwd = cwdMatches ? workingDirectory : QString();
    // Wine rewrites argv[0] to the Windows program it runs (Z:\games\Game\game.exe),
    // so a Wine process's own name is checked too.
    for (qsizetype i = wine ? 0 : 1; i < arguments.size(); ++i) {
        if (launchArgumentMatches(QFile::decodeName(arguments.at(i)), installCwd, installRoots))
            return true;
    }
    return false;
}

QList<qint64> relatedLaunchPids(qint64 launchProcessId, const WineErrorWatchHints& hints)
{
    const QSet<qint64> set = relatedPidSet(launchProcessId, hints);
    return QList<qint64>(set.constBegin(), set.constEnd());
}

bool relatedGameExecutableAlive(qint64 launchProcessId, const WineErrorWatchHints& hints)
{
    const QString exe = hints.executableName.trimmed();
    if (exe.isEmpty())
        return false;
    const QByteArray needle = QFile::encodeName(exe).toLower();
    if (needle.isEmpty())
        return false;

    for (qint64 pid : relatedPidSet(launchProcessId, hints)) {
#if defined(Q_OS_WIN)
        const QByteArray image = winProcessImagePath(static_cast<DWORD>(pid)).toLower();
        if (image.contains(needle))
            return true;
#else
        if (linuxCmdline(pid).toLower().contains(needle))
            return true;
#endif
    }
    return false;
}

bool onlineFixSelfProtectionVisible(qint64 launchProcessId, const WineErrorWatchHints& hints)
{
#if defined(Q_OS_WIN)
    const QSet<qint64> pids = relatedPidSet(launchProcessId, hints);
    if (pids.isEmpty())
        return false;
    SelfProtectionCtx ctx{&pids, false};
    EnumWindows(enumSelfProtectionWindows, reinterpret_cast<LPARAM>(&ctx));
    return ctx.found;
#else
    Q_UNUSED(launchProcessId);
    Q_UNUSED(hints);
    return false;
#endif
}

bool wineErrorDialogVisible(qint64 launchProcessId, const WineErrorWatchHints& hints)
{
    const QSet<qint64> pids = relatedPidSet(launchProcessId, hints);
    if (pids.isEmpty() && hints.fakeSteamAppId.isEmpty() && hints.executableName.isEmpty())
        return false;

#if defined(Q_OS_WIN)
    EnumCtx ctx{&pids, &hints, false};
    EnumWindows(enumDialogWindows, reinterpret_cast<LPARAM>(&ctx));
    return ctx.found;
#elif defined(ARACHNEL_HAVE_X11)
    Display* dpy = XOpenDisplay(nullptr);
    if (!dpy)
        return false;
    // Process-wide in Xlib, so put the previous handler back when done.
    XErrorHandler previousHandler = XSetErrorHandler(ignoreXError);
    const Window root = DefaultRootWindow(dpy);
    const Atom pidAtom = XInternAtom(dpy, "_NET_WM_PID", True);
    const Atom typeAtom = XInternAtom(dpy, "_NET_WM_WINDOW_TYPE", True);
    const Atom dialogAtom = XInternAtom(dpy, "_NET_WM_WINDOW_TYPE_DIALOG", True);
    const Atom netNameAtom = XInternAtom(dpy, "_NET_WM_NAME", True);
    bool found = false;
    if (pidAtom != None || !hints.fakeSteamAppId.isEmpty() || !hints.executableName.isEmpty()) {
        found = scanWindowTree(dpy, root, pids, hints, pidAtom, typeAtom, dialogAtom, netNameAtom,
                               0);
    }
    XSync(dpy, False); // deliver any pending error to ignoreXError, not the old handler
    XSetErrorHandler(previousHandler);
    XCloseDisplay(dpy);
    return found;
#else
    Q_UNUSED(launchProcessId);
    Q_UNUSED(hints);
    return false;
#endif
}

} // namespace arachnel::core
