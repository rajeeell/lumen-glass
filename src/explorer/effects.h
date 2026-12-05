// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0
//
// Effect descriptions for Windows.UI.Composition. Composition takes an effect
// graph as IGraphicsEffect objects that also implement
// IGraphicsEffectD2D1Interop: a Direct2D effect id, its properties by index,
// and its sources. Win2D provides these classes, but it is a large library,
// so the few effects Lumen Glass uses are described here.

#pragma once

#include <windows.h>
#include <unknwn.h>

#include <d2d1effects.h>
#include <windows.graphics.effects.interop.h>

#include <winrt/base.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Effects.h>

#include <array>
#include <initializer_list>
#include <vector>

namespace lumen::explorer {

namespace wge = winrt::Windows::Graphics::Effects;

class Effect : public winrt::implements<Effect, wge::IGraphicsEffect, wge::IGraphicsEffectSource,
                                        ABI::Windows::Graphics::Effects::IGraphicsEffectD2D1Interop> {
  public:
    Effect(const GUID& id, std::initializer_list<wge::IGraphicsEffectSource> sources,
           std::initializer_list<winrt::Windows::Foundation::IInspectable> properties)
        : id_(id), sources_(sources), properties_(properties) {}

    // IGraphicsEffect
    winrt::hstring Name() const { return name_; }
    void Name(const winrt::hstring& name) { name_ = name; }

    // IGraphicsEffectD2D1Interop
    HRESULT STDMETHODCALLTYPE GetEffectId(GUID* id) noexcept override {
        if (!id) return E_POINTER;
        *id = id_;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetNamedPropertyMapping(LPCWSTR, UINT*,
                                                      ABI::Windows::Graphics::Effects::GRAPHICS_EFFECT_PROPERTY_MAPPING*) noexcept override {
        return E_INVALIDARG; // no animated properties
    }
    HRESULT STDMETHODCALLTYPE GetPropertyCount(UINT* count) noexcept override {
        if (!count) return E_POINTER;
        *count = static_cast<UINT>(properties_.size());
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetProperty(UINT index,
                                          ABI::Windows::Foundation::IPropertyValue** value) noexcept override {
        if (!value) return E_POINTER;
        *value = nullptr;
        if (index >= properties_.size() || !properties_[index]) return E_INVALIDARG;
        return winrt::get_unknown(properties_[index])->QueryInterface(value);
    }
    HRESULT STDMETHODCALLTYPE GetSource(UINT index,
                                        ABI::Windows::Graphics::Effects::IGraphicsEffectSource** source) noexcept override {
        if (!source) return E_POINTER;
        *source = nullptr;
        if (index >= sources_.size() || !sources_[index]) return E_INVALIDARG;
        return winrt::get_unknown(sources_[index])->QueryInterface(source);
    }
    HRESULT STDMETHODCALLTYPE GetSourceCount(UINT* count) noexcept override {
        if (!count) return E_POINTER;
        *count = static_cast<UINT>(sources_.size());
        return S_OK;
    }

  private:
    GUID id_;
    winrt::hstring name_;
    std::vector<wge::IGraphicsEffectSource> sources_;
    std::vector<winrt::Windows::Foundation::IInspectable> properties_;
};

namespace effects {

using winrt::Windows::Foundation::PropertyValue;

inline wge::IGraphicsEffect GaussianBlur(const wge::IGraphicsEffectSource& source, float deviation, uint32_t border = D2D1_BORDER_MODE_HARD) {
    return winrt::make<Effect>(CLSID_D2D1GaussianBlur, std::initializer_list<wge::IGraphicsEffectSource>{source},
                               std::initializer_list<winrt::Windows::Foundation::IInspectable>{
                                   PropertyValue::CreateSingle(deviation),
                                   PropertyValue::CreateUInt32(D2D1_GAUSSIANBLUR_OPTIMIZATION_BALANCED),
                                   PropertyValue::CreateUInt32(border)});
}

// 5x4 colour matrix: rows are input R, G, B, A and a constant 1, columns
// are output R, G, B, A.
inline wge::IGraphicsEffect ColorMatrix(const wge::IGraphicsEffectSource& source, const std::array<float, 20>& matrix) {
    return winrt::make<Effect>(CLSID_D2D1ColorMatrix, std::initializer_list<wge::IGraphicsEffectSource>{source},
                               std::initializer_list<winrt::Windows::Foundation::IInspectable>{
                                   PropertyValue::CreateSingleArray(matrix),
                                   PropertyValue::CreateUInt32(D2D1_COLORMATRIX_ALPHA_MODE_PREMULTIPLIED),
                                   PropertyValue::CreateBoolean(true)});
}

// Saturation (1 = unchanged, above 1 = more vivid) plus a brightness offset
// added to each colour channel.
inline std::array<float, 20> VibrancyMatrix(float saturation, float brightness) {
    const float luma[3] = {0.2126f, 0.7152f, 0.0722f};
    std::array<float, 20> m{};
    for (int in = 0; in < 3; ++in) {
        for (int out = 0; out < 3; ++out) {
            m[in * 4 + out] = luma[in] * (1.0f - saturation) + (in == out ? saturation : 0.0f);
        }
    }
    m[3 * 4 + 3] = 1.0f; // alpha unchanged
    for (int out = 0; out < 3; ++out) m[4 * 4 + out] = brightness;
    return m;
}

} // namespace effects

} // namespace lumen::explorer
