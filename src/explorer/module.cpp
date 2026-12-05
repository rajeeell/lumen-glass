// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0
//
// lumen-explorer.dll, loaded into explorer.exe through XAML diagnostics.
//
// Windows 11 draws the taskbar with XAML. XAML diagnostics (the API behind
// Visual Studio's Live Visual Tree) loads this DLL into explorer.exe and
// reports every element of the taskbar as it is created or removed. The
// module finds the taskbar's background element and hides it, so what is
// behind the taskbar shows through. Restoring clears our change, which
// brings back exactly what Windows had, including theme changes since.
//
// This code runs inside Explorer, so it follows strict rules:
//   - no exception ever leaves a function Explorer or XAML calls;
//   - XAML objects are only touched on their own UI thread;
//   - nothing runs unless the taskbar changes or the controller asks;
//   - the DLL never unloads (S_FALSE from DllCanUnloadNow), so no thread or
//     callback can ever run code that is gone.

#include <windows.h>
#include <ocidl.h>
#include <unknwn.h>
#include <xamlOM.h>

// windows.h defines GetCurrentTime as a macro, which breaks a XAML method of that name.
#undef GetCurrentTime

#include <winrt/base.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.UI.Core.h>
#include <winrt/Windows.UI.Xaml.h>
#include <winrt/Windows.UI.Xaml.Media.h>

#include <atomic>
#include <cstdio>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "explorer/protocol.h"
#include "core/taskbar_targets.h"

namespace lumen::explorer {

namespace {

namespace wux = winrt::Windows::UI::Xaml;

HMODULE g_module = nullptr;

// ---------------------------------------------------------------------------
// Tree dump, written while the visual tree is replayed.

class TreeDump {
  public:
    void Begin() {
        std::lock_guard lock(mutex_);
        wchar_t temp[MAX_PATH + 1]{};
        if (!GetTempPathW(MAX_PATH + 1, temp)) return;
        const std::wstring dir = std::wstring(temp) + L"LumenGlass";
        CreateDirectoryW(dir.c_str(), nullptr);
        const std::wstring path = dir + L"\\taskbar-tree.txt";
        file_ = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                            FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file_ == INVALID_HANDLE_VALUE) file_ = nullptr;
        Write("# handle parent index children type name\n");
    }

    void Add(const ParentChildRelation& relation, const VisualElement& element) {
        std::lock_guard lock(mutex_);
        if (!file_) return;
        char line[1024];
        const std::string type = Narrow(element.Type);
        const std::string name = Narrow(element.Name);
        std::snprintf(line, sizeof(line), "%llx %llx %u %u %s %s\n", element.Handle, relation.Parent,
                      relation.ChildIndex, element.NumChildren, type.c_str(), name.empty() ? "-" : name.c_str());
        WriteLocked(line);
    }

    void End() {
        std::lock_guard lock(mutex_);
        if (file_) CloseHandle(file_);
        file_ = nullptr;
    }

    bool Active() {
        std::lock_guard lock(mutex_);
        return file_ != nullptr;
    }

  private:
    static std::string Narrow(BSTR text) {
        std::string out;
        if (!text) return out;
        for (const wchar_t* p = text; *p && out.size() < 300; ++p) {
            out.push_back(*p >= 32 && *p < 127 && *p != L' ' ? static_cast<char>(*p) : '_');
        }
        return out;
    }
    void Write(const char* text) {
        if (file_) WriteLocked(text);
    }
    void WriteLocked(const char* text) {
        DWORD written = 0;
        WriteFile(file_, text, static_cast<DWORD>(std::strlen(text)), &written, nullptr);
    }

