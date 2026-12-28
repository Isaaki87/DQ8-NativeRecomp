// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
#include "launcher/canvas.hpp"
#include "util/files.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <unordered_map>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d11_1.h>
#include <d3dcompiler.h>
#include <dcomp.h>
#include <dxgi1_3.h>
#include <wincodec.h>
#include <wrl/client.h>

namespace alchemy::launcher {
using Microsoft::WRL::ComPtr;
namespace {
constexpr int kAtlas = 2048;
constexpr std::size_t kVertices = 6 * 8192;

struct Vertex { float x, y, u, v; float r, g, b, a; };

constexpr char kShader[] = R"(
cbuffer C : register(b0) { float2 size; float mode; float unused; float4 source; };
Texture2D tex : register(t0); SamplerState smooth : register(s0); SamplerState wrap : register(s1);
struct V { float4 p : SV_Position; float2 uv : TEXCOORD; float4 c : COLOR; };
V vs(float2 p : POSITION, float2 uv : TEXCOORD, float4 c : COLOR) { V o; o.p = float4(p.x / size.x * 2 - 1, 1 - p.y / size.y * 2, 0, 1); o.uv = uv; o.c = float4(c.rgb * c.a, c.a); return o; }
// Catmull-Rom: solo se usa una vez, al llevar el fondo al tamaño de la pantalla.
float4 cubic(float2 uv) {
    float2 at = uv * source.xy - 0.5, f = frac(at), base = floor(at) + 0.5; float4 sum = 0;
    for (int y = -1; y <= 2; ++y) for (int x = -1; x <= 2; ++x) {
        float2 d = abs(float2(x, y) - f);
        float2 w = d < 1 ? ((1.5 * d - 2.5) * d) * d + 1 : ((-0.5 * d + 2.5) * d - 4) * d + 2;
        sum += tex.SampleLevel(wrap, (base + float2(x, y)) / source.xy, 0) * w.x * w.y;
    }
    return saturate(sum);
}
float4 ps(V i) : SV_Target {
    if (mode < 0.5) return i.c * tex.Sample(smooth, i.uv).r;
    if (mode < 1.5) return i.c.a * tex.Sample(smooth, i.uv);
    if (mode < 2.5) return i.c.a * tex.Sample(wrap, i.uv);
    return cubic(i.uv);
}
)";

char32_t next(std::string_view s, std::size_t &i) {
    const auto b = [&](std::size_t k) { return k < s.size() ? static_cast<unsigned char>(s[k]) : 0u; };
    const unsigned c = b(i);
    if (c < 0x80) return ++i, c;
    if (c < 0xE0) return i += 2, (c & 31) << 6 | (b(i - 1) & 63);
    if (c < 0xF0) return i += 3, (c & 15) << 12 | (b(i - 2) & 63) << 6 | (b(i - 1) & 63);
    return i += 4, U'?';
}

using text::Outline;
using text::Point;
void curve(std::vector<Point> &c, Point a, Point b, Point d) {  // cuadrática desde el último punto
    const Point s = c.empty() ? a : c.back();
    for (int i = 1; i <= 12; ++i) {
        const float t = static_cast<float>(i) / 12, u = 1 - t;
        c.push_back({u * u * s.x + 2 * u * t * b.x + t * t * d.x, u * u * s.y + 2 * u * t * b.y + t * t * d.y});
    }
}
std::vector<Point> circle(float x, float y, float r, bool hole = false) {
    std::vector<Point> c;
    for (int i = 0; i < 72; ++i) {
        const float a = static_cast<float>(hole ? 72 - i : i) * 6.2831853f / 72;
        c.push_back({x + r * std::cos(a), y + r * std::sin(a)});
    }
    return c;
}

// En un cuadro de 1 x 1, con la y hacia abajo.
Outline outline(Shape s) {
    Outline o;
    const auto bar = [&](Point a, Point b, float w) {
        const float dx = b.x - a.x, dy = b.y - a.y, l = std::sqrt(dx * dx + dy * dy), nx = -dy / l * w / 2, ny = dx / l * w / 2;
        o.contours.push_back({{a.x + nx, a.y + ny}, {b.x + nx, b.y + ny}, {b.x - nx, b.y - ny}, {a.x - nx, a.y - ny}});
    };
    switch (s) {
    case Shape::dagger_blade: {  // apunta a la derecha
        std::vector<Point> c{{0.36f, 0.40f}};
        curve(c, {}, {0.74f, 0.30f}, {1.0f, 0.5f});
        curve(c, {}, {0.74f, 0.70f}, {0.36f, 0.60f});
        o.contours.push_back(c);
        break;
    }
    case Shape::dagger_grip: {
        std::vector<Point> guard{{0.30f, 0.12f}};
        curve(guard, {}, {0.36f, 0.20f}, {0.355f, 0.5f});
        curve(guard, {}, {0.36f, 0.80f}, {0.30f, 0.88f});
        curve(guard, {}, {0.24f, 0.80f}, {0.275f, 0.5f});
        curve(guard, {}, {0.24f, 0.20f}, {0.30f, 0.12f});
        o.contours.push_back(guard);
        o.contours.push_back({{0.12f, 0.43f}, {0.28f, 0.40f}, {0.28f, 0.60f}, {0.12f, 0.57f}});
        o.contours.push_back(circle(0.08f, 0.5f, 0.08f));
        break;
    }
    case Shape::corner: {  // esquina superior izquierda: filete que se afila, dos hojas y un rombo
        o.contours.push_back({{0, 0}, {1, 0}, {0.80f, 0.075f}, {0.10f, 0.10f}, {0.075f, 0.80f}, {0, 1}});
        std::vector<Point> leaf{{0.20f, 0.20f}};
        curve(leaf, {}, {0.42f, 0.36f}, {0.86f, 0.20f});
        curve(leaf, {}, {0.50f, 0.20f}, {0.20f, 0.20f});
        std::vector<Point> other;
        for (const Point p : leaf) other.push_back({p.y, p.x});
        o.contours.push_back({leaf.rbegin(), leaf.rend()}), o.contours.push_back(other);
        o.contours.push_back({{0.44f, 0.36f}, {0.52f, 0.44f}, {0.44f, 0.52f}, {0.36f, 0.44f}});
        break;
    }
    case Shape::flourish: {  // adorno central de los títulos: rombo con dos hojas
        o.contours.push_back({{0.5f, 0.08f}, {0.545f, 0.5f}, {0.5f, 0.92f}, {0.455f, 0.5f}});
        std::vector<Point> r{{0.57f, 0.5f}};
        curve(r, {}, {0.72f, 0.14f}, {1.0f, 0.5f});
        curve(r, {}, {0.72f, 0.60f}, {0.57f, 0.5f});
        std::vector<Point> l;
        for (const Point p : r) l.push_back({1 - p.x, p.y});
        o.contours.push_back(r), o.contours.push_back({l.rbegin(), l.rend()});
        break;
    }
    case Shape::disc: o.contours.push_back(circle(0.5f, 0.5f, 0.48f)); break;
    case Shape::ring: o.contours.push_back(circle(0.5f, 0.5f, 0.48f)), o.contours.push_back(circle(0.5f, 0.5f, 0.42f, true)); break;
    case Shape::circle: o.contours.push_back(circle(0.5f, 0.5f, 0.26f)), o.contours.push_back(circle(0.5f, 0.5f, 0.18f, true)); break;
    case Shape::cross: bar({0.28f, 0.28f}, {0.72f, 0.72f}, 0.09f), bar({0.28f, 0.72f}, {0.72f, 0.28f}, 0.09f); break;
    case Shape::square: bar({0.28f, 0.31f}, {0.72f, 0.31f}, 0.08f), bar({0.28f, 0.69f}, {0.72f, 0.69f}, 0.08f), bar({0.31f, 0.28f}, {0.31f, 0.72f}, 0.08f), bar({0.69f, 0.28f}, {0.69f, 0.72f}, 0.08f); break;
    case Shape::triangle: bar({0.5f, 0.24f}, {0.76f, 0.68f}, 0.08f), bar({0.76f, 0.66f}, {0.24f, 0.66f}, 0.08f), bar({0.24f, 0.68f}, {0.5f, 0.24f}, 0.08f); break;
    case Shape::arrow_left: o.contours.push_back({{0.72f, 0.12f}, {0.72f, 0.88f}, {0.24f, 0.5f}}); break;
    case Shape::arrow_right: o.contours.push_back({{0.28f, 0.12f}, {0.76f, 0.5f}, {0.28f, 0.88f}}); break;
    case Shape::arrow_up: o.contours.push_back({{0.12f, 0.72f}, {0.5f, 0.24f}, {0.88f, 0.72f}}); break;
    case Shape::arrow_down: o.contours.push_back({{0.12f, 0.28f}, {0.88f, 0.28f}, {0.5f, 0.76f}}); break;
    case Shape::check: bar({0.16f, 0.52f}, {0.42f, 0.78f}, 0.13f), bar({0.38f, 0.80f}, {0.86f, 0.22f}, 0.13f); break;
    default: break;
    }
    return o;
}

struct Decoded { std::vector<std::uint32_t> pixels; int w = 0, h = 0; };

ComPtr<IWICImagingFactory> imaging() {
    static thread_local const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    (void)com;
    ComPtr<IWICImagingFactory> f;
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f));
    return f;
}

