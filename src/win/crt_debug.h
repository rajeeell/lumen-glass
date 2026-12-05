// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0
//
// Debug builds only. The C runtime's debug heap reports heap corruption and
// failed assertions in a dialog box, and waits for someone to click it. In a
// test nobody does, so the run hangs instead of failing. This sends those
// reports to stderr and the debugger, then ends the process with a known
// exit code.

#pragma once

#if defined(_DEBUG) && !defined(__SANITIZE_ADDRESS__)

#include <windows.h>

#include <crtdbg.h>
#include <cstdio>

namespace lumen {

namespace detail {

inline int g_crtErrorExitCode = 1;

inline int __cdecl CrtReportHook(int reportType, char* message, int* returnValue) {
    if (reportType == _CRT_WARN) return FALSE; // warnings (leak dumps) go to the debugger as usual
    if (message) {
        OutputDebugStringA(message);
        std::fputs(message, stderr);
        std::fflush(stderr);
    }
    if (returnValue) *returnValue = 0;
    TerminateProcess(GetCurrentProcess(), static_cast<UINT>(g_crtErrorExitCode));
    return TRUE;
}

} // namespace detail

// Call once, first thing in main.
inline void ExitOnCrtErrors(int exitCode) {
    detail::g_crtErrorExitCode = exitCode;
    _CrtSetReportHook2(_CRT_RPTHOOK_INSTALL, &detail::CrtReportHook);
}

} // namespace lumen

#endif