    std::mutex mutex_;
    HANDLE file_ = nullptr;
};

TreeDump g_dump;

// ---------------------------------------------------------------------------
// The taskbar background elements we change, one per taskbar.

struct Target {
    winrt::weak_ref<wux::UIElement> element;
    winrt::Windows::UI::Core::CoreDispatcher dispatcher{nullptr};
    winrt::Windows::Foundation::IInspectable original{nullptr}; // local Opacity before we changed it
    bool hadLocalValue = false;
    bool applied = false;
};

std::mutex g_targetsMutex;
std::map<InstanceHandle, Target> g_targets;
std::atomic<bool> g_enabled{false};

// Hides or restores every target that belongs to the calling UI thread.
// XAML may call back into us while we change a property, so the lock is
// never held during XAML calls.
void UpdateTargetsOnThisThread() noexcept {
    try {
        std::vector<std::pair<InstanceHandle, Target>> mine;
        {
            std::lock_guard lock(g_targetsMutex);
            for (auto& [handle, target] : g_targets) {
                if (target.dispatcher && target.dispatcher.HasThreadAccess()) mine.emplace_back(handle, target);
            }
        }
        const bool enabled = g_enabled.load();
        for (auto& [handle, target] : mine) {
            const wux::UIElement element = target.element.get();
            if (!element) continue;
            const auto property = wux::UIElement::OpacityProperty();
            if (enabled && !target.applied) {
                const auto local = element.ReadLocalValue(property);
                target.hadLocalValue = local != wux::DependencyProperty::UnsetValue();
                target.original = target.hadLocalValue ? local : nullptr;
                element.Opacity(0.0);
                target.applied = true;
            } else if (!enabled && target.applied) {
                if (target.hadLocalValue) element.SetValue(property, target.original);
                else element.ClearValue(property);
                target.original = nullptr;
                target.applied = false;
            }
        }
        std::lock_guard lock(g_targetsMutex);
        for (auto& [handle, target] : mine) {
            auto it = g_targets.find(handle);
            if (it == g_targets.end()) continue;
            it->second.applied = target.applied;
            it->second.hadLocalValue = target.hadLocalValue;
            it->second.original = target.original;
        }
    } catch (...) {
        // A taskbar torn down under us: nothing to do, it will be re-added.
    }
}

// Asks every UI thread that owns a target to update its targets.
void UpdateAllTargets() noexcept {
    try {
        std::vector<winrt::Windows::UI::Core::CoreDispatcher> dispatchers;
        {
            std::lock_guard lock(g_targetsMutex);
            for (auto& [handle, target] : g_targets) {
                if (!target.dispatcher) continue;
                bool known = false;
                for (auto& d : dispatchers) known = known || d == target.dispatcher;
                if (!known) dispatchers.push_back(target.dispatcher);
            }
        }
        for (auto& dispatcher : dispatchers) {
            dispatcher.RunAsync(winrt::Windows::UI::Core::CoreDispatcherPriority::Normal,
                                [] { UpdateTargetsOnThisThread(); });
        }
    } catch (...) {
    }
}

// ---------------------------------------------------------------------------
// The object XAML diagnostics creates in Explorer.

class Tap;
winrt::com_ptr<Tap> g_tap; // keeps the one active connection alive

class Tap : public winrt::implements<Tap, IObjectWithSite, IVisualTreeServiceCallback2> {
  public:
    // IObjectWithSite
    HRESULT STDMETHODCALLTYPE SetSite(IUnknown* site) noexcept override {
        try {
            if (!site) {
                diagnostics_ = nullptr;
                treeService_ = nullptr;
                return S_OK;
            }
            site_.copy_from(site);
            diagnostics_ = site_.as<IXamlDiagnostics>();
            treeService_ = site_.as<IVisualTreeService3>();

            BSTR data = nullptr;
            if (SUCCEEDED(diagnostics_->GetInitializationData(&data)) && data) {
                if (std::wstring_view(data) == L"dump") g_dump.Begin();
                SysFreeString(data);
            }
            g_tap.copy_from(this);
            StartControlWindow();
            // Advising from the thread that called SetSite deadlocks XAML, so
            // do it from a short-lived thread of our own.
            StartAdvise();
            return S_OK;
        } catch (...) {
            return winrt::to_hresult();
        }
    }

    HRESULT STDMETHODCALLTYPE GetSite(REFIID riid, void** site) noexcept override {
        if (!site) return E_POINTER;
        *site = nullptr;
        return site_ ? site_->QueryInterface(riid, site) : E_FAIL;
    }

    // IVisualTreeServiceCallback
    HRESULT STDMETHODCALLTYPE OnVisualTreeChange(ParentChildRelation relation, VisualElement element,
                                                 VisualMutationType mutation) noexcept override {
        try {
            if (mutation == Add) {
                if (g_dump.Active()) g_dump.Add(relation, element);
                OnAdd(relation, element);
            } else {
                std::lock_guard lock(g_targetsMutex);
                g_targets.erase(element.Handle);
            }
        } catch (...) {
        }
        return S_OK;
    }