bool decode(const std::filesystem::path &file, Decoded &out, bool premultiplied) {
    const auto f = imaging();
    ComPtr<IWICBitmapDecoder> d;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICFormatConverter> c;
    UINT w = 0, h = 0;
    if (!f || FAILED(f->CreateDecoderFromFilename(file.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &d)) || FAILED(d->GetFrame(0, &frame)) || FAILED(f->CreateFormatConverter(&c)) ||
        FAILED(c->Initialize(frame.Get(), premultiplied ? GUID_WICPixelFormat32bppPRGBA : GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)) || FAILED(c->GetSize(&w, &h)) || !w || !h ||
        w > 16384 || h > 16384) return false;
    out.w = static_cast<int>(w), out.h = static_cast<int>(h), out.pixels.resize(std::size_t{w} * h);
    return SUCCEEDED(c->CopyPixels(nullptr, w * 4, static_cast<UINT>(out.pixels.size() * 4), reinterpret_cast<BYTE *>(out.pixels.data())));
}

// Une el borde derecho con el izquierdo. Primero iguala la viñeta de los lados, que se vería como una franja oscura, y luego funde un
// tramo corto, para no tocar lo dibujado.
Decoded seamless(const Decoded &in) {
    const int fade = std::max(8, in.w * 26 / 1000), flat = in.w * 7 / 100, w = in.w - fade;
    std::vector<float> column(static_cast<std::size_t>(in.w));
    for (int x = 0; x < in.w; ++x) {
        std::vector<float> v;  // la mediana: las islas claras no cuentan
        for (int y = 0; y < in.h; y += 4) {
            const std::uint32_t p = in.pixels[static_cast<std::size_t>(y) * in.w + x];
            v.push_back(static_cast<float>((p & 255) * 2 + (p >> 8 & 255) * 5 + (p >> 16 & 255)) / 8);
        }
        std::nth_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(v.size() / 2), v.end());
        column[static_cast<std::size_t>(x)] = std::max(v[v.size() / 2], 1.0f);
    }
    const auto mean = [&](int a, int b) { float s = 0; for (int x = a; x < b; ++x) s += column[static_cast<std::size_t>(x)]; return s / static_cast<float>(b - a); };
    const float inside = (mean(flat, flat * 2) + mean(in.w - flat * 2, in.w - flat)) / 2;
    std::vector<float> gain(static_cast<std::size_t>(in.w), 1.0f);
    for (int x = 0; x < flat; ++x) {
        const float t = 1 - static_cast<float>(x) / static_cast<float>(flat), s = t * t * (3 - 2 * t);
        const int l = std::max(4, x), r = in.w - 1 - l;
        gain[static_cast<std::size_t>(x)] = 1 + (std::clamp(inside / mean(l - 4, l + 5), 0.6f, 3.0f) - 1) * s;
        gain[static_cast<std::size_t>(in.w - 1 - x)] = 1 + (std::clamp(inside / mean(r - 4, std::min(r + 5, in.w)), 0.6f, 3.0f) - 1) * s;
    }
    Decoded out;
    out.w = w, out.h = in.h, out.pixels.resize(static_cast<std::size_t>(w) * in.h);
    for (int y = 0; y < in.h; ++y)
        for (int x = 0; x < w; ++x) {
            const auto at = [&](int c, int channel) { return std::min(255.0f, static_cast<float>(in.pixels[static_cast<std::size_t>(y) * in.w + c] >> (8 * channel) & 255) * gain[static_cast<std::size_t>(c)]); };
            std::uint32_t p = 0xFF000000u;
            const float t = x < fade ? static_cast<float>(x) / static_cast<float>(fade) : 1, s = t * t * (3 - 2 * t);
            for (int k = 0; k < 3; ++k) p |= static_cast<std::uint32_t>((x < fade ? at(x, k) * s + at(w + x, k) * (1 - s) : at(x, k)) + 0.5f) << (8 * k);
            out.pixels[static_cast<std::size_t>(y) * w + x] = p;
        }
    return out;
}
}

