// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0
//
// --unload: what the installer needs before it can replace or remove the
// program's files. The module stays loaded in the shell's processes after
// Lumen Glass quits (idle, see docs/EXPLORER.md), and Windows does not let a
// loaded file be replaced.

#pragma once

namespace lumen {

// Quits the normal copy of Lumen Glass in this session, if one runs, from
// whichever folder. Then ends the shell processes that hold the module.
// Windows starts them again; Explorer's folder windows close. Does nothing to
// a shell that never had the module. Returns false if the copy or one of the
// processes is still there.
bool UnloadFromShell(const wchar_t* controllerClass, const wchar_t* controllerTitle, unsigned quitCommand);

} // namespace lumen
