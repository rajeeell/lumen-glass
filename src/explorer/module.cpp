// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0
//
// lumen-explorer.dll, loaded into explorer.exe through XAML diagnostics.
//
// Windows 11 draws the taskbar with XAML. XAML diagnostics (the API behind
// Visual Studio's Live Visual Tree) loads this DLL into explorer.exe and
// reports every element of the taskbar as it is created or removed. The
// module finds the taskbar's background element, puts glass in its place
// (composition visuals: what is behind the taskbar, blurred and made more
// vivid, with a tint and light on the edge) and hides the original. Restoring
// removes the glass and clears our change, which brings back exactly what
// Windows had, including theme changes since.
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
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.UI.Core.h>
#include <winrt/Windows.UI.Xaml.h>
#include <winrt/Windows.UI.Xaml.Controls.h>
#include <winrt/Windows.UI.Xaml.Media.h>
#include <winrt/Windows.UI.Xaml.Shapes.h>
#include <winrt/Windows.UI.Composition.h>
#include <winrt/Windows.UI.Xaml.Hosting.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "core/glass_look.h"
#include "core/surface_targets.h"
#include "explorer/effects.h"
#include "explorer/protocol.h"

namespace lumen::explorer {

namespace {

namespace wux = winrt::Windows::UI::Xaml;

HMODULE g_module = nullptr;

// The surface this process hosts: the taskbar in explorer.exe, the Start menu
// in StartMenuExperienceHost.exe. Set once, when the module is loaded.
Surface g_surface = Surface::Taskbar;

Surface SurfaceOfThisProcess() {
    wchar_t path[MAX_PATH + 1]{};
    const DWORD length = GetModuleFileNameW(nullptr, path, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) return Surface::Taskbar;
    const wchar_t* name = path;
    for (const wchar_t* p = path; *p; ++p) {
        if (*p == L'\\' || *p == L'/') name = p + 1;
    }
    return SurfaceOfExecutable(name).value_or(Surface::Taskbar);
}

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
        const std::wstring path = dir + L"\\" + SurfaceName(g_surface) + L"-tree.txt";
        file_ = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                            FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file_ == INVALID_HANDLE_VALUE) file_ = nullptr;
        Write("# handle parent index children type name\n");
    }

    void Add(const ParentChildRelation& relation, const VisualElement& element, const std::string& details) {
        std::lock_guard lock(mutex_);
        if (!file_) return;
        char line[1024];
        const std::string type = Narrow(element.Type);
        const std::string name = Narrow(element.Name);
        std::snprintf(line, sizeof(line), "%llx %llx %u %u %s %s%s%s\n", element.Handle, relation.Parent,
                      relation.ChildIndex, element.NumChildren, type.c_str(), name.empty() ? "-" : name.c_str(),
                      details.empty() ? "" : " ", details.c_str());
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

// What an element's background looks like, for the dump: brush type, colour,
// corner radius and opacity. On the element's UI thread; never throws.
std::string DescribeBrush(const wux::Media::Brush& brush) {
    if (!brush) return "none";
    std::string out = winrt::to_string(winrt::get_class_name(brush));
    char extra[96] = {};
    if (const auto solid = brush.try_as<wux::Media::SolidColorBrush>()) {
        const auto c = solid.Color();
        std::snprintf(extra, sizeof(extra), "(#%02X%02X%02X%02X)", c.A, c.R, c.G, c.B);
    } else if (const auto acrylic = brush.try_as<wux::Media::AcrylicBrush>()) {
        const auto c = acrylic.TintColor();
        std::snprintf(extra, sizeof(extra), "(source=%d tint=#%02X%02X%02X%02X opacity=%.2f)",
                      static_cast<int>(acrylic.BackgroundSource()), c.A, c.R, c.G, c.B, acrylic.TintOpacity());
    }
    if (brush.Opacity() != 1.0) {
        char opacity[32];
        std::snprintf(opacity, sizeof(opacity), "@%.2f", brush.Opacity());
        out += opacity;
    }
    return out + extra;
}

std::string DescribeElement(const winrt::Windows::Foundation::IInspectable& object) noexcept {
    try {
        std::string out;
        char text[160];
        if (const auto border = object.try_as<wux::Controls::Border>()) {
            const auto r = border.CornerRadius();
            const auto t = border.BorderThickness();
            std::snprintf(text, sizeof(text), "bg=%s radius=%g,%g,%g,%g stroke=%g:%s",
                          DescribeBrush(border.Background()).c_str(), r.TopLeft, r.TopRight, r.BottomRight,
                          r.BottomLeft, t.Top, DescribeBrush(border.BorderBrush()).c_str());
            out = text;
        } else if (const auto panel = object.try_as<wux::Controls::Panel>()) {
            if (const auto bg = panel.Background()) out = "bg=" + DescribeBrush(bg);
        } else if (const auto shape = object.try_as<wux::Shapes::Shape>()) {
            out = "fill=" + DescribeBrush(shape.Fill());
        }
        if (const auto element = object.try_as<wux::UIElement>()) {
            if (element.Opacity() != 1.0) {
                std::snprintf(text, sizeof(text), " opacity=%.2f", element.Opacity());
                out += text;
            }
            if (element.Visibility() != wux::Visibility::Visible) out += " collapsed";
            if (const auto fe = element.try_as<wux::FrameworkElement>()) {
                std::snprintf(text, sizeof(text), " size=%gx%g", fe.ActualWidth(), fe.ActualHeight());
                out += text;
            }
        }
        return out;
    } catch (...) {
        return "?";
    }
}

// ---------------------------------------------------------------------------
// The look of the glass, set by the controller.

std::mutex g_lookMutex;
GlassLook g_look;                       // guarded by g_lookMutex
std::atomic<unsigned> g_lookVersion{1}; // changes whenever g_look does

GlassLook CurrentLook(unsigned& version) {
    std::lock_guard lock(g_lookMutex);
    version = g_lookVersion.load();
    return g_look;
}

// Returns whether the look changed.
bool SetLook(const GlassLook& look) {
    std::lock_guard lock(g_lookMutex);
    if (look == g_look) return false;
    g_look = look;
    g_lookVersion.fetch_add(1);
    return true;
}

// ---------------------------------------------------------------------------
// The glass: composition visuals placed under the taskbar's content.
//
// The taskbar background element's parent gets a child visual (XAML draws it
// above the background and below the icons): a container holding one sprite
// per layer of the recipe in core/glass_look. The bottom layer shows what is
// behind the taskbar through a backdrop brush with blur and colour effects;
// DWM draws all of it on the GPU, and nothing is redrawn while nothing changes.
//
// Everything is made once and kept. XAML keeps some memory every time an
// element's child visual is set, and new visuals and brushes cost memory too,
// so the container is attached once per taskbar, turning the glass off only
// hides it (a hidden visual is not drawn at all), and a new look changes the
// colours and sizes of the sprites it already has.

namespace wuc = winrt::Windows::UI::Composition;
using wux::Hosting::ElementCompositionPreview;

// One sprite of the glass and the kind of brush it has.
struct GlassSlot {
    wuc::SpriteVisual sprite{nullptr};
    GlassLayer::Kind kind = GlassLayer::Kind::Solid;
    bool painted = false;
    float blur = 0.0f;       // backdrop only: the effect its brush was made with
    float saturation = 0.0f;
};

// The glass of one surface (a taskbar, the Start menu). Changed only on that
// surface's UI thread; lookVersion is also read by the control window.
struct GlassState {
    winrt::weak_ref<wux::FrameworkElement> host;
    wuc::ContainerVisual root{nullptr};
    wuc::CompositionRoundedRectangleGeometry clip{nullptr}; // panels: the rounded shape inside the outline
    float inset = 0.0f;                                     // width of the panel's own outline, kept visible
    std::vector<GlassSlot> slots;                           // bottom first
    winrt::event_token sizeChanged{};
    std::atomic<unsigned> lookVersion{0}; // the look shown; 0 while hidden
};

// Sizes the glass (and its clip) to its host.
void FitGlass(const wuc::ContainerVisual& root, const wuc::CompositionRoundedRectangleGeometry& clip, float inset,
              float width, float height) {
    root.Size({width, height});
    if (clip) {
        clip.Offset({inset, inset});
        clip.Size({std::max(0.0f, width - 2 * inset), std::max(0.0f, height - 2 * inset)});
    }
}

float RasterScale(const wux::FrameworkElement& host) {
    try {
        if (auto xamlRoot = host.XamlRoot()) return static_cast<float>(xamlRoot.RasterizationScale());
    } catch (...) {
    }
    return 1.0f;
}

winrt::Windows::UI::Color ToColor(const Rgba& c) { return {c.a, c.r, c.g, c.b}; }

// Compiling an effect is expensive, so each effect graph is made once per
// compositor and kept. Only a few looks are ever used, so the cache is small.
wuc::CompositionEffectFactory BackdropFactory(const wuc::Compositor& compositor, float blur, float saturation) {
    struct Entry {
        void* compositor;
        float blur;
        float saturation;
        wuc::CompositionEffectFactory factory{nullptr};
    };
    static std::mutex mutex;
    static auto& cache = *new std::vector<Entry>; // never destroyed, like g_targets
    void* key = winrt::get_abi(compositor);
    {
        std::lock_guard lock(mutex);
        for (const auto& entry : cache) {
            if (entry.compositor == key && entry.blur == blur && entry.saturation == saturation) return entry.factory;
        }
    }
    const wuc::CompositionEffectSourceParameter source(L"backdrop");
    wge::IGraphicsEffectSource input = source;
    if (blur > 0.0f) input = effects::GaussianBlur(source, blur);
    auto factory = compositor.CreateEffectFactory(
        effects::ColorMatrix(input, effects::VibrancyMatrix(saturation, 0.0f)));
    std::lock_guard lock(mutex);
    if (cache.size() >= 8) cache.erase(cache.begin());
    cache.push_back({key, blur, saturation, factory});
    return factory;
}

// Gives a sprite the look of one layer. Its brush is changed in place when it
// has the right kind; a new one is made only when the kind (or, for the
// backdrop, the effect) changes.
void Paint(const wuc::Compositor& compositor, GlassSlot& slot, const GlassLayer& layer) {
    switch (layer.kind) {
    case GlassLayer::Kind::Backdrop:
        if (!slot.painted || slot.kind != GlassLayer::Kind::Backdrop || slot.blur != layer.blur ||
            slot.saturation != layer.saturation) {
            auto brush = BackdropFactory(compositor, layer.blur, layer.saturation).CreateBrush();
            brush.SetSourceParameter(L"backdrop", compositor.CreateBackdropBrush());
            slot.sprite.Brush(brush);
            slot.blur = layer.blur;
            slot.saturation = layer.saturation;
        }
        break;
    case GlassLayer::Kind::Gradient: {
        auto brush = slot.painted && slot.kind == GlassLayer::Kind::Gradient
                         ? slot.sprite.Brush().as<wuc::CompositionLinearGradientBrush>()
                         : nullptr;
        if (!brush) {
            brush = compositor.CreateLinearGradientBrush();
            brush.StartPoint({0.0f, 0.0f});
            brush.EndPoint({0.0f, 1.0f});
            brush.ColorStops().Append(compositor.CreateColorGradientStop());
            brush.ColorStops().Append(compositor.CreateColorGradientStop());
            slot.sprite.Brush(brush);
        }
        const auto stops = brush.ColorStops();
        const auto start = stops.GetAt(0);
        start.Offset(0.0f);
        start.Color(ToColor(layer.color));
        const auto end = stops.GetAt(1);
        end.Offset(layer.gradientEnd);
        end.Color(ToColor(layer.endColor));
        break;
    }
    case GlassLayer::Kind::Solid: {
        auto brush = slot.painted && slot.kind == GlassLayer::Kind::Solid
                         ? slot.sprite.Brush().as<wuc::CompositionColorBrush>()
                         : nullptr;
        if (!brush) {
            brush = compositor.CreateColorBrush();
            slot.sprite.Brush(brush);
        }
        brush.Color(ToColor(layer.color));
        break;
    }
    }
    slot.kind = layer.kind;
    slot.painted = true;
    if (layer.fromBottom) {
        slot.sprite.RelativeOffsetAdjustment({0.0f, 1.0f, 0.0f});
        slot.sprite.Offset({0.0f, -layer.top - layer.height, 0.0f});
    } else {
        slot.sprite.RelativeOffsetAdjustment({0.0f, 0.0f, 0.0f});
        slot.sprite.Offset({0.0f, layer.top, 0.0f});
    }
    if (layer.height > 0.0f) {
        slot.sprite.RelativeSizeAdjustment({1.0f, 0.0f});
        slot.sprite.Size({0.0f, layer.height});
    } else {
        slot.sprite.RelativeSizeAdjustment({1.0f, 1.0f});
        slot.sprite.Size({0.0f, 0.0f});
    }
}

// Takes our container away again, if it is still the host's child visual.
void DetachGlass(GlassState& state) noexcept {
    try {
        if (auto host = state.host.get()) {
            host.SizeChanged(state.sizeChanged);
            if (ElementCompositionPreview::GetElementChildVisual(host) == state.root) {
                ElementCompositionPreview::SetElementChildVisual(host, nullptr);
            }
        }
    } catch (...) {
    }
    state.lookVersion = 0;
    state.slots.clear();
    state.root = nullptr;
    state.host = nullptr;
}

// The element that carries the glass as its child visual. XAML draws a child
// visual above the element's own content and below the elements after it.
//   Taskbar: the parent of the background rectangle, so the glass covers
//            Windows' background layers and sits under the icons.
//   Start:   the acrylic border itself (it has no children), so the glass
//            sits under the menu's content.
wux::FrameworkElement GlassHost(Surface surface, const wux::UIElement& background) {
    if (surface == Surface::Taskbar) {
        return wux::Media::VisualTreeHelper::GetParent(background).try_as<wux::FrameworkElement>();
    }
    return background.try_as<wux::FrameworkElement>();
}

// Makes sure `glass` is our container, attached to the host of `background`.
// Returns false, changing nothing, if that place is used by someone else's
// visual.
bool EnsureGlass(Surface surface, const wux::UIElement& background, std::shared_ptr<GlassState>& glass) {
    if (glass) {
        auto host = glass->host.get();
        if (host && ElementCompositionPreview::GetElementChildVisual(host) == glass->root) return true;
        DetachGlass(*glass);
        glass.reset();
    }
    auto host = GlassHost(surface, background);
    if (!host || ElementCompositionPreview::GetElementChildVisual(host)) return false;

    auto state = std::make_shared<GlassState>();
    const auto compositor = ElementCompositionPreview::GetElementVisual(host).Compositor();
    state->root = compositor.CreateContainerVisual();
    if (const auto border = host.try_as<wux::Controls::Border>()) {
        // A panel: clip the glass to its rounded corners, inside its outline,
        // so Windows' own outline stays visible around the glass.
        const auto thickness = border.BorderThickness();
        state->inset = static_cast<float>(std::max({thickness.Left, thickness.Top, thickness.Right, thickness.Bottom, 0.0}));
        const auto radius = border.CornerRadius();
        const float corner =
            std::max(0.0f, static_cast<float>(std::max({radius.TopLeft, radius.TopRight, radius.BottomRight,
                                                        radius.BottomLeft})) - state->inset);
        state->clip = compositor.CreateRoundedRectangleGeometry();
        state->clip.CornerRadius({corner, corner});
        state->root.Clip(compositor.CreateGeometricClip(state->clip));
    }
    FitGlass(state->root, state->clip, state->inset, static_cast<float>(host.ActualWidth()),
             static_cast<float>(host.ActualHeight()));
    // Keeps the glass the size of its host. Runs only when that changes.
    state->sizeChanged = host.SizeChanged([root = state->root, clip = state->clip, inset = state->inset](
                                              auto&&, const wux::SizeChangedEventArgs& args) {
        try {
            FitGlass(root, clip, inset, args.NewSize().Width, args.NewSize().Height);
        } catch (...) {
        }
    });
    state->host = winrt::make_weak(host);
    ElementCompositionPreview::SetElementChildVisual(host, state->root);
    glass = std::move(state);
    return true;
}

// Shows the current look: one sprite per layer, bottom first. Sprites and
// brushes are reused, so switching the glass on and off or changing the look
// makes (almost) no new objects.
void ShowGlass(GlassState& state) {
    const auto host = state.host.get();
    if (!host) throw winrt::hresult_error(E_UNEXPECTED);
    unsigned version = 0;
    const GlassLook look = CurrentLook(version);
    const auto layers = g_surface == Surface::Taskbar ? TaskbarGlassLayers(look, RasterScale(host))
                                                      : PanelGlassLayers(look, RasterScale(host));
    const auto compositor = state.root.Compositor();
    auto children = state.root.Children();
    state.lookVersion = 0;
    while (state.slots.size() > layers.size()) {
        children.Remove(state.slots.back().sprite);
        state.slots.pop_back();
    }
    for (size_t i = 0; i < layers.size(); ++i) {
        if (i == state.slots.size()) {
            GlassSlot slot;
            slot.sprite = compositor.CreateSpriteVisual();
            children.InsertAtTop(slot.sprite);
            state.slots.push_back(std::move(slot));
        }
        Paint(compositor, state.slots[i], layers[i]);
    }
    state.root.IsVisible(true);
    state.lookVersion = version;
}

// Hides the glass: nothing of ours is drawn any more.
void ClearGlass(GlassState& state) {
    state.lookVersion = 0;
    if (state.root) state.root.IsVisible(false);
}

// ---------------------------------------------------------------------------
// The background elements we change: one per taskbar, or the Start menu's
// two panels.

struct Target {
    winrt::weak_ref<wux::UIElement> element;
    winrt::Windows::UI::Core::CoreDispatcher dispatcher{nullptr};
    winrt::Windows::Foundation::IInspectable original{nullptr}; // taskbar: local Opacity before we changed it
    bool hadLocalValue = false;
    winrt::weak_ref<wux::Media::AcrylicBrush> cleared; // Start: the acrylic whose tint we turned off
    int64_t backgroundCallback = 0;                     // Start: watches the border for a new brush
    bool applied = false;                // background hidden and glass shown
    std::shared_ptr<GlassState> glass;   // kept once made; touched only on the target's UI thread
};

std::mutex g_targetsMutex;
// Never destroyed: Explorer may exit while threads still run, and XAML objects
// must not be released during process shutdown.
std::map<InstanceHandle, Target>& g_targets = *new std::map<InstanceHandle, Target>;
std::atomic<bool> g_enabled{false};

void UpdateTargetsOnThisThread() noexcept;

// The Start menu's acrylic brushes whose tint is turned off, with the values
// to put back. Start draws its panels with an acrylic brush that shows what is
// behind the window; a brush we make ourselves, or a backdrop brush of our
// own, only shows a solid colour or nothing in Start. So the glass keeps
// Windows' brush, with its tint off, and draws over it: the glass's backdrop
// layer then shows the windows behind Start, made more vivid and frosted to
// the Blur setting. The panels may share one brush, so each is counted.
struct ClearedBrush {
    winrt::weak_ref<wux::Media::AcrylicBrush> brush;
    void* key = nullptr; // the brush's identity, for finding it again
    double tintOpacity = 0.0;
    winrt::Windows::Foundation::IReference<double> luminosity{nullptr};
    int users = 0;
};
std::mutex g_clearedMutex;
std::vector<ClearedBrush>& g_cleared = *new std::vector<ClearedBrush>; // never destroyed, like g_targets

void ClearTint(const wux::Media::AcrylicBrush& brush) {
    void* key = winrt::get_abi(brush);
    {
        std::lock_guard lock(g_clearedMutex);
        // Forget brushes Windows has let go of: nothing is left to restore.
        std::erase_if(g_cleared, [](const ClearedBrush& entry) { return !entry.brush.get(); });
        for (auto& entry : g_cleared) {
            if (entry.key == key && entry.brush.get() == brush) {
                ++entry.users;
                return;
            }
        }
    }
    ClearedBrush entry;
    entry.brush = winrt::make_weak(brush);
    entry.key = key;
    entry.tintOpacity = brush.TintOpacity();
    entry.luminosity = brush.TintLuminosityOpacity();
    entry.users = 1;
    brush.TintOpacity(0.0);
    try {
        brush.TintLuminosityOpacity(winrt::Windows::Foundation::IReference<double>(0.0));
    } catch (...) {
        brush.TintOpacity(entry.tintOpacity);
        throw;
    }
    std::lock_guard lock(g_clearedMutex);
    g_cleared.push_back(std::move(entry));
}

// Puts the tint back once no panel uses the brush with the glass any more.
void RestoreTint(const wux::Media::AcrylicBrush& brush) noexcept {
    std::optional<ClearedBrush> restore;
    {
        std::lock_guard lock(g_clearedMutex);
        for (auto it = g_cleared.begin(); it != g_cleared.end(); ++it) {
            if (it->key != winrt::get_abi(brush)) continue;
            if (--it->users == 0) {
                restore.emplace(std::move(*it));
                g_cleared.erase(it);
            }
            break;
        }
    }
    if (!restore) return;
    try {
        brush.TintOpacity(restore->tintOpacity);
        brush.TintLuminosityOpacity(restore->luminosity);
    } catch (...) {
    }
}

// The brush the Start panel draws with now.
wux::Media::AcrylicBrush PanelBrush(const wux::UIElement& element) {
    const auto border = element.try_as<wux::Controls::Border>();
    return border ? border.Background().try_as<wux::Media::AcrylicBrush>() : nullptr;
}

// Start: makes sure the brush the panel draws with now is the one with its
// tint off. Windows gives the panel a new brush when the theme changes.
void TrackPanelBrush(const wux::UIElement& element, Target& target) {
    const auto current = PanelBrush(element);
    const auto cleared = target.cleared.get();
    if (cleared && cleared == current) return;
    if (cleared) RestoreTint(cleared);
    target.cleared = nullptr;
    if (!current) throw winrt::hresult_error(E_UNEXPECTED); // glass or nothing
    ClearTint(current);
    target.cleared = winrt::make_weak(current);
}

void HideBackground(const wux::UIElement& element, Target& target) {
    if (g_surface == Surface::Taskbar) {
        const auto property = wux::UIElement::OpacityProperty();
        const auto local = element.ReadLocalValue(property);
        target.hadLocalValue = local != wux::DependencyProperty::UnsetValue();
        target.original = target.hadLocalValue ? local : nullptr;
        element.Opacity(0.0);
        return;
    }
    TrackPanelBrush(element, target);
    if (!target.backgroundCallback) {
        // Runs only when the panel gets a new brush, to clear that one too.
        target.backgroundCallback = element.RegisterPropertyChangedCallback(
            wux::Controls::Border::BackgroundProperty(), [](auto&&, auto&&) { UpdateTargetsOnThisThread(); });
    }
}

void RestoreBackground(const wux::UIElement& element, Target& target) {
    if (g_surface == Surface::Taskbar) {
        const auto property = wux::UIElement::OpacityProperty();
        if (target.hadLocalValue) element.SetValue(property, target.original);
        else element.ClearValue(property);
        target.original = nullptr;
        target.hadLocalValue = false;
        return;
    }
    if (target.backgroundCallback) {
        element.UnregisterPropertyChangedCallback(wux::Controls::Border::BackgroundProperty(),
                                                  target.backgroundCallback);
        target.backgroundCallback = 0;
    }
    if (const auto cleared = target.cleared.get()) RestoreTint(cleared);
    target.cleared = nullptr;
}

// Brings one target in line with g_enabled and the current look. On the
// target's UI thread.
void UpdateTarget(const wux::UIElement& element, Target& target, bool enabled, unsigned lookVersion) {
    if (enabled && (!target.applied || !target.glass || target.glass->lookVersion != lookVersion)) {
        // Glass or nothing: without glass the background is left as it is.
        if (!EnsureGlass(g_surface, element, target.glass)) {
            if (target.applied) RestoreBackground(element, target);
            target.applied = false;
            return;
        }
        ShowGlass(*target.glass);
        if (!target.applied) HideBackground(element, target);
        target.applied = true;
    } else if (enabled && target.applied && g_surface == Surface::Start) {
        TrackPanelBrush(element, target);
    } else if (!enabled && target.applied) {
        if (target.glass) ClearGlass(*target.glass);
        RestoreBackground(element, target);
        target.applied = false;
    }
}


// Updates every target that belongs to the calling UI thread. XAML may call
// back into us while we change it, so the lock is never held during XAML calls.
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
        const unsigned lookVersion = g_lookVersion.load();
        for (auto& [handle, target] : mine) {
            const wux::UIElement element = target.element.get();
            if (!element) continue;
            try {
                UpdateTarget(element, target, enabled, lookVersion);
            } catch (...) {
                // Something failed half way: take everything of ours away.
                try {
                    if (target.glass) DetachGlass(*target.glass);
                    target.glass.reset();
                    if (target.applied) RestoreBackground(element, target);
                } catch (...) {
                }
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
            it->second.cleared = target.cleared;
            it->second.backgroundCallback = target.backgroundCallback;
            it->second.glass = target.glass;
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
// Keeps the one active connection alive. Never destroyed, like g_targets.
winrt::com_ptr<Tap>& g_tap = *new winrt::com_ptr<Tap>;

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
                if (g_dump.Active()) {
                    winrt::Windows::Foundation::IInspectable object;
                    std::string details;
                    if (SUCCEEDED(diagnostics_->GetIInspectableFromHandle(
                            element.Handle, reinterpret_cast<::IInspectable**>(winrt::put_abi(object))))) {
                        details = DescribeElement(object);
                    }
                    g_dump.Add(relation, element, details);
                }
                OnAdd(relation, element);
            } else {
                // Release the target's XAML and composition objects after
                // unlocking, never while holding the lock.
                std::optional<Target> removed;
                {
                    std::lock_guard lock(g_targetsMutex);
                    auto it = g_targets.find(element.Handle);
                    if (it != g_targets.end()) {
                        removed.emplace(std::move(it->second));
                        g_targets.erase(it);
                    }
                }
                // A Start panel taken away with its brush's tint off: put the
                // tint back, as the brush may be used again.
                if (removed) {
                    if (const auto cleared = removed->cleared.get()) RestoreTint(cleared);
                }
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
        // Only this process's own surface: an Explorer module never touches a
        // Start element, and the other way round.
        if (BackgroundCandidate(element.Type ? element.Type : L"", element.Name ? element.Name : L"") != g_surface) {
            return;
        }
        winrt::Windows::Foundation::IInspectable object;
        winrt::check_hresult(diagnostics_->GetIInspectableFromHandle(element.Handle,
                                                                     reinterpret_cast<::IInspectable**>(winrt::put_abi(object))));
        const auto uiElement = object.try_as<wux::UIElement>();
        if (!uiElement || !HasSurfaceAncestor(relation.Parent)) return;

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

    // Walks up from the parent to check this element belongs to our surface,
    // not to some other XAML the process hosts (such as the taskbar's
    // thumbnail popups).
    bool HasSurfaceAncestor(InstanceHandle parentHandle) const {
        winrt::Windows::Foundation::IInspectable object;
        if (FAILED(diagnostics_->GetIInspectableFromHandle(parentHandle,
                                                           reinterpret_cast<::IInspectable**>(winrt::put_abi(object))))) {
            return false;
        }
        auto current = object.try_as<wux::DependencyObject>();
        for (int depth = 0; current && depth < 64; ++depth) {
            if (IsSurfaceRootType(g_surface, winrt::get_class_name(current))) return true;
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

// WM_COPYDATA with a LookData: the look of the glass.
LRESULT OnLookData(const COPYDATASTRUCT* data) {
    if (!data || data->dwData != kLookDataId || data->cbData != sizeof(LookData) || !data->lpData) return FALSE;
    LookData received{};
    std::memcpy(&received, data->lpData, sizeof(received));
    GlassLook look;
    look.blur = received.blur;
    look.tint = received.tint;
    look.highlight = received.highlight;
    look.lightTheme = received.lightTheme != 0;
    if (SetLook(Sanitize(look))) UpdateAllTargets();
    return kReplyOk;
}

LRESULT CALLBACK ControlWindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_COPYDATA) return OnLookData(reinterpret_cast<const COPYDATASTRUCT*>(lParam));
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
        const unsigned lookVersion = g_lookVersion.load();
        std::lock_guard lock(g_targetsMutex);
        LRESULT applied = 0;
        for (const auto& [handle, target] : g_targets) {
            // Counted once the glass shows the current look.
            applied += target.applied && target.glass && target.glass->lookVersion == lookVersion ? 1 : 0;
        }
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
    lumen::explorer::g_surface = lumen::explorer::SurfaceOfThisProcess();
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
