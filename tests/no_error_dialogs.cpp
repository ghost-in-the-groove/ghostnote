// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Linked into every Catch2 test executable. A test that breaks the heap, fails
// a runtime check or aborts must fail at once with what went wrong on stderr.
// On Windows the debug runtime shows a dialog instead ("HEAP CORRUPTION
// DETECTED", "abort() has been called"), which holds the test until CTest's
// timeout, and with tests run one per core the dialogs pile up by the dozen.
// Set before main(), so that it holds for the whole run.

#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <crtdbg.h>
#include <windows.h>

#include <cstdlib>
#include <initializer_list>
#endif

namespace ghostnote::tests {
namespace {

#ifdef _WIN32
[[maybe_unused]] const bool kNoErrorDialogs = [] {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#ifdef _DEBUG
    // The debug runtime's reports; a release runtime makes none.
    for (const int kind : {_CRT_WARN, _CRT_ERROR, _CRT_ASSERT}) {
        _CrtSetReportMode(kind, _CRTDBG_MODE_FILE | _CRTDBG_MODE_DEBUG);
        _CrtSetReportFile(kind, _CRTDBG_FILE_STDERR);
    }
#endif
    return true;
}();
#endif

} // namespace
} // namespace ghostnote::tests
