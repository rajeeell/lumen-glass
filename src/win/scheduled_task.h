// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0
//
// The few Task Scheduler calls Lumen Glass needs, for tasks in the root
// folder. COM must be initialized on the calling thread.

#pragma once

#include <windows.h>

#include <string>

namespace lumen {

// The signed-in user's SID as text (S-1-5-21-...), or empty.
std::wstring CurrentUserSid();

// Creates the task, or replaces it, from its XML definition. Needs
// administrator rights.
HRESULT RegisterTaskXml(const std::wstring& name, const std::wstring& xml);

// Starts the task now. The user a task runs as may start it.
HRESULT RunTask(const std::wstring& name);

// Deletes the task. Needs administrator rights. S_FALSE if there was none.
HRESULT DeleteTask(const std::wstring& name);

// The program and arguments of the task's first action.
HRESULT TaskAction(const std::wstring& name, std::wstring& path, std::wstring& arguments);

} // namespace lumen
