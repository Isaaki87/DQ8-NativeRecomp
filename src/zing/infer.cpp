// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
#include "zing/infer.hpp"
#include "util/files.hpp"
#include "util/sha256.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <stdexcept>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <d3dkmthk.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#define ORT_API_MANUAL_INIT
#include "dml_provider_factory.h"
#include "onnxruntime_cxx_api.h"
#endif

namespace alchemy::zing {
namespace {
constexpr int kW = 512, kH = 448, kScale = 4;
constexpr double kPi = 3.14159265358979323846;

// Entero de 16 bits con el formato de media precisión. Solo para constantes: no hace falta que sea rápido.
std::uint16_t half(float v) {
    std::uint32_t u;
    std::memcpy(&u, &v, 4);
    const std::uint32_t sign = u >> 16 & 0x8000u, mant = (u & 0x7FFFFFu) | 0x800000u;
    const int e = static_cast<int>(u >> 23 & 255) - 112;
    if (e >= 31) return static_cast<std::uint16_t>(sign | 0x7C00u);
    if (e <= 0) {
        if (e < -10) return static_cast<std::uint16_t>(sign);
        const int shift = 14 - e;
        return static_cast<std::uint16_t>(sign | ((mant + (1u << (shift - 1))) >> shift));
    }
    return static_cast<std::uint16_t>(sign | ((static_cast<std::uint32_t>(e) << 10) + (((mant & 0x7FFFFFu) + 0x1000u) >> 13)));
}

// Pesos de Lanczos de tres lóbulos de `from` muestras a `to`, una fila por muestra de salida; con filtro al reducir.
std::vector<float> lanczos(int from, int to) {
    std::vector<float> m(static_cast<std::size_t>(from) * static_cast<std::size_t>(to));
    const double s = static_cast<double>(from) / to, f = std::max(s, 1.0);
    const auto sinc = [](double x) { return std::abs(x) < 1e-9 ? 1.0 : std::sin(kPi * x) / (kPi * x); };
    for (int y = 0; y < to; ++y) {
        const double centre = (y + 0.5) * s - 0.5;
        double sum = 0;
        std::vector<double> row(static_cast<std::size_t>(from));
        for (int i = std::max(0, static_cast<int>(centre - 3 * f)); i < std::min(from, static_cast<int>(centre + 3 * f) + 2); ++i)
            if (const double d = (i - centre) / f; std::abs(d) < 3) sum += row[static_cast<std::size_t>(i)] = sinc(d) * sinc(d / 3);
        for (int i = 0; i < from; ++i) m[static_cast<std::size_t>(y) * static_cast<std::size_t>(from) + static_cast<std::size_t>(i)] = static_cast<float>(row[static_cast<std::size_t>(i)] / sum);
    }
    return m;
}
}

#ifdef _WIN32
using Microsoft::WRL::ComPtr;

std::vector<Gpu> gpus() {
    std::vector<Gpu> out;
    ComPtr<IDXGIFactory6> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return out;
    ComPtr<IDXGIAdapter1> a;
    for (UINT i = 0; factory->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(a.ReleaseAndGetAddressOf())) != DXGI_ERROR_NOT_FOUND; ++i) {
        DXGI_ADAPTER_DESC1 d{};
        a->GetDesc1(&d);
        if (d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) continue;
        Gpu g;
        char name[256] = "";
        WideCharToMultiByte(CP_UTF8, 0, d.Description, -1, name, sizeof name, nullptr, nullptr);
        g.name = name, g.memory = d.DedicatedVideoMemory, g.integrated = d.DedicatedVideoMemory < (std::uint64_t{1} << 30), g.luid_low = d.AdapterLuid.LowPart, g.luid_high = d.AdapterLuid.HighPart;
        ComPtr<IDXGIAdapter1> b;
        for (UINT k = 0; factory->EnumAdapters1(k, b.ReleaseAndGetAddressOf()) != DXGI_ERROR_NOT_FOUND; ++k) {
            DXGI_ADAPTER_DESC1 e{};
            b->GetDesc1(&e);
            if (e.AdapterLuid.LowPart == d.AdapterLuid.LowPart && e.AdapterLuid.HighPart == d.AdapterLuid.HighPart) { g.index = static_cast<int>(k); break; }
        }
        out.push_back(std::move(g));
    }
    return out;
}