    // IVisualTreeServiceCallback2
    HRESULT STDMETHODCALLTYPE OnElementStateChanged(InstanceHandle, VisualElementState, LPCWSTR) noexcept override {
        return S_OK;
    }

    // Replays the whole tree into the dump file.
    void DumpTree() noexcept {
        try {
            if (!treeService_) return;
            g_dump.Begin();
            winrt::com_ptr<IVisualTreeServiceCallback2> self;
            self.copy_from(static_cast<IVisualTreeServiceCallback2*>(this));
            treeService_->UnadviseVisualTreeChange(self.get());
            treeService_->AdviseVisualTreeChange(self.get()); // replays every element as an Add
            g_dump.End();
        } catch (...) {
            g_dump.End();
        }
    }

  private:
    void OnAdd(const ParentChildRelation& relation, const VisualElement& element) {
        if (!IsTaskbarBackgroundCandidate(element.Type ? element.Type : L"", element.Name ? element.Name : L"")) {
            return;
        }
        winrt::Windows::Foundation::IInspectable object;
        winrt::check_hresult(diagnostics_->GetIInspectableFromHandle(element.Handle,
                                                                     reinterpret_cast<::IInspectable**>(winrt::put_abi(object))));
        const auto uiElement = object.try_as<wux::UIElement>();
        if (!uiElement || !HasTaskbarAncestor(relation.Parent)) return;

        Target target;
        target.element = winrt::make_weak(uiElement);
        target.dispatcher = uiElement.Dispatcher();
        {
            std::lock_guard lock(g_targetsMutex);
            if (g_targets.count(element.Handle)) return;
            g_targets.emplace(element.Handle, std::move(target));
        }
        // We are on the element's UI thread here, so apply at once: the
        // background never flashes when a taskbar is created.
        if (g_enabled.load()) UpdateTargetsOnThisThread();
    }

    // Walks up from the parent to check this element belongs to a taskbar,
    // not to some other XAML surface Explorer hosts.
    bool HasTaskbarAncestor(InstanceHandle parentHandle) const {
        winrt::Windows::Foundation::IInspectable object;
        if (FAILED(diagnostics_->GetIInspectableFromHandle(parentHandle,
                                                           reinterpret_cast<::IInspectable**>(winrt::put_abi(object))))) {
            return false;
        }
        auto current = object.try_as<wux::DependencyObject>();
        for (int depth = 0; current && depth < 64; ++depth) {
            if (IsTaskbarRootType(winrt::get_class_name(current))) return true;
            current = wux::Media::VisualTreeHelper::GetParent(current);
        }
        return false;
    }

    void StartAdvise() {
        AddRef();
        HANDLE thread = CreateThread(nullptr, 0, [](void* param) -> DWORD {
            auto* self = static_cast<Tap*>(param);
            try {
                self->treeService_->AdviseVisualTreeChange(static_cast<IVisualTreeServiceCallback2*>(self));
            } catch (...) {
            }
            g_dump.End();
            self->Release();
            return 0;
        }, this, 0, nullptr);
        if (thread) CloseHandle(thread);
        else Release();
    }

    static void StartControlWindow();

