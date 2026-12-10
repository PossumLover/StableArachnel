#include "process_exit.h"

#include <cstdio>
#include <cstdlib>

#ifdef _WIN32
#include <windows.h>
#endif

namespace arachnel {

void leaveProcess(int exitCode)
{
    std::fflush(nullptr);
#ifdef _WIN32
    // _Exit still runs every DLL's cleanup on Windows, and Qt's deletes objects there.
    TerminateProcess(GetCurrentProcess(), static_cast<UINT>(exitCode));
#endif
    std::_Exit(exitCode);
}

} // namespace arachnel