std::uint64_t free_memory(const Gpu &gpu) {
    ComPtr<IDXGIFactory4> factory;
    ComPtr<IDXGIAdapter3> a;
    DXGI_QUERY_VIDEO_MEMORY_INFO local{}, shared{};
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))) || FAILED(factory->EnumAdapterByLuid(LUID{gpu.luid_low, gpu.luid_high}, IID_PPV_ARGS(&a)))) return 0;
    // El presupuesto baja cuando otro programa, como el juego, necesita memoria.
    a->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &local), a->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL, &shared);
    const auto left = [](const DXGI_QUERY_VIDEO_MEMORY_INFO &m) { return m.Budget > m.CurrentUsage ? m.Budget - m.CurrentUsage : 0; };
    return left(local) + (gpu.integrated ? left(shared) : 0);
}

GpuState gpu_state(const Gpu &gpu) {
    GpuState s;
    D3DKMT_OPENADAPTERFROMLUID open{};
    open.AdapterLuid = {gpu.luid_low, gpu.luid_high};
    if (D3DKMTOpenAdapterFromLuid(&open) < 0) return s;
    D3DKMT_ADAPTER_PERFDATA data{};
    D3DKMT_QUERYADAPTERINFO q{};
    q.hAdapter = open.hAdapter, q.Type = KMTQAITYPE_ADAPTERPERFDATA, q.pPrivateDriverData = &data, q.PrivateDriverDataSize = sizeof data;
    if (D3DKMTQueryAdapterInfo(&q) >= 0) s.temperature = data.Temperature / 10.0, s.power_percent = data.Power / 10.0;
    D3DKMT_CLOSEADAPTER close{open.hAdapter};
    D3DKMTCloseAdapter(&close);
    return s;
}

struct Engine::Impl {
    bool gpu = false;
    std::string name;
    std::unique_ptr<Ort::Env> env;
    std::unique_ptr<Ort::Session> restorer, middle;
    Ort::MemoryInfo cpu{nullptr}, device{nullptr};
    int width = 0, height = 0;
    std::vector<std::uint16_t> rows, columns;
    std::vector<std::uint8_t> nine;
    Ort::Value state{nullptr};
    // Interpolación: lados múltiplos de 64 y una rejilla de coordenadas.
    int wide = 0, tall = 0;
    std::vector<float> grid;
    std::vector<std::uint8_t> left, right, padded;

    std::vector<std::uint16_t> blank;
    void clear() {
        const std::array<std::int64_t, 4> shape{1, 112, kH, kW};
        blank.assign(112u * kH * kW, 0);
        state = Ort::Value::CreateTensor(cpu, blank.data(), blank.size() * 2, shape.data(), 4, ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16);
    }
    template <typename T> Ort::Value tensor(std::vector<T> &v, std::initializer_list<std::int64_t> shape, ONNXTensorElementDataType type) {
        return Ort::Value::CreateTensor(cpu, v.data(), v.size() * sizeof(T), shape.begin(), shape.size(), type);
    }
};