Color mix(Color a, Color b, float t) { return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t}; }

struct Canvas::Impl {
    HWND window = nullptr;
    std::string name;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<IDXGISwapChain1> chain;
    ComPtr<IDCompositionDevice> composition;
    ComPtr<IDCompositionTarget> target;
    ComPtr<IDCompositionVisual> visual;
    ComPtr<ID3D11Texture2D> surface;  // sin ventana, y para capturar
    ComPtr<ID3D11RenderTargetView> view;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11InputLayout> layout;
    ComPtr<ID3D11Buffer> vertices, constants;
    ComPtr<ID3D11SamplerState> smooth, wrap;
    ComPtr<ID3D11BlendState> blend;
    ComPtr<ID3D11RasterizerState> raster;
    ComPtr<ID3D11Texture2D> atlas;
    ComPtr<ID3D11ShaderResourceView> atlas_view;
    struct Image { ComPtr<ID3D11ShaderResourceView> view; };
    std::vector<Image> images;
    Decoded loop;  // el fondo continuo, a su tamaño
    ComPtr<ID3D11ShaderResourceView> back;
    int back_w = 0, back_h = 0;
    float zoom = 1.1f, center = 0.5f;

    std::vector<std::uint8_t> font_file;
    std::unique_ptr<text::OutlineFont> font;
    struct Glyph { short x, y, w, h; float left, top, advance; };  // recorte, y dónde va respecto a la pluma
    std::unordered_map<std::uint64_t, Glyph> glyphs;
    int shelf_x = 0, shelf_y = 0, shelf_h = 0;

    std::vector<Vertex> batch;
    ID3D11ShaderResourceView *bound = nullptr;
    float mode = 0;
    int width = 0, height = 0;
    bool shown = false;
    RECT scissor{};

    void reset_atlas() {
        glyphs.clear(), shelf_x = 4, shelf_y = 0, shelf_h = 4;
        const std::uint8_t solid[16] = {255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255};
        const D3D11_BOX b{0, 0, 0, 4, 4, 1};
        context->UpdateSubresource(atlas.Get(), 0, &b, solid, 4, 0);
    }

    const Glyph &place(std::uint64_t key, int w, int h, float left, float top, float advance, const std::vector<std::uint8_t> &pixels) {
        if (w > 0 && h > 0) {
            if (shelf_x + w + 1 > kAtlas) shelf_x = 0, shelf_y += shelf_h + 1, shelf_h = 0;
            if (shelf_y + h + 1 > kAtlas) flush(), reset_atlas();
            const D3D11_BOX b{static_cast<UINT>(shelf_x), static_cast<UINT>(shelf_y), 0, static_cast<UINT>(shelf_x + w), static_cast<UINT>(shelf_y + h), 1};
            context->UpdateSubresource(atlas.Get(), 0, &b, pixels.data(), static_cast<UINT>(w), 0);
        }
        const Glyph g{static_cast<short>(shelf_x), static_cast<short>(shelf_y), static_cast<short>(w), static_cast<short>(h), left, top, advance};
        if (w > 0) shelf_x += w + 1, shelf_h = std::max(shelf_h, h);
        return glyphs[key] = g;
    }