    winrt::com_ptr<IUnknown> site_;
    winrt::com_ptr<IXamlDiagnostics> diagnostics_;
    winrt::com_ptr<IVisualTreeService3> treeService_;
};

// ---------------------------------------------------------------------------
// Control window: how the controller reaches us.

UINT g_setEnabledMessage = 0;
UINT g_statusMessage = 0;
UINT g_appliedMessage = 0;
UINT g_dumpMessage = 0;
UINT g_versionMessage = 0;

void CALLBACK OnControllerExited(void*, BOOLEAN) {
    g_enabled.store(false);
    UpdateAllTargets();
}

// Restores the taskbar if the controller that turned it see-through goes away
// without saying so. Waits on a thread-pool wait, so it costs nothing.
void WatchController(DWORD pid) {
    static HANDLE process = nullptr;
    static HANDLE wait = nullptr;
    static DWORD watched = 0;
    if (pid == watched) return;
    if (wait) UnregisterWaitEx(wait, INVALID_HANDLE_VALUE);
    if (process) CloseHandle(process);
    wait = nullptr;
    process = nullptr;
    watched = 0;
    if (!pid) return;
    process = OpenProcess(SYNCHRONIZE, FALSE, pid);
    if (!process) return;
    if (!RegisterWaitForSingleObject(&wait, process, &OnControllerExited, nullptr, INFINITE,
                                     WT_EXECUTEONLYONCE)) {
        CloseHandle(process);
        process = nullptr;
        return;
    }
    watched = pid;
}

LRESULT CALLBACK ControlWindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == g_setEnabledMessage && message != 0) {
        g_enabled.store(wParam != 0);
        WatchController(wParam != 0 ? static_cast<DWORD>(lParam) : 0);
        UpdateAllTargets();
        return kReplyOk;
    }
    if (message == g_statusMessage && message != 0) {
        std::lock_guard lock(g_targetsMutex);
        return kReplyOk + static_cast<LRESULT>(g_targets.size());
    }
    if (message == g_appliedMessage && message != 0) {
        std::lock_guard lock(g_targetsMutex);
        LRESULT applied = 0;
        for (const auto& [handle, target] : g_targets) applied += target.applied ? 1 : 0;
        return kReplyOk + applied;
    }
    if (message == g_versionMessage && message != 0) return kReplyOk + kProtocolVersion;
    if (message == g_dumpMessage && message != 0) {
        if (g_tap) g_tap->DumpTree();
        return kReplyOk;
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

void Tap::StartControlWindow() {
    static std::once_flag once;
    std::call_once(once, [] {
        g_setEnabledMessage = RegisterWindowMessageW(kSetEnabledMessage);
        g_statusMessage = RegisterWindowMessageW(kStatusMessage);
        g_appliedMessage = RegisterWindowMessageW(kAppliedMessage);
        g_dumpMessage = RegisterWindowMessageW(kDumpTreeMessage);
        g_versionMessage = RegisterWindowMessageW(kVersionMessage);
        HANDLE thread = CreateThread(nullptr, 0, [](void*) -> DWORD {
            WNDCLASSEXW wc{};
            wc.cbSize = sizeof(wc);
            wc.lpfnWndProc = &ControlWindowProc;
            wc.hInstance = g_module;
            wc.lpszClassName = kWindowClass;
            if (!RegisterClassExW(&wc)) return 1;
            if (!CreateWindowExW(0, kWindowClass, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, g_module, nullptr)) {
                return 1;
            }
            MSG msg;
            while (GetMessageW(&msg, nullptr, 0, 0) > 0) DispatchMessageW(&msg);
            return 0;
        }, nullptr, 0, nullptr);
        if (thread) CloseHandle(thread);
    });
}

// ---------------------------------------------------------------------------
// COM plumbing.

class Factory : public winrt::implements<Factory, IClassFactory> {
  public:
    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown* outer, REFIID riid, void** object) noexcept override {
        try {
            if (!object) return E_POINTER;
            *object = nullptr;
            if (outer) return CLASS_E_NOAGGREGATION;
            return winrt::make<Tap>().as<IUnknown>()->QueryInterface(riid, object);
        } catch (...) {
            return winrt::to_hresult();
        }
    }
    HRESULT STDMETHODCALLTYPE LockServer(BOOL) noexcept override { return S_OK; }
};

} // namespace

} // namespace lumen::explorer

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, void*) {
    if (reason == DLL_PROCESS_ATTACH) {
        lumen::explorer::g_module = instance;
        DisableThreadLibraryCalls(instance);
    }
    return TRUE;
}

extern "C" HRESULT STDAPICALLTYPE DllGetClassObject(REFCLSID clsid, REFIID riid, void** object) {
    try {
        if (!object) return E_POINTER;
        *object = nullptr;
        if (clsid != lumen::explorer::kModuleClsid) return CLASS_E_CLASSNOTAVAILABLE;
        return winrt::make<lumen::explorer::Factory>().as<IUnknown>()->QueryInterface(riid, object);
    } catch (...) {
        return winrt::to_hresult();
    }
}

// Never unload: a thread or XAML callback could otherwise run code that is gone.
extern "C" HRESULT STDAPICALLTYPE DllCanUnloadNow() { return S_FALSE; }