Engine::Engine(const std::filesystem::path &folder, const Gpu *gpu, int threads, bool interpolate) : impl_(std::make_unique<Impl>()) {
    Impl &s = *impl_;
    // Junto al ejecutable, o donde las tiene el proyecto: así no hay dos copias.
    const auto find = [&](const char *file, const char *kept) {
        std::error_code ec;
        const auto there = folder.parent_path().parent_path().parent_path() / "external" / kept / file;
        return !std::filesystem::exists(folder / file, ec) && std::filesystem::exists(there, ec) ? there : folder / file;
    };
    static HMODULE library = nullptr;
    if (!library) library = LoadLibraryExW(std::filesystem::absolute(find("onnxruntime.dll", "onnxruntime/bin")).c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!library) throw std::runtime_error("falta " + util::to_utf8(folder / "onnxruntime.dll") + ": prepara el generador con tools/zing/preparar.py");
    const auto base = reinterpret_cast<const OrtApiBase *(ORT_API_CALL *)()>(reinterpret_cast<void *>(GetProcAddress(library, "OrtGetApiBase")));
    const OrtApi *api = base ? base()->GetApi(ORT_API_VERSION) : nullptr;
    if (!api) throw std::runtime_error("onnxruntime.dll es de otra version");
    Ort::InitApi(api);
    try {
        s.env = std::make_unique<Ort::Env>(ORT_LOGGING_LEVEL_ERROR, "zing");
        s.env->DisableTelemetryEvents();
        s.cpu = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
        Ort::SessionOptions o;
        o.SetGraphOptimizationLevel(ORT_ENABLE_ALL);
        if (gpu) {
            o.DisableMemPattern(), o.SetExecutionMode(ORT_SEQUENTIAL);
            const OrtDmlApi *dml = nullptr;
            Ort::ThrowOnError(api->GetExecutionProviderApi("DML", ORT_API_VERSION, reinterpret_cast<const void **>(&dml)));
            Ort::ThrowOnError(dml->SessionOptionsAppendExecutionProvider_DML(o, gpu->index));
            s.device = Ort::MemoryInfo("DML", OrtDeviceAllocator, 0, OrtMemTypeDefault);
            s.gpu = true;
        } else o.SetIntraOpNumThreads(threads);
        const auto open = [&](const char *file) {
            const auto d = util::read_file(find(file, "zing"), 256u << 20);
            s.name += (s.name.empty() ? "" : "+") + std::string(file).substr(0, std::strlen(file) - 5) + "-" + util::hex(util::sha256(d)).substr(0, 12);
            return std::make_unique<Ort::Session>(*s.env, d.data(), d.size(), o);
        };
        s.restorer = open("restaurar.onnx");
        if (interpolate) s.middle = open("intermedia.onnx");
    } catch (const Ort::Exception &e) { throw std::runtime_error(std::string("no arranca la inferencia: ") + e.what()); }
    s.nine.resize(static_cast<std::size_t>(kW) * kH * 9);
    s.clear();
}
Engine::~Engine() = default;
std::string Engine::model() const { return impl_->name; }
void Engine::reset() { impl_->clear(); }

void Engine::output(int width, int height) {
    Impl &s = *impl_;
    if (s.width == width && s.height == height) return;
    s.width = width, s.height = height;
    const auto r = lanczos(kH * kScale, height), c = lanczos(kW * kScale, width);
    s.rows.resize(r.size()), s.columns.resize(c.size());
    std::transform(r.begin(), r.end(), s.rows.begin(), half);
    for (std::size_t x = 0; x < static_cast<std::size_t>(width); ++x)
        for (std::size_t i = 0; i < kW * kScale; ++i) s.columns[i * static_cast<std::size_t>(width) + x] = half(c[x * kW * kScale + i]);
    s.wide = (width + 63) / 64 * 64, s.tall = (height + 63) / 64 * 64;
    const std::size_t n = static_cast<std::size_t>(s.wide) * static_cast<std::size_t>(s.tall);
    s.grid.resize(n * 2);
    for (int y = 0; y < s.tall; ++y)
        for (int x = 0; x < s.wide; ++x) {
            const std::size_t i = static_cast<std::size_t>(y) * static_cast<std::size_t>(s.wide) + static_cast<std::size_t>(x);
            s.grid[i] = -1 + 2.0f * static_cast<float>(x) / static_cast<float>(s.wide - 1), s.grid[n + i] = -1 + 2.0f * static_cast<float>(y) / static_cast<float>(s.tall - 1);
        }
}