    const Glyph &glyph(char32_t code, int size) {
        const std::uint64_t key = std::uint64_t{code} << 16 | static_cast<unsigned>(size);
        if (const auto it = glyphs.find(key); it != glyphs.end()) return it->second;
        const float k = static_cast<float>(size) / font->em();
        const Outline o = font->glyph(code);
        const text::Box b = o.box();
        const float left = std::floor(b.x0 * k) - 1, top = std::floor(-b.y1 * k) - 1;
        const int w = o.empty() ? 0 : static_cast<int>(std::ceil(b.x1 * k) - left) + 2, h = o.empty() ? 0 : static_cast<int>(std::ceil(-b.y0 * k) - top) + 2;
        std::vector<std::uint8_t> p;
        if (w > 0 && h > 0) p = text::cover(o, [&](Point q) { return Point{q.x * k - left, -q.y * k - top}; }, w, h, 0, 0);
        return place(key, w, h, left, top, font->advance(code) * k, p);
    }

    const Glyph &drawing(Shape s, int w, int h) {
        const std::uint64_t key = std::uint64_t{1} << 63 | static_cast<std::uint64_t>(s) << 32 | static_cast<std::uint64_t>(w) << 16 | static_cast<unsigned>(h);
        if (const auto it = glyphs.find(key); it != glyphs.end()) return it->second;
        std::vector<std::uint8_t> p;
        if (s == Shape::glow) {
            p.resize(static_cast<std::size_t>(w) * h);
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x) {
                    const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(w) * 2 - 1, v = (static_cast<float>(y) + 0.5f) / static_cast<float>(h) * 2 - 1, d = std::max(0.0f, 1 - u * u - v * v);
                    p[static_cast<std::size_t>(y) * w + x] = static_cast<std::uint8_t>(255 * d * d);
                }
        } else p = text::cover(outline(s), [&](Point q) { return Point{q.x * static_cast<float>(w), q.y * static_cast<float>(h)}; }, w, h, 0, 0);
        return place(key, w, h, 0, 0, 0, p);
    }

    void use(ID3D11ShaderResourceView *v, float m) {
        if (v == bound && m == mode && batch.size() + 6 <= kVertices) return;
        flush(), bound = v, mode = m;
    }
    void quad(float x, float y, float w, float h, float u0, float v0, float u1, float v1, Color a, Color b, Color c, Color d) {  // esquinas: ↖ ↗ ↙ ↘
        if (batch.size() + 6 > kVertices) flush();
        const auto put = [&](float px, float py, float u, float v, Color k) { batch.push_back({px, py, u, v, k.r, k.g, k.b, k.a}); };
        put(x, y, u0, v0, a), put(x + w, y, u1, v0, b), put(x, y + h, u0, v1, c), put(x + w, y, u1, v0, b), put(x + w, y + h, u1, v1, d), put(x, y + h, u0, v1, c);
    }
    void flush() {
        if (batch.empty() || !view) return batch.clear();
        D3D11_MAPPED_SUBRESOURCE m;
        if (SUCCEEDED(context->Map(vertices.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) std::memcpy(m.pData, batch.data(), batch.size() * sizeof(Vertex)), context->Unmap(vertices.Get(), 0);
        set_constants(width, height, mode, loop.w, loop.h);
        context->PSSetShaderResources(0, 1, &bound);
        context->Draw(static_cast<UINT>(batch.size()), 0);
        batch.clear();
    }
    void set_constants(int w, int h, float m, int sw, int sh) {
        const float c[8] = {static_cast<float>(w), static_cast<float>(h), m, 0, static_cast<float>(sw), static_cast<float>(sh), 0, 0};
        context->UpdateSubresource(constants.Get(), 0, nullptr, c, 0, 0);
    }
    void state(ID3D11RenderTargetView *rt, int w, int h) {
        const D3D11_VIEWPORT vp{0, 0, static_cast<float>(w), static_cast<float>(h), 0, 1};
        const UINT stride = sizeof(Vertex), offset = 0;
        ID3D11SamplerState *samplers[] = {smooth.Get(), wrap.Get()};
        context->OMSetRenderTargets(1, &rt, nullptr), context->RSSetViewports(1, &vp), context->RSSetState(raster.Get());
        const D3D11_RECT all{0, 0, w, h};
        context->RSSetScissorRects(1, &all);
        context->IASetInputLayout(layout.Get()), context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context->IASetVertexBuffers(0, 1, vertices.GetAddressOf(), &stride, &offset);
        context->VSSetShader(vs.Get(), nullptr, 0), context->PSSetShader(ps.Get(), nullptr, 0);
        context->VSSetConstantBuffers(0, 1, constants.GetAddressOf()), context->PSSetConstantBuffers(0, 1, constants.GetAddressOf());
        context->PSSetSamplers(0, 2, samplers), context->OMSetBlendState(blend.Get(), nullptr, 0xFFFFFFFF);
    }

    ComPtr<ID3D11ShaderResourceView> texture(const std::uint32_t *p, int w, int h, bool mips) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width = static_cast<UINT>(w), d.Height = static_cast<UINT>(h), d.MipLevels = mips ? 0 : 1, d.ArraySize = 1, d.Format = DXGI_FORMAT_R8G8B8A8_UNORM, d.SampleDesc.Count = 1;
        d.BindFlags = D3D11_BIND_SHADER_RESOURCE | (mips ? D3D11_BIND_RENDER_TARGET : 0), d.MiscFlags = mips ? D3D11_RESOURCE_MISC_GENERATE_MIPS : 0;
        ComPtr<ID3D11Texture2D> t;
        ComPtr<ID3D11ShaderResourceView> v;
        if (FAILED(device->CreateTexture2D(&d, nullptr, &t))) return {};
        context->UpdateSubresource(t.Get(), 0, nullptr, p, static_cast<UINT>(w) * 4, 0);
        if (FAILED(device->CreateShaderResourceView(t.Get(), nullptr, &v))) return {};
        if (mips) context->GenerateMips(v.Get());
        return v;
    }

    // Una sola vez por tamaño de ventana: a partir de aquí mover el fondo es dibujar un rectángulo.
    void prepare_backdrop() {
        if (loop.pixels.empty() || (back && back_w && prepared_w == width && prepared_h == height)) return;
        prepared_w = width, prepared_h = height;
        float w = static_cast<float>(width) * zoom, h = w * static_cast<float>(loop.h) / static_cast<float>(loop.w);
        if (h < static_cast<float>(height)) w *= static_cast<float>(height) / h, h = static_cast<float>(height);
        back_w = std::min(static_cast<int>(w), 8192), back_h = height;
        const float rows = static_cast<float>(height) / h, first = std::clamp(center - rows / 2, 0.0f, 1 - rows);
        D3D11_TEXTURE2D_DESC d{};
        d.Width = static_cast<UINT>(back_w), d.Height = static_cast<UINT>(back_h), d.MipLevels = 1, d.ArraySize = 1, d.Format = DXGI_FORMAT_R8G8B8A8_UNORM, d.SampleDesc.Count = 1;
        d.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
        ComPtr<ID3D11Texture2D> t;
        ComPtr<ID3D11RenderTargetView> rt;
        const auto source = texture(loop.pixels.data(), loop.w, loop.h, false);
        if (!source || FAILED(device->CreateTexture2D(&d, nullptr, &t)) || FAILED(device->CreateRenderTargetView(t.Get(), nullptr, &rt)) || FAILED(device->CreateShaderResourceView(t.Get(), nullptr, back.ReleaseAndGetAddressOf()))) return void(back.Reset());
        const auto keep = view;
        const int kw = width, kh = height;
        view = rt, width = back_w, height = back_h;
        state(rt.Get(), back_w, back_h);
        bound = source.Get(), mode = 3;
        quad(0, 0, static_cast<float>(back_w), static_cast<float>(back_h), 0, first, 1, first + rows, {}, {}, {}, {});
        flush();
        bound = nullptr, view = keep, width = kw, height = kh;
    }
    int prepared_w = 0, prepared_h = 0;
};

