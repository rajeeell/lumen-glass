// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0

#include "win/scheduled_task.h"

#include <oleauto.h>
#include <sddl.h>
#include <taskschd.h>
#include <wrl/client.h>

#include <vector>

#include "win/unique_handle.h"

namespace lumen {

namespace {

using Microsoft::WRL::ComPtr;

// A BSTR that frees itself.
class Bstr {
  public:
    explicit Bstr(const std::wstring& text) : value_(SysAllocStringLen(text.data(), static_cast<UINT>(text.size()))) {}
    Bstr() = default;
    ~Bstr() { SysFreeString(value_); }
    Bstr(const Bstr&) = delete;
    Bstr& operator=(const Bstr&) = delete;

    BSTR Get() const { return value_; }
    BSTR* Put() {
        SysFreeString(value_);
        value_ = nullptr;
        return &value_;
    }
    std::wstring Text() const { return value_ ? std::wstring(value_, SysStringLen(value_)) : std::wstring(); }

  private:
    BSTR value_ = nullptr;
};

HRESULT RootFolder(ComPtr<ITaskFolder>& folder) {
    ComPtr<ITaskService> service;
    HRESULT hr = CoCreateInstance(CLSID_TaskScheduler, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&service));
    if (FAILED(hr)) return hr;
    const VARIANT empty{};
    hr = service->Connect(empty, empty, empty, empty);
    if (FAILED(hr)) return hr;
    const Bstr root(L"\\");
    return service->GetFolder(root.Get(), &folder);
}

HRESULT GetTask(const std::wstring& name, ComPtr<IRegisteredTask>& task) {
    ComPtr<ITaskFolder> folder;
    const HRESULT hr = RootFolder(folder);
    if (FAILED(hr)) return hr;
    const Bstr path(name);
    return folder->GetTask(path.Get(), &task);
}

} // namespace

std::wstring CurrentUserSid() {
    HANDLE raw = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &raw)) return {};
    const UniqueHandle token(raw);
    DWORD size = 0;
    GetTokenInformation(token.Get(), TokenUser, nullptr, 0, &size);
    if (size == 0) return {};
    std::vector<BYTE> buffer(size);
    if (!GetTokenInformation(token.Get(), TokenUser, buffer.data(), size, &size)) return {};
    PWSTR text = nullptr;
    if (!ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(buffer.data())->User.Sid, &text)) return {};
    std::wstring sid(text);
    LocalFree(text);
    return sid;
}

HRESULT RegisterTaskXml(const std::wstring& name, const std::wstring& xml) {
    ComPtr<ITaskFolder> folder;
    const HRESULT hr = RootFolder(folder);
    if (FAILED(hr)) return hr;
    const Bstr path(name);
    const Bstr definition(xml);
    const VARIANT empty{};
    ComPtr<IRegisteredTask> task;
    // The principal comes from the definition.
    return folder->RegisterTask(path.Get(), definition.Get(), TASK_CREATE_OR_UPDATE, empty, empty,
                                TASK_LOGON_INTERACTIVE_TOKEN, empty, &task);
}

HRESULT RunTask(const std::wstring& name) {
    ComPtr<IRegisteredTask> task;
    HRESULT hr = GetTask(name, task);
    if (FAILED(hr)) return hr;
    const VARIANT empty{};
    ComPtr<IRunningTask> running;
    return task->Run(empty, &running);
}

HRESULT DeleteTask(const std::wstring& name) {
    ComPtr<ITaskFolder> folder;
    const HRESULT hr = RootFolder(folder);
    if (FAILED(hr)) return hr;
    const Bstr path(name);
    const HRESULT deleted = folder->DeleteTask(path.Get(), 0);
    return deleted == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND) ? S_FALSE : deleted;
}

HRESULT TaskAction(const std::wstring& name, std::wstring& path, std::wstring& arguments) {
    ComPtr<IRegisteredTask> task;
    HRESULT hr = GetTask(name, task);
    if (FAILED(hr)) return hr;
    ComPtr<ITaskDefinition> definition;
    if (FAILED(hr = task->get_Definition(&definition))) return hr;
    ComPtr<IActionCollection> actions;
    if (FAILED(hr = definition->get_Actions(&actions))) return hr;
    ComPtr<IAction> action;
    if (FAILED(hr = actions->get_Item(1, &action))) return hr;
    ComPtr<IExecAction> exec;
    if (FAILED(hr = action.As(&exec))) return hr;
    Bstr text;
    if (FAILED(hr = exec->get_Path(text.Put()))) return hr;
    path = text.Text();
    if (FAILED(hr = exec->get_Arguments(text.Put()))) return hr;
    arguments = text.Text();
    return S_OK;
}

} // namespace lumen