void Engine::restore(const Rgb &before, const Rgb &now, const Rgb &after, Rgb &out) {
    Impl &s = *impl_;
    for (std::size_t i = 0; i < static_cast<std::size_t>(kW) * kH; ++i)
        for (std::size_t c = 0; c < 3; ++c) s.nine[i * 9 + c] = before[i * 3 + c], s.nine[i * 9 + 3 + c] = now[i * 3 + c], s.nine[i * 9 + 6 + c] = after[i * 3 + c];
    out.resize(static_cast<std::size_t>(s.width) * static_cast<std::size_t>(s.height) * 3);
    try {
        Ort::IoBinding io(*s.restorer);
        const auto images = s.tensor(s.nine, {1, kH, kW, 9}, ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT8);
        const auto rows = s.tensor(s.rows, {s.height, kH * kScale}, ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16), columns = s.tensor(s.columns, {kW * kScale, s.width}, ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16);
        auto result = s.tensor(out, {1, s.height, s.width, 3}, ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT8);
        io.BindInput("imagenes", images), io.BindInput("estado", s.state), io.BindInput("filas", rows), io.BindInput("columnas", columns);
        io.BindOutput("salida", result);
        io.BindOutput("estado_nuevo", s.gpu ? s.device : s.cpu);  // no sale de la GPU
        s.restorer->Run(Ort::RunOptions{nullptr}, io);
        s.state = std::move(io.GetOutputValues()[1]);
    } catch (const Ort::Exception &e) { throw std::runtime_error(std::string("falla la restauracion: ") + e.what()); }
}

void Engine::between(const Rgb &a, const Rgb &b, float t, Rgb &out) {
    Impl &s = *impl_;
    const std::size_t w = static_cast<std::size_t>(s.width), wide = static_cast<std::size_t>(s.wide), row = w * 3;
    const auto pad = [&](const Rgb &from, std::vector<std::uint8_t> &to) {  // repite el borde
        to.resize(wide * static_cast<std::size_t>(s.tall) * 3);
        for (int y = 0; y < s.tall; ++y) {
            std::uint8_t *o = &to[static_cast<std::size_t>(y) * wide * 3];
            std::memcpy(o, &from[static_cast<std::size_t>(std::min(y, s.height - 1)) * row], row);
            for (std::size_t x = w; x < wide; ++x) std::memcpy(o + x * 3, o + row - 3, 3);
        }
    };
    pad(a, s.left), pad(b, s.right);
    s.padded.resize(s.left.size()), out.resize(row * static_cast<std::size_t>(s.height));
    std::vector<std::uint16_t> moment{half(t)};
    std::vector<float> step{2.0f / static_cast<float>(s.wide - 1), 2.0f / static_cast<float>(s.tall - 1)};
    try {
        Ort::IoBinding io(*s.middle);
        const auto x = s.tensor(s.left, {1, s.tall, s.wide, 3}, ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT8), y = s.tensor(s.right, {1, s.tall, s.wide, 3}, ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT8);
        const auto m = s.tensor(moment, {1, 1, 1, 1}, ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16), g = s.tensor(s.grid, {1, 2, s.tall, s.wide}, ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT), p = s.tensor(step, {1, 2, 1, 1}, ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT);
        const auto result = s.tensor(s.padded, {1, s.tall, s.wide, 3}, ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT8);
        io.BindInput("antes", x), io.BindInput("despues", y), io.BindInput("instante", m), io.BindInput("rejilla", g), io.BindInput("paso", p), io.BindOutput("salida", result);
        s.middle->Run(Ort::RunOptions{nullptr}, io);
    } catch (const Ort::Exception &e) { throw std::runtime_error(std::string("falla la interpolacion: ") + e.what()); }
    for (int y = 0; y < s.height; ++y) std::memcpy(&out[static_cast<std::size_t>(y) * row], &s.padded[static_cast<std::size_t>(y) * wide * 3], row);
}
#else
struct Engine::Impl {};
std::vector<Gpu> gpus() { return {}; }
std::uint64_t free_memory(const Gpu &) { return 0; }
GpuState gpu_state(const Gpu &) { return {}; }
Engine::Engine(const std::filesystem::path &, const Gpu *, int, bool) { throw std::runtime_error("ZING solo genera en Windows"); }
Engine::~Engine() = default;
std::string Engine::model() const { return {}; }
void Engine::reset() {}
void Engine::output(int, int) {}
void Engine::restore(const Rgb &, const Rgb &, const Rgb &, Rgb &) {}
void Engine::between(const Rgb &, const Rgb &, float, Rgb &) {}
#endif

}