Canvas::Canvas() : impl_(std::make_unique<Impl>()) {}
Canvas::~Canvas() { if (impl_->context) impl_->context->ClearState(), impl_->context->Flush(); }
const std::string &Canvas::device() const { return impl_->name; }

bool Canvas::open(void *window, const std::filesystem::path &font, std::string &error) {
    auto &d = *impl_;
    const auto bad = [&](const char *what, HRESULT hr) { char t[96]; std::snprintf(t, sizeof t, "%s: 0x%08lX", what, static_cast<unsigned long>(hr)); return error = t, false; };
    try { d.font_file = util::read_file(font, 32u << 20); } catch (const std::exception &e) { return error = e.what(), false; }
    d.font = std::make_unique<text::OutlineFont>(d.font_file);
    if (!d.font->valid()) return error = util::to_utf8(font) + ": fuente no valida", false;
    HRESULT hr = E_FAIL;
    for (const D3D_DRIVER_TYPE type : {D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP})  // sin GPU, la interfaz sigue funcionando
        if (SUCCEEDED(hr = D3D11CreateDevice(nullptr, type, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, &d.device, nullptr, &d.context))) break;
    if (FAILED(hr)) return bad("D3D11", hr);
    ComPtr<IDXGIDevice> dxgi;
    ComPtr<IDXGIAdapter> adapter;
    d.device.As(&dxgi), dxgi->GetAdapter(&adapter);
    DXGI_ADAPTER_DESC desc{};
    adapter->GetDesc(&desc), d.name = util::to_utf8(std::filesystem::path(desc.Description));

    const HMODULE compiler = LoadLibraryExW(L"d3dcompiler_47.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    const auto compile = compiler ? reinterpret_cast<pD3DCompile>(reinterpret_cast<void *>(GetProcAddress(compiler, "D3DCompile"))) : nullptr;
    if (!compile) return error = "falta d3dcompiler_47.dll", false;
    ComPtr<ID3DBlob> v, p, log;
    if (FAILED(hr = compile(kShader, sizeof kShader - 1, nullptr, nullptr, nullptr, "vs", "vs_4_0", 0, 0, &v, &log)) || FAILED(hr = compile(kShader, sizeof kShader - 1, nullptr, nullptr, nullptr, "ps", "ps_4_0", 0, 0, &p, &log)))
        return error = log ? std::string(static_cast<const char *>(log->GetBufferPointer()), log->GetBufferSize()) : "shader", false;
    d.device->CreateVertexShader(v->GetBufferPointer(), v->GetBufferSize(), nullptr, &d.vs), d.device->CreatePixelShader(p->GetBufferPointer(), p->GetBufferSize(), nullptr, &d.ps);
    const D3D11_INPUT_ELEMENT_DESC in[] = {{"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0}, {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 8, D3D11_INPUT_PER_VERTEX_DATA, 0}, {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0}};
    d.device->CreateInputLayout(in, 3, v->GetBufferPointer(), v->GetBufferSize(), &d.layout);
    D3D11_BUFFER_DESC b{static_cast<UINT>(kVertices * sizeof(Vertex)), D3D11_USAGE_DYNAMIC, D3D11_BIND_VERTEX_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0};
    d.device->CreateBuffer(&b, nullptr, &d.vertices);
    b = {32, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0};
    d.device->CreateBuffer(&b, nullptr, &d.constants);
    D3D11_SAMPLER_DESC s{};
    s.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR, s.AddressU = s.AddressV = s.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP, s.MaxLOD = D3D11_FLOAT32_MAX, s.MipLODBias = -0.5f;
    d.device->CreateSamplerState(&s, &d.smooth);
    s.AddressU = D3D11_TEXTURE_ADDRESS_WRAP, s.MipLODBias = 0;
    d.device->CreateSamplerState(&s, &d.wrap);
    D3D11_BLEND_DESC bl{};
    bl.RenderTarget[0] = {TRUE, D3D11_BLEND_ONE, D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_OP_ADD, D3D11_BLEND_ONE, D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_OP_ADD, D3D11_COLOR_WRITE_ENABLE_ALL};
    d.device->CreateBlendState(&bl, &d.blend);
    D3D11_RASTERIZER_DESC r{};
    r.FillMode = D3D11_FILL_SOLID, r.CullMode = D3D11_CULL_NONE, r.DepthClipEnable = TRUE, r.ScissorEnable = TRUE;
    d.device->CreateRasterizerState(&r, &d.raster);
    D3D11_TEXTURE2D_DESC a{};
    a.Width = a.Height = kAtlas, a.MipLevels = a.ArraySize = 1, a.Format = DXGI_FORMAT_R8_UNORM, a.SampleDesc.Count = 1, a.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(hr = d.device->CreateTexture2D(&a, nullptr, &d.atlas)) || FAILED(hr = d.device->CreateShaderResourceView(d.atlas.Get(), nullptr, &d.atlas_view)) || !d.vs || !d.ps || !d.layout || !d.vertices || !d.constants) return bad("recursos D3D11", hr);
    d.reset_atlas(), d.batch.reserve(kVertices);

    if ((d.window = static_cast<HWND>(window))) {
        if (FAILED(hr = DCompositionCreateDevice(dxgi.Get(), IID_PPV_ARGS(&d.composition))) || FAILED(hr = d.composition->CreateTargetForHwnd(d.window, TRUE, &d.target)) || FAILED(hr = d.composition->CreateVisual(&d.visual)))
            return bad("DirectComposition", hr);
    }
    return true;
}

void Canvas::show(bool on) {
    auto &d = *impl_;
    if (!d.window || on == d.shown) return;
    d.shown = on;
    d.target->SetRoot(on ? d.visual.Get() : nullptr), d.composition->Commit();
    if (!on) {  // durante la partida no se queda ni con la memoria de la pantalla
        d.visual->SetContent(nullptr), d.composition->Commit();
        d.context->OMSetRenderTargets(0, nullptr, nullptr);
        d.view.Reset(), d.surface.Reset(), d.chain.Reset(), d.back.Reset(), d.prepared_w = 0, d.width = d.height = 0;
        d.context->Flush();
        ComPtr<IDXGIDevice3> trim;
        if (SUCCEEDED(d.device.As(&trim))) trim->Trim();
    }
}

bool Canvas::begin(int width, int height, Color clear) {
    auto &d = *impl_;
    if (width <= 0 || height <= 0) return false;
    if (width != d.width || height != d.height || !d.surface) {
        d.context->OMSetRenderTargets(0, nullptr, nullptr);
        d.view.Reset(), d.surface.Reset();
        const UINT w = static_cast<UINT>(width), h = static_cast<UINT>(height);
        if (d.window) {
            HRESULT hr = S_OK;
            if (d.chain) hr = d.chain->ResizeBuffers(0, w, h, DXGI_FORMAT_UNKNOWN, 0);
            else {
                ComPtr<IDXGIDevice> dxgi;
                ComPtr<IDXGIAdapter> adapter;
                ComPtr<IDXGIFactory2> factory;
                d.device.As(&dxgi), dxgi->GetAdapter(&adapter), adapter->GetParent(IID_PPV_ARGS(&factory));
                DXGI_SWAP_CHAIN_DESC1 s{};
                s.Width = w, s.Height = h, s.Format = DXGI_FORMAT_R8G8B8A8_UNORM, s.SampleDesc.Count = 1, s.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT, s.BufferCount = 2;
                s.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL, s.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED, s.Scaling = DXGI_SCALING_STRETCH;
                if (SUCCEEDED(hr = factory->CreateSwapChainForComposition(d.device.Get(), &s, nullptr, &d.chain))) d.visual->SetContent(d.chain.Get()), d.composition->Commit();
            }
            if (FAILED(hr) || FAILED(d.chain->GetBuffer(0, IID_PPV_ARGS(&d.surface)))) return false;
        } else {
            D3D11_TEXTURE2D_DESC t{};
            t.Width = w, t.Height = h, t.MipLevels = t.ArraySize = 1, t.Format = DXGI_FORMAT_R8G8B8A8_UNORM, t.SampleDesc.Count = 1, t.BindFlags = D3D11_BIND_RENDER_TARGET;
            if (FAILED(d.device->CreateTexture2D(&t, nullptr, &d.surface))) return false;
        }
        if (FAILED(d.device->CreateRenderTargetView(d.surface.Get(), nullptr, &d.view))) return false;
        d.width = width, d.height = height;
    }
    d.prepare_backdrop();
    const float c[4] = {clear.r * clear.a, clear.g * clear.a, clear.b * clear.a, clear.a};
    d.context->ClearRenderTargetView(d.view.Get(), c);
    d.state(d.view.Get(), width, height);
    d.batch.clear(), d.bound = d.atlas_view.Get(), d.mode = 0, opacity_ = 1;
    return true;
}

void Canvas::end(bool wait) {
    auto &d = *impl_;
    d.flush();
    if (d.chain) d.chain->Present(wait ? 1 : 0, 0);
    else d.context->Flush();
}

void Canvas::clip(float x, float y, float w, float h) {
    auto &d = *impl_;
    d.flush();
    const D3D11_RECT r = w > 0 ? D3D11_RECT{static_cast<LONG>(x), static_cast<LONG>(y), static_cast<LONG>(x + w), static_cast<LONG>(y + h)} : D3D11_RECT{0, 0, d.width, d.height};
    d.context->RSSetScissorRects(1, &r);
}

void Canvas::gradient(float x, float y, float w, float h, Color top, Color bottom) {
    auto &d = *impl_;
    constexpr float t = 2.0f / kAtlas;
    top = top.with(opacity_), bottom = bottom.with(opacity_);
    d.use(d.atlas_view.Get(), 0), d.quad(x, y, w, h, t, t, t, t, top, top, bottom, bottom);
}
void Canvas::across(float x, float y, float w, float h, Color left, Color right) {
    auto &d = *impl_;
    constexpr float t = 2.0f / kAtlas;
    left = left.with(opacity_), right = right.with(opacity_);
    d.use(d.atlas_view.Get(), 0), d.quad(x, y, w, h, t, t, t, t, left, right, left, right);
}

float Canvas::measure(float size, std::string_view s) {
    const auto &f = *impl_->font;
    float w = 0;
    for (std::size_t i = 0; i < s.size();) w += f.advance(next(s, i));
    return w * size / f.em();
}

float Canvas::text(float x, float baseline, float size, Color c, std::string_view s, Align align) {
    auto &d = *impl_;
    const int px = std::clamp(static_cast<int>(std::lround(size)), 6, 400);
    const float width = measure(static_cast<float>(px), s);
    if (align != Align::left) x -= align == Align::center ? width / 2 : width;
    c = c.with(opacity_), baseline = std::round(baseline);
    constexpr float k = 1.0f / kAtlas;
    for (std::size_t i = 0; i < s.size();) {
        const Impl::Glyph g = d.glyph(next(s, i), px);
        d.use(d.atlas_view.Get(), 0);
        if (g.w) d.quad(std::round(x + g.left), baseline + g.top, g.w, g.h, g.x * k, g.y * k, static_cast<float>(g.x + g.w) * k, static_cast<float>(g.y + g.h) * k, c, c, c, c);
        x += g.advance;
    }
    return width;
}

void Canvas::shape(Shape s, float x, float y, float w, float h, Color c, bool mx, bool my) {
    auto &d = *impl_;
    // El resplandor es suave: basta con un tamaño fijo.
    const int iw = s == Shape::glow ? 64 : std::clamp(static_cast<int>(std::lround(w)), 1, 1024), ih = s == Shape::glow ? 64 : std::clamp(static_cast<int>(std::lround(h)), 1, 1024);
    const Impl::Glyph g = d.drawing(s, iw, ih);
    constexpr float k = 1.0f / kAtlas;
    float u0 = g.x * k, v0 = g.y * k, u1 = static_cast<float>(g.x + g.w) * k, v1 = static_cast<float>(g.y + g.h) * k;
    if (mx) std::swap(u0, u1);
    if (my) std::swap(v0, v1);
    c = c.with(opacity_);
    d.use(d.atlas_view.Get(), 0), d.quad(s == Shape::glow ? x : std::round(x), s == Shape::glow ? y : std::round(y), w, h, u0, v0, u1, v1, c, c, c, c);
}

void Canvas::picture(const Picture &p, float x, float y, float w, float h, float alpha) {
    auto &d = *impl_;
    if (!p || static_cast<std::size_t>(p.id) >= d.images.size() || !d.images[static_cast<std::size_t>(p.id)].view) return;
    const Color c{1, 1, 1, alpha * opacity_};
    d.use(d.images[static_cast<std::size_t>(p.id)].view.Get(), 1), d.quad(x, y, w, h, 0, 0, 1, 1, c, c, c, c);
}

Picture Canvas::load(const std::filesystem::path &file) {
    Decoded i;
    if (!decode(file, i, true)) return {};
    auto &d = *impl_;
    const auto v = d.texture(i.pixels.data(), i.w, i.h, true);
    if (!v) return {};
    std::size_t at = 0;
    while (at < d.images.size() && d.images[at].view) ++at;
    if (at == d.images.size()) d.images.emplace_back();
    d.images[at].view = v;
    return {static_cast<int>(at), i.w, i.h};
}

Picture Canvas::make(const std::uint32_t *rgba, int width, int height) {
    auto &d = *impl_;
    const auto v = d.texture(rgba, width, height, true);
    if (!v) return {};
    d.images.push_back({v});
    return {static_cast<int>(d.images.size()) - 1, width, height};
}

void Canvas::drop(Picture &p) {
    if (p && static_cast<std::size_t>(p.id) < impl_->images.size()) impl_->images[static_cast<std::size_t>(p.id)].view.Reset();
    p = {};
}

bool Canvas::backdrop(const std::filesystem::path &file, float zoom, float center) {
    Decoded i;
    if (!decode(file, i, false) || i.w < 64) return false;
    impl_->loop = seamless(i), impl_->zoom = zoom, impl_->center = center, impl_->back.Reset();
    return true;
}
void Canvas::backdrop_made(const std::uint32_t *rgba, int width, int height, float zoom) {
    impl_->loop = {{rgba, rgba + static_cast<std::size_t>(width) * height}, width, height}, impl_->zoom = zoom, impl_->center = 0.5f, impl_->back.Reset();
}

void Canvas::draw_backdrop(double turns) {
    auto &d = *impl_;
    if (!d.back) return;
    const double at = turns - std::floor(turns);
    const Color c{1, 1, 1, opacity_};
    d.use(d.back.Get(), 2), d.quad(0, 0, static_cast<float>(d.width), static_cast<float>(d.height), static_cast<float>(at), 0, static_cast<float>(at + static_cast<double>(d.width) / d.back_w), 1, c, c, c, c);
}

bool Canvas::capture(const std::filesystem::path &png) {
    auto &d = *impl_;
    if (!d.surface) return false;
    D3D11_TEXTURE2D_DESC t{};
    d.surface->GetDesc(&t);
    t.Usage = D3D11_USAGE_STAGING, t.BindFlags = 0, t.CPUAccessFlags = D3D11_CPU_ACCESS_READ, t.MiscFlags = 0;
    ComPtr<ID3D11Texture2D> copy;
    ComPtr<ID3D11Texture2D> last;
    if (d.chain && FAILED(d.chain->GetBuffer(1, IID_PPV_ARGS(&last)))) return false;  // tras presentar, la que se ve es la otra
    D3D11_MAPPED_SUBRESOURCE m;
    if (FAILED(d.device->CreateTexture2D(&t, nullptr, &copy))) return false;
    d.context->CopyResource(copy.Get(), last ? last.Get() : d.surface.Get());
    if (FAILED(d.context->Map(copy.Get(), 0, D3D11_MAP_READ, 0, &m))) return false;
    std::vector<std::uint32_t> p(std::size_t{t.Width} * t.Height);
    for (UINT y = 0; y < t.Height; ++y) std::memcpy(p.data() + std::size_t{y} * t.Width, static_cast<const char *>(m.pData) + std::size_t{y} * m.RowPitch, std::size_t{t.Width} * 4);
    d.context->Unmap(copy.Get(), 0);
    for (auto &q : p)  // guardada sin premultiplicar
        if (const std::uint32_t a = q >> 24; a && a < 255) {
            std::uint32_t o = a << 24;
            for (int k = 0; k < 24; k += 8) o |= std::min(255u, (q >> k & 255) * 255 / a) << k;
            q = o;
        }
    return encode(png, p.data(), static_cast<int>(t.Width), static_cast<int>(t.Height), static_cast<int>(t.Width), static_cast<int>(t.Height));
}

bool Canvas::encode(const std::filesystem::path &file, const std::uint32_t *rgba, int width, int height, int out_width, int out_height) {
    const auto f = imaging();
    ComPtr<IWICBitmap> bitmap;
    ComPtr<IWICBitmapScaler> scaler;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;
    ComPtr<IWICFormatConverter> convert;
    const bool jpeg = file.extension() == ".jpg";
    if (!f || FAILED(f->CreateBitmapFromMemory(static_cast<UINT>(width), static_cast<UINT>(height), GUID_WICPixelFormat32bppRGBA, static_cast<UINT>(width) * 4, static_cast<UINT>(width) * static_cast<UINT>(height) * 4, reinterpret_cast<BYTE *>(const_cast<std::uint32_t *>(rgba)), &bitmap)) ||
        FAILED(f->CreateBitmapScaler(&scaler)) || FAILED(scaler->Initialize(bitmap.Get(), static_cast<UINT>(out_width), static_cast<UINT>(out_height), WICBitmapInterpolationModeFant)) || FAILED(f->CreateFormatConverter(&convert)) ||
        FAILED(convert->Initialize(scaler.Get(), jpeg ? GUID_WICPixelFormat24bppBGR : GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)) || FAILED(f->CreateStream(&stream)) ||
        FAILED(stream->InitializeFromFilename(file.c_str(), GENERIC_WRITE)) || FAILED(f->CreateEncoder(jpeg ? GUID_ContainerFormatJpeg : GUID_ContainerFormatPng, nullptr, &encoder)) || FAILED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache)) ||
        FAILED(encoder->CreateNewFrame(&frame, nullptr)) || FAILED(frame->Initialize(nullptr)) || FAILED(frame->SetSize(static_cast<UINT>(out_width), static_cast<UINT>(out_height)))) return false;
    WICPixelFormatGUID format = jpeg ? GUID_WICPixelFormat24bppBGR : GUID_WICPixelFormat32bppBGRA;
    return SUCCEEDED(frame->SetPixelFormat(&format)) && SUCCEEDED(frame->WriteSource(convert.Get(), nullptr)) && SUCCEEDED(frame->Commit()) && SUCCEEDED(encoder->Commit());
}

}
