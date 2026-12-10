#pragma once

namespace arachnel {

/** Flushes stdio and ends the process with no further cleanup: no destructors, no exit handlers
 *  and, on Windows, no DLL cleanup. Everything worth keeping must already be saved. */
[[noreturn]] void leaveProcess(int exitCode);

} // namespace arachnel
