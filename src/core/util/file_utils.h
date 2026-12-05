#pragma once

#include <QString>

#include <functional>

namespace arachnel::core {

using FileProgressCallback = std::function<void(qint64 bytesDone, qint64 bytesTotal)>;

qint64 pathByteSize(const QString& path);
bool removePathRecursive(const QString& path, QString* errorOut = nullptr);
bool copyPathRecursive(const QString& src, const QString& dst, QString* errorOut = nullptr,
                       const FileProgressCallback& onProgress = {}, qint64* copiedInOut = nullptr,
                       qint64 totalHint = 0);
bool movePathRecursive(const QString& src, const QString& dst, QString* errorOut = nullptr,
                       const FileProgressCallback& onProgress = {}, QString* cleanupWarning = nullptr);
QString relocatePathPrefix(const QString& path, const QString& oldRoot, const QString& newRoot);
/** Rewrite absolute path prefixes inside a text/JSON file (install markers). */
bool rewritePathPrefixInFile(const QString& filePath, const QString& oldRoot,
                             const QString& newRoot);
/** Turn `Bin\Win64\foo.exe` filenames into real directories. Linux-only; 0 on Windows. */
int healWindowsInstallLayout(const QString& installPath);

/** Fix Unity `ScriptingAssemblies.json` leftover bytes when several OS depots share `_Data`. */
int healUnityScriptingAssemblies(const QString& installPath);

/**
 * Quotes one argument for a Windows command line (CommandLineToArgvW rules). Text holding
 * cmd operators (& | < > ^ parentheses) is quoted too, for launches through `cmd /c start`.
 */
QString quoteWindowsArg(const QString& text);

/** Windows PE image bitness: 64, 32, or 0 when the file is not a PE image. */
int peImageBits(const QString& path);

/**
 * Replace `path` with `text` (UTF-8, written byte-for-byte). On failure returns false,
 * fills errorOut, and warns - which lands in run.log - so a write that did not happen
 * is never silent.
 */
bool writeTextFile(const QString& path, const QString& text, QString* errorOut = nullptr);

} // namespace arachnel::core
