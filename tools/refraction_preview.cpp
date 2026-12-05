// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0
//
// Draws a glass panel over a picture with the refraction recipe in
// src/core/refraction.*, so the lens can be judged and tuned before the DWM
// renderer exists. The backdrop is blurred, read through the lens (each
// colour channel from its own position), tinted and lit, as the renderer
// will do on the GPU.
//
// Usage: lumen_refraction_preview <in.png> <out.png> [--refraction DIPs]
//        [--blur DIPs] [--tint 0-1] [--highlight 0-1] [--radius DIPs]
//        [--rect left,top,right,bottom] [--scale S]

#include <windows.h>
#include <wincodec.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cwchar>
#include <string>
#include <vector>

#include "core/refraction.h"

using namespace lumen;

namespace {

struct Image {
    int width = 0;
    int height = 0;
    std::vector<float> rgb; // blue, green, red per pixel, 0 to 1 (the order WIC uses)

    float* At(int x, int y) { return &rgb[(static_cast<size_t>(y) * width + x) * 3]; }
    const float* At(int x, int y) const { return &rgb[(static_cast<size_t>(y) * width + x) * 3]; }
};

template <typename T>
struct Com {
    T* p = nullptr;
    ~Com() {
        if (p) p->Release();
    }
    T** operator&() { return &p; }
    T* operator->() const { return p; }
};

bool Load(IWICImagingFactory* wic, const wchar_t* path, Image& image) {
    Com<IWICBitmapDecoder> decoder;
    Com<IWICBitmapFrameDecode> frame;
    Com<IWICFormatConverter> converter;
    if (FAILED(wic->CreateDecoderFromFilename(path, nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand,
                                              &decoder)) ||
        FAILED(decoder->GetFrame(0, &frame)) || FAILED(wic->CreateFormatConverter(&converter)) ||
        FAILED(converter->Initialize(frame.p, GUID_WICPixelFormat24bppBGR, WICBitmapDitherTypeNone, nullptr, 0.0,
                                     WICBitmapPaletteTypeCustom))) {
        return false;
    }
    UINT w = 0, h = 0;
    converter->GetSize(&w, &h);
    std::vector<BYTE> bytes(static_cast<size_t>(w) * h * 3);
    if (FAILED(converter->CopyPixels(nullptr, w * 3, static_cast<UINT>(bytes.size()), bytes.data()))) return false;
    image.width = static_cast<int>(w);
    image.height = static_cast<int>(h);
    image.rgb.resize(bytes.size());
    for (size_t i = 0; i < bytes.size(); ++i) image.rgb[i] = bytes[i] / 255.0f;
    return true;
}

bool Save(IWICImagingFactory* wic, const wchar_t* path, const Image& image) {
    std::vector<BYTE> bytes(image.rgb.size());
    for (size_t i = 0; i < bytes.size(); ++i) {
        bytes[i] = static_cast<BYTE>(std::lround(std::clamp(image.rgb[i], 0.0f, 1.0f) * 255.0f));
    }
    Com<IWICStream> stream;
    Com<IWICBitmapEncoder> encoder;
    Com<IWICBitmapFrameEncode> frame;
    WICPixelFormatGUID format = GUID_WICPixelFormat24bppBGR;
    return SUCCEEDED(wic->CreateStream(&stream)) && SUCCEEDED(stream->InitializeFromFilename(path, GENERIC_WRITE)) &&
           SUCCEEDED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) &&
           SUCCEEDED(encoder->Initialize(stream.p, WICBitmapEncoderNoCache)) &&
           SUCCEEDED(encoder->CreateNewFrame(&frame, nullptr)) && SUCCEEDED(frame->Initialize(nullptr)) &&
           SUCCEEDED(frame->SetSize(image.width, image.height)) && SUCCEEDED(frame->SetPixelFormat(&format)) &&
           IsEqualGUID(format, GUID_WICPixelFormat24bppBGR) &&
           SUCCEEDED(frame->WritePixels(image.height, image.width * 3, static_cast<UINT>(bytes.size()), bytes.data())) &&
           SUCCEEDED(frame->Commit()) && SUCCEEDED(encoder->Commit());
}

// Three box blurs approximate a Gaussian with this standard deviation.
Image Blur(const Image& source, float sigma) {
    Image out = source;
    if (sigma <= 0.0f) return out;
    const int radius = std::max(1, static_cast<int>(std::lround(sigma * 0.95f)));
    Image temp = source;
    for (int pass = 0; pass < 3; ++pass) {
        for (int horizontal = 1; horizontal >= 0; --horizontal) {
            const Image& from = out;
            for (int y = 0; y < out.height; ++y) {
                for (int x = 0; x < out.width; ++x) {
                    float sum[3] = {0, 0, 0};
                    int count = 0;
                    for (int k = -radius; k <= radius; ++k) {
                        const int sx = horizontal ? std::clamp(x + k, 0, out.width - 1) : x;
                        const int sy = horizontal ? y : std::clamp(y + k, 0, out.height - 1);
                        const float* p = from.At(sx, sy);
                        sum[0] += p[0];
                        sum[1] += p[1];
                        sum[2] += p[2];
                        ++count;
                    }
                    float* q = temp.At(x, y);
                    for (int c = 0; c < 3; ++c) q[c] = sum[c] / count;
                }
            }
            std::swap(out, temp);
        }
    }
    return out;
}

// Bilinear read of one channel, clamped at the picture's edges.
float Read(const Image& image, Vec2 p, int channel) {
    const float x = std::clamp(p.x - 0.5f, 0.0f, static_cast<float>(image.width - 1));
    const float y = std::clamp(p.y - 0.5f, 0.0f, static_cast<float>(image.height - 1));
    const int x0 = static_cast<int>(x), y0 = static_cast<int>(y);
    const int x1 = std::min(x0 + 1, image.width - 1), y1 = std::min(y0 + 1, image.height - 1);
    const float fx = x - x0, fy = y - y0;
    const float top = image.At(x0, y0)[channel] * (1 - fx) + image.At(x1, y0)[channel] * fx;
    const float bottom = image.At(x0, y1)[channel] * (1 - fx) + image.At(x1, y1)[channel] * fx;
    return top * (1 - fy) + bottom * fy;
}

float Arg(int argc, wchar_t** argv, const wchar_t* name, float fallback) {
    for (int i = 3; i + 1 < argc; ++i) {
        if (std::wcscmp(argv[i], name) == 0) return static_cast<float>(_wtof(argv[i + 1]));
    }
    return fallback;
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc < 3) {
        std::printf("Usage: lumen_refraction_preview <in.png> <out.png> [--refraction DIPs] [--blur DIPs]\n"
                    "       [--tint 0-1] [--highlight 0-1] [--radius DIPs] [--rect l,t,r,b] [--scale S]\n");
        return 2;
    }
    if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return 1;
    int result = 1;
    {
        Com<IWICImagingFactory> wic;
        Image backdrop;
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))) ||
            !Load(wic.p, argv[1], backdrop)) {
            std::printf("Cannot read %ls\n", argv[1]);
        } else {
            const float scale = Arg(argc, argv, L"--scale", 1.0f);
            const float refraction = Arg(argc, argv, L"--refraction", 14.0f);
            const float blur = Arg(argc, argv, L"--blur", 8.0f) * scale;
            const float tint = Arg(argc, argv, L"--tint", 0.2f);
            const float highlight = Arg(argc, argv, L"--highlight", 0.6f);
            const float radius = Arg(argc, argv, L"--radius", 24.0f) * scale;
            RectF shape{backdrop.width * 0.2f, backdrop.height * 0.35f, backdrop.width * 0.8f,
                        backdrop.height * 0.65f};
            for (int i = 3; i + 1 < argc; ++i) {
                if (std::wcscmp(argv[i], L"--rect") == 0) {
                    swscanf_s(argv[i + 1], L"%f,%f,%f,%f", &shape.left, &shape.top, &shape.right, &shape.bottom);
                }
            }
            const Lens lens = LensFromSettings(refraction, highlight, scale);
            const Image blurred = Blur(backdrop, blur);
            Image out = backdrop;
            for (int y = 0; y < out.height; ++y) {
                for (int x = 0; x < out.width; ++x) {
                    const float px = x + 0.5f, py = y + 0.5f;
                    if (RoundedRectDistance(px, py, shape, radius, nullptr) >= 0.0f) continue;
                    const LensSample s = LensAt(px, py, shape, radius, lens);
                    float* q = out.At(x, y);
                    q[2] = Read(blurred, s.red, 2);
                    q[1] = Read(blurred, s.green, 1);
                    q[0] = Read(blurred, s.blue, 0);
                    for (int c = 0; c < 3; ++c) q[c] = q[c] * (1.0f - tint);           // dark tint
                    for (int c = 0; c < 3; ++c) q[c] = q[c] + (1.0f - q[c]) * s.light; // edge light
                }
            }
            if (Save(wic.p, argv[2], out)) {
                std::printf("wrote %ls (lens: shift %.1f px, band %.1f px)\n", argv[2], lens.strength, lens.bevel);
                result = 0;
            } else {
                std::printf("Cannot write %ls\n", argv[2]);
            }
        }
    }
    CoUninitialize();
    return result;
}
