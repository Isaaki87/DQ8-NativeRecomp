// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// M1b: compara la memoria GS del núcleo de producción (core 2, escala x1) con la de la referencia de CPU, palabra a
// palabra y al final de cada campo. Mide y no dicta veredicto: docs/PRUEBA_M1B.md.
// Dispositivo Vulkan sin ventana: adaptado de external/irongs/src/writeback/hw_writeback_replay.cpp (Apache-2.0).
#include "hw_gs_vulkan_device_table.hpp"
#include "hw_gs_vulkan_loader.hpp"
#ifdef IRONGS_DX11
#include "hw_dx11_device.hpp"
#endif
#ifdef IRONGS_DX12
#include "hw_dx12_device.hpp"
#endif
#include "core2/core2_renderer.hpp"
#include "cpuref/cpuref_draw.hpp"
#include "cpuref/cpuref_replay.hpp"
#include "writeback/hw_gs_writeback.hpp"
#include "writeback/hw_writeback_replay_target.hpp"

#if defined(IRONGS_DX11) || defined(IRONGS_DX12)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <dxgi.h>
#endif

#include <algorithm>
#include "core2/core2_api_counts.hpp"
#include <array>
#include <chrono>
#include <bit>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <random>
#include <string>
#include <vector>

using namespace coregs;

namespace {
constexpr std::size_t kMemory = 4u << 20;
std::string g_dump;
std::string g_pixel;  // X,Y: con --censo, las primitivas que lo cubren, con sus vertices

#if defined(IRONGS_DX11) || defined(IRONGS_DX12)
std::string adapter_name(void *adapter) {
    DXGI_ADAPTER_DESC d{};
    std::string name;
    if (adapter && SUCCEEDED(static_cast<IDXGIAdapter *>(adapter)->GetDesc(&d)))
        for (const wchar_t *c = d.Description; *c; ++c) name += *c < 128 ? static_cast<char>(*c) : '?';
    return name;
}
#endif

struct Vulkan {
    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice physical = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    gpu::VulkanHandles handles;
    std::string name;

    bool create(const std::string &adapter, bool ordered, std::string &error) {
        if (!vulkan_loader::load_loader(error)) return false;
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        app.pApplicationName = "alchemy_m1b";
        app.apiVersion = VK_API_VERSION_1_2;
        VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        info.pApplicationInfo = &app;
        if (coregs_hw_vkCreateInstance(&info, nullptr, &instance) != VK_SUCCESS) return error = "vkCreateInstance", false;
        std::vector<std::string> missing;
        if (!vulkan_loader::load_headless_entry_points(instance, missing)) return error = "faltan funciones de instancia", false;
        std::uint32_t count = 0;
        coregs_hw_vkEnumeratePhysicalDevices(instance, &count, nullptr);
        std::vector<VkPhysicalDevice> devices(count);
        coregs_hw_vkEnumeratePhysicalDevices(instance, &count, devices.data());
        std::uint32_t family = 0;
        for (const VkPhysicalDevice candidate : devices) {
            VkPhysicalDeviceProperties props{};
            coregs_hw_vkGetPhysicalDeviceProperties(candidate, &props);
            if (props.apiVersion < VK_API_VERSION_1_2 || (!adapter.empty() && adapter != props.deviceName)) continue;
            std::uint32_t families = 0;
            coregs_hw_vkGetPhysicalDeviceQueueFamilyProperties(candidate, &families, nullptr);
            std::vector<VkQueueFamilyProperties> queues(families);
            coregs_hw_vkGetPhysicalDeviceQueueFamilyProperties(candidate, &families, queues.data());
            for (std::uint32_t f = 0; f < families && !physical; ++f) {
                const VkQueueFlags wanted = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;
                if ((queues[f].queueFlags & wanted) == wanted) physical = candidate, family = f, name = props.deviceName;
            }
            if (physical) break;
        }
        if (!physical) return error = "ningun dispositivo Vulkan 1.2 valido", false;
        const float priority = 1.0f;
        VkDeviceQueueCreateInfo queue{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        queue.queueFamilyIndex = family, queue.queueCount = 1, queue.pQueuePriorities = &priority;
        VkPhysicalDeviceFragmentShaderInterlockFeaturesEXT interlock{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADER_INTERLOCK_FEATURES_EXT};
        interlock.fragmentShaderPixelInterlock = VK_TRUE;
        const char *extension = VK_EXT_FRAGMENT_SHADER_INTERLOCK_EXTENSION_NAME;
        VkPhysicalDeviceFeatures2 supported{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
        VkPhysicalDeviceFeatures enabled{};
        coregs_hw_vkGetPhysicalDeviceFeatures2(physical, &supported);
        enabled.independentBlend = supported.features.independentBlend;
        enabled.dualSrcBlend = supported.features.dualSrcBlend;
        handles.profile = vulkan_loader::probe_device_profile(instance, physical);
        vulkan_loader::enable_profile_features(handles.profile, enabled);
        handles.pixelInterlock = ordered && vulkan_loader::pixel_interlock_supported(physical);
        VkDeviceCreateInfo create{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
        create.queueCreateInfoCount = 1, create.pQueueCreateInfos = &queue, create.pEnabledFeatures = &enabled;
        if (handles.pixelInterlock) create.pNext = &interlock, create.enabledExtensionCount = 1, create.ppEnabledExtensionNames = &extension;
        if (coregs_hw_vkCreateDevice(physical, &create, nullptr, &device) != VK_SUCCESS) return error = "vkCreateDevice", false;
        VkQueue handle = VK_NULL_HANDLE;
        coregs_hw_vkGetDeviceQueue(device, family, 0, &handle);
        handles.instance = instance, handles.physical = physical, handles.device = device, handles.queue = handle, handles.queueFamily = family;
        handles.independentBlend = enabled.independentBlend, handles.dualSourceBlend = enabled.dualSrcBlend;
        return vulkan_device::load_device_entry_points(instance, missing);
    }
};

// La referencia de CPU tras la misma interfaz que el núcleo que se mide.
class Reference final : public cpuref::ReplayTarget {
public:
    bool GifTransfer(std::uint32_t path, const std::vector<std::uint8_t> &b) override { return r_.GifTransfer(path, b); }
    bool WritePrivileged(std::uint32_t a, std::uint64_t v) override { return r_.WritePrivileged(a, v); }
    std::vector<std::uint8_t> ReadFifo(std::uint32_t q) override { return r_.ReadFifo(q); }
    cpuref::FrameImage EndFrame() override { return r_.EndFrame(); }
    void SetDisplayField(bool odd) override { r_.SetDisplayField(odd); }
    bool DisplayField() const override { return r_.DisplayField(); }
    void ResetGs(bool clear) override { r_.ResetGs(clear); }
    void ResetGif(std::uint32_t mask) override { r_.ResetGif(mask); }
    const std::uint8_t *memory() { return r_.Memory().Local().bytes().data(); }
    cpuref::CpuRenderer &renderer() { return r_; }

private:
    cpuref::CpuRenderer r_;
};

// La referencia con las reglas anteriores a F4 (interpolacion en doble precision, realimentacion en orden de pixel), para
// medir con --api cpu cuanto se aparta de ella la nueva. Las reglas son globales: solo valen dentro de cada llamada.
bool g_oldDouble = false, g_oldPixel = false;
struct OldRules {
    OldRules() { cpuref::g_doubleReference = g_oldDouble, cpuref::g_pixelOrderFeedback = g_oldPixel; }
    ~OldRules() { cpuref::g_doubleReference = cpuref::g_pixelOrderFeedback = false; }
};
class OldReference final : public cpuref::ReplayTarget {
public:
    bool GifTransfer(std::uint32_t path, const std::vector<std::uint8_t> &b) override { OldRules o; return r_.GifTransfer(path, b); }
    bool WritePrivileged(std::uint32_t a, std::uint64_t v) override { OldRules o; return r_.WritePrivileged(a, v); }
    std::vector<std::uint8_t> ReadFifo(std::uint32_t q) override { OldRules o; return r_.ReadFifo(q); }
    cpuref::FrameImage EndFrame() override { OldRules o; return r_.EndFrame(); }
    void SetDisplayField(bool odd) override { r_.SetDisplayField(odd); }
    bool DisplayField() const override { return r_.DisplayField(); }
    void ResetGs(bool clear) override { r_.ResetGs(clear); }
    void ResetGif(std::uint32_t mask) override { r_.ResetGif(mask); }
    const std::uint8_t *memory() { return r_.memory(); }

private:
    Reference r_;
};

// --solo-ultimo: la memoria de la GPU se lee (y vacia sus destinos) una sola vez, al final, como en el juego.
bool g_onlyLast = false;
std::uint64_t g_lastField = 0;

struct Result {
    std::string name;
    std::uint64_t frames = 0, frames_different = 0, words_last = 0, words_most = 0, covered_by_one = 0, fifo = 0, fifo_different = 0, bytes_off_by_one = 0, bytes_different = 0;
    std::int64_t first_frame = -1;
    std::uint32_t first_address = 0, first_reference = 0, first_measured = 0;
    std::uint64_t specialised = 0;  // lotes dibujados con shaders especializados
    std::uint64_t written = 0;  // palabras no nulas de la referencia: una traza vacía no prueba nada
};

// Pasa cada registro de la traza por los dos y compara en cada fin de campo: no guarda copias de memoria.
class Pair final : public cpuref::ReplayTarget {
public:
    Pair(Reference &reference, cpuref::ReplayTarget &measured, std::function<const std::uint8_t *()> memory, bool inject, Result &out)
        : a_(reference), b_(measured), memory_(std::move(memory)), inject_(inject), out_(out) {}
    bool GifTransfer(std::uint32_t path, const std::vector<std::uint8_t> &b) override { const bool x = a_.GifTransfer(path, b), y = b_.GifTransfer(path, b); return x && y; }
    bool WritePrivileged(std::uint32_t a, std::uint64_t v) override { const bool x = a_.WritePrivileged(a, v); b_.WritePrivileged(a, v); return x; }
    std::vector<std::uint8_t> ReadFifo(std::uint32_t q) override {
        auto x = a_.ReadFifo(q);
        ++out_.fifo, out_.fifo_different += x != b_.ReadFifo(q);
        return x;
    }
    void SetDisplayField(bool odd) override { a_.SetDisplayField(odd), b_.SetDisplayField(odd); }
    bool DisplayField() const override { return a_.DisplayField(); }
    void ResetGs(bool clear) override { a_.ResetGs(clear), b_.ResetGs(clear); }
    void ResetGif(std::uint32_t mask) override { a_.ResetGif(mask), b_.ResetGif(mask); }
    cpuref::FrameImage EndFrame() override {
        auto image = a_.EndFrame();
        b_.EndFrame();
        if (g_onlyLast && ++fields_ != g_lastField) return image;
        const std::uint8_t *m = memory_();
        measured_.assign(m, m + kMemory);
        if (inject_) measured_[1234 * 4] ^= 1;
        compare(a_.memory(), measured_.data());
        if (!g_dump.empty()) {  // las dos memorias del ultimo campo, para verlas
            std::ofstream(g_dump + ".ref", std::ios::binary).write(reinterpret_cast<const char *>(a_.memory()), kMemory);
            std::ofstream(g_dump + ".med", std::ios::binary).write(reinterpret_cast<const char *>(measured_.data()), kMemory);
        }
        return image;
    }

private:
    void compare(const std::uint8_t *r, const std::uint8_t *m) {
        std::uint64_t words = 0, written = 0;
        for (std::size_t at = 0; at < kMemory; at += 4) {
            std::uint32_t x, y;
            std::memcpy(&x, r + at, 4), std::memcpy(&y, m + at, 4);
            written += x != 0;
            if (x == y) continue;
            out_.covered_by_one += !x != !y;
            if (!words++ && out_.first_frame < 0) out_.first_frame = static_cast<std::int64_t>(out_.frames), out_.first_address = static_cast<std::uint32_t>(at), out_.first_reference = x, out_.first_measured = y;
            for (int b = 0; b < 4; ++b) {
                const int d = std::abs(static_cast<int>(r[at + b]) - static_cast<int>(m[at + b]));
                out_.bytes_different += d != 0, out_.bytes_off_by_one += d == 1;
            }
        }
        ++out_.frames, out_.frames_different += words != 0, out_.words_last = words, out_.words_most = std::max(out_.words_most, words), out_.written = written;
    }
    Reference &a_;
    cpuref::ReplayTarget &b_;
    std::function<const std::uint8_t *()> memory_;
    bool inject_;
    Result &out_;
    std::vector<std::uint8_t> measured_;
    std::uint64_t fields_ = 0;
};

std::string describe(const Batch &b) {
    const auto &c = b.state.ctx;
    // Solape dentro del lote: dos primitivas cuyos rectangulos comparten pixeles (cota superior; hasta 256 primitivas).
    int overlap = 0;
    std::vector<PixelRect> boxes;
    for (std::size_t i = 0; i < b.prims.size() && i < 256 && !overlap; ++i) {
        const PixelRect &r = b.prims[i].rect;
        for (const PixelRect &o : boxes) overlap |= r.x0 <= o.x1 && o.x0 <= r.x1 && r.y0 <= o.y1 && o.y0 <= r.y1;
        boxes.push_back(r);
    }
    // Grupos: en cuantos tramos hay que partir el lote para que, sin orden de pixel, ninguno repita pixel (por rectangulos, cota superior).
    int groups = b.prims.empty() ? 0 : 1;
    boxes.clear();
    for (const auto &p : b.prims) {
        const PixelRect &r = p.rect;
        bool meets = boxes.size() >= 256;
        for (const PixelRect &o : boxes) meets |= r.x0 <= o.x1 && o.x0 <= r.x1 && r.y0 <= o.y1 && o.y0 <= r.y1;
        if (meets) ++groups, boxes.clear();
        boxes.push_back(r);
    }
    char t[700];
    std::snprintf(t, sizeof t, "{\"clase\":%d,\"prims\":%zu,\"grupos\":%d,\"solape\":%d,\"prim\":%llu,\"tex0\":\"%llx\",\"tex1\":\"%llx\",\"clamp\":\"%llx\",\"alpha\":\"%llx\",\"test\":\"%llx\",\"frame\":\"%llx\",\"zbuf\":\"%llx\",\"mip1\":\"%llx\",\"rect\":[%d,%d,%d,%d],\"v\":[%d,%d,%d,%d]}", static_cast<int>(b.cls), b.prims.size(), groups, overlap,
                  (unsigned long long)b.state.effectivePrim, (unsigned long long)c.tex0, (unsigned long long)c.tex1, (unsigned long long)c.clamp, (unsigned long long)c.alpha, (unsigned long long)c.test,
                  (unsigned long long)c.frame, (unsigned long long)c.zbuf, (unsigned long long)c.miptbp1, b.drawRect.x0, b.drawRect.y0, b.drawRect.x1, b.drawRect.y1,
                  b.vertices[0].x4, b.vertices[0].y4, b.vertices.back().x4, b.vertices.back().y4);
return t;
}

// Censo M0: anota cada lote de la traza y las lecturas de la FIFO, sin comparar nada.
class Census final : public cpuref::ReplayTarget {
public:
    Census(Reference &a, std::FILE *out) : a_(a), out_(out) {
        a_.renderer().batchObserver = [this](const Batch &b) {
            int px = 0, py = 0;
            if (std::sscanf(g_pixel.c_str(), "%d,%d", &px, &py) != 2) return void(std::fprintf(out_, "{\"campo\":%llu,\"lote\":%s}\n", (unsigned long long)frames_, describe(b).c_str()));
            for (std::size_t i = 0; i < b.prims.size(); ++i) {
                const auto &p = b.prims[i];
                const Vertex *v = &b.vertices[p.first];
                if (p.count != 3 ? !(cpuref::SpriteCoversPixel(v[0].x4, v[1].x4, px) && cpuref::SpriteCoversPixel(v[0].y4, v[1].y4, py)) : !cpuref::TriangleCoversPixel(v[0], v[1], v[2], px, py)) continue;
                std::fprintf(out_, "{\"campo\":%llu,\"n\":%zu,\"lote\":%s,\"vertices\":[", (unsigned long long)frames_, i, describe(b).c_str());
                for (std::uint32_t k = 0; k < p.count; ++k)
                    std::fprintf(out_, "%s[%.4f,%.4f,%u,%.6g,%.6g,%.6g,%d,%d,%d,%d]", k ? "," : "", v[k].x4 / 16.0, v[k].y4 / 16.0, static_cast<unsigned>(v[k].z), static_cast<double>(v[k].s), static_cast<double>(v[k].t), static_cast<double>(v[k].q), int(v[k].r), int(v[k].g), int(v[k].b), int(v[k].a));
                std::fprintf(out_, "]}\n");
            }
        };
    }
    bool GifTransfer(std::uint32_t path, const std::vector<std::uint8_t> &b) override { return a_.GifTransfer(path, b); }
    bool WritePrivileged(std::uint32_t a, std::uint64_t v) override { return a_.WritePrivileged(a, v); }
    std::vector<std::uint8_t> ReadFifo(std::uint32_t q) override {
        std::fprintf(out_, "{\"campo\":%llu,\"lectura\":%u}\n", (unsigned long long)frames_, q);
        return a_.ReadFifo(q);
    }
    void SetDisplayField(bool odd) override { a_.SetDisplayField(odd); }
    bool DisplayField() const override { return a_.DisplayField(); }
    void ResetGs(bool clear) override { a_.ResetGs(clear); }
    void ResetGif(std::uint32_t mask) override { a_.ResetGif(mask); }
    cpuref::FrameImage EndFrame() override { a_.renderer().FlushPending(); ++frames_; return a_.EndFrame(); }

private:
    Reference &a_;
    std::FILE *out_;
    std::uint64_t frames_ = 0;
};

// Auditoria del rasterizado: la traza sola, sin referencia y sin leer la memoria, compuesta como en el juego. Una linea por campo con
// lo pedido a la API. No incluye presentar en la ventana. Los primeros campos crean destinos y texturas: se descartan al resumir.
class Audit final : public cpuref::ReplayTarget {
public:
    Audit(cpuref::ReplayTarget &b, writeback::Renderer &r, std::FILE *out) : b_(b), r_(r), out_(out) { take(); }
    bool GifTransfer(std::uint32_t path, const std::vector<std::uint8_t> &b) override { return b_.GifTransfer(path, b); }
    bool WritePrivileged(std::uint32_t a, std::uint64_t v) override { return b_.WritePrivileged(a, v); }
    std::vector<std::uint8_t> ReadFifo(std::uint32_t q) override { return b_.ReadFifo(q); }
    void SetDisplayField(bool odd) override { b_.SetDisplayField(odd); }
    bool DisplayField() const override { return b_.DisplayField(); }
    void ResetGs(bool clear) override { b_.ResetGs(clear); }
    void ResetGif(std::uint32_t mask) override { b_.ResetGif(mask); }
    cpuref::FrameImage EndFrame() override {
        r_.Flush();
        writeback::GpuFrame frame;
        r_.ComposeFrameGpu(frame);
        const auto before = last_;
        const auto start = at_;
        take();
        std::fprintf(out_, "{\"campo\":%llu,\"ms\":%.3f", (unsigned long long)frames_++, std::chrono::duration<double, std::milli>(at_ - start).count());
        for (std::size_t i = 0; i < kNames.size(); ++i) std::fprintf(out_, ",\"%s\":%llu", kNames[i], (unsigned long long)(last_[i] - before[i]));
        std::fprintf(out_, "}\n");
        at_ = std::chrono::steady_clock::now();
        return {};
    }

private:
    static constexpr std::size_t kCalls = static_cast<std::size_t>(core2::ApiCall::count);
    static constexpr std::array<const char *, 14> kOwn = {"lotes", "lecturas", "pixeles_leidos", "vaciados_de_cola", "gpu_ns", "gpu_dibujo_ns", "espera_ns", "rellenos_compute",
                                                           "copias_de_si_mismo", "especializados", "destinos_nuevos", "descodificaciones", "descodificaciones_sobre_destino", "por_adjuntos"};
    static inline const auto kNames = [] {
        std::array<const char *, kCalls + kOwn.size()> n{};
        for (std::size_t i = 0; i < kCalls; ++i) n[i] = core2::kApiCallNames[i];
        for (std::size_t i = 0; i < kOwn.size(); ++i) n[kCalls + i] = kOwn[i];
        return n;
    }();
    void take() {
        const core2::Core2Counters &c = *r_.Core2Stats();
        for (std::size_t i = 0; i < kCalls; ++i) last_[i] = core2::g_apiCalls[i];
        const std::uint64_t own[] = {c.batches, c.readbacks, c.readbackPixels, c.drains, c.gpuNs, c.gpuDrawPassNs, c.gpuWaitNs, c.computeFills, c.selfCopies, c.specialisedBatches, c.targetsCreated, c.decodesFirst + c.decodesStale + c.decodesKeyClash + c.decodesOverTargets, c.decodesOverTargets, c.ropBatches};
        static_assert(std::size(own) == kOwn.size());
        std::copy(std::begin(own), std::end(own), last_.begin() + kCalls);
        at_ = std::chrono::steady_clock::now();
    }
    cpuref::ReplayTarget &b_;
    writeback::Renderer &r_;
    std::FILE *out_;
    std::array<std::uint64_t, kCalls + 14> last_{};
    std::chrono::steady_clock::time_point at_ = std::chrono::steady_clock::now();
    std::uint64_t frames_ = 0;
};

// Diagnostico: tras cada paquete con dibujo compara las dos memorias, anota el estado GS de sus lotes y devuelve a la
// medida la memoria de la referencia. Asi cada divergencia se atribuye al lote que la crea y no a lo que arrastra.
class Locator final : public cpuref::ReplayTarget {
public:
    Locator(Reference &a, cpuref::ReplayTarget &b, writeback::Renderer &r, std::uint64_t field, std::FILE *out) : a_(a), b_(b), r_(r), field_(field), out_(out) {
        a_.renderer().batchObserver = [this](const Batch &batch) { note(batch); };
    }
    bool GifTransfer(std::uint32_t path, const std::vector<std::uint8_t> &b) override {
        const bool x = a_.GifTransfer(path, b), y = b_.GifTransfer(path, b);
        if (frames_ == field_ || frames_ + 1 == field_) check();
        return x && y;
    }
    bool WritePrivileged(std::uint32_t a, std::uint64_t v) override { const bool x = a_.WritePrivileged(a, v); b_.WritePrivileged(a, v); return x; }
    std::vector<std::uint8_t> ReadFifo(std::uint32_t q) override { b_.ReadFifo(q); return a_.ReadFifo(q); }
    void SetDisplayField(bool odd) override { a_.SetDisplayField(odd), b_.SetDisplayField(odd); }
    bool DisplayField() const override { return a_.DisplayField(); }
    void ResetGs(bool clear) override { a_.ResetGs(clear), b_.ResetGs(clear); }
    void ResetGif(std::uint32_t mask) override { a_.ResetGif(mask), b_.ResetGif(mask); }
    cpuref::FrameImage EndFrame() override { auto i = a_.EndFrame(); b_.EndFrame(); ++frames_; notes_.clear(), drawn_.clear(); return i; }

private:
    void note(const Batch &b) {
        const auto &c = b.state.ctx;
        notes_.push_back(describe(b));
        const std::uint32_t psm = (c.frame >> 24) & 63;
        drawn_.push_back({static_cast<std::uint32_t>(c.frame & 511), static_cast<std::uint32_t>(c.zbuf & 511), static_cast<std::uint32_t>((c.frame >> 16) & 63), (psm & 2) ? 64u : 32u, !((c.zbuf >> 32) & 1), b.drawRect});
    }
    void check() {
        if (!a_.renderer().FlushPending() || notes_.empty()) return;  // con una subida a medias, en el paquete siguiente
        const std::uint8_t *m = r_.Slm(), *r = a_.memory();
        std::uint64_t words = 0, one = 0, few = 0, more = 0, depth = 0, outside = 0;
        std::uint32_t low = ~0u, high = 0, x = 0, y = 0;
        const auto page = [](std::uint32_t at, std::uint32_t base, std::uint32_t width, const PixelRect &rect, std::uint32_t rows) {
            const std::uint32_t p = at / 8192, n = p - base;
            return p >= base && width && n / width >= static_cast<std::uint32_t>(rect.y0) / rows && n / width <= static_cast<std::uint32_t>(rect.y1) / rows;
        };
        for (std::uint32_t at = 0; at < kMemory; at += 4) {
            if (!std::memcmp(r + at, m + at, 4)) continue;
            bool frame = false, z = false;
            for (const Area &d : drawn_) frame |= page(at, d.frame, d.width, d.rect, d.rows), z |= d.writes_z && page(at, d.z, d.width, d.rect, d.rows);
            if (!frame && !z) { ++outside; continue; }
            int d = 0;
            for (int b = 0; b < 4; ++b) d = std::max(d, std::abs(int(r[at + b]) - int(m[at + b])));
            if (z && !frame) { ++depth; continue; }
            if (!words++) std::memcpy(&x, r + at, 4), std::memcpy(&y, m + at, 4);
            ++(d <= 1 ? one : d <= 8 ? few : more), low = std::min(low, at), high = at;
        }
        std::fprintf(out_, "{\"campo\":%llu,\"palabras\":%llu,\"uno\":%llu,\"hasta8\":%llu,\"mas\":%llu,\"z\":%llu,\"fuera\":%llu,\"desde\":%u,\"hasta\":%u,\"ref\":\"%08x\",\"med\":\"%08x\",\"lotes\":[", (unsigned long long)frames_, (unsigned long long)words, (unsigned long long)one,
                     (unsigned long long)few, (unsigned long long)more, (unsigned long long)depth, (unsigned long long)outside, low, high, x, y);
        for (std::size_t i = 0; i < notes_.size(); ++i) std::fprintf(out_, "%s%s", i ? "," : "", notes_[i].c_str());
        std::fprintf(out_, "]}\n");
        notes_.clear();
        drawn_.clear();
        if ((words || depth) && !std::getenv("M1B_SIN_CORREGIR")) r_.SetMemory(r);  // corregir obliga a rehacer texturas; sin corregir se ve la primera
    }
    Reference &a_;
    cpuref::ReplayTarget &b_;
    writeback::Renderer &r_;
    std::uint64_t field_, frames_ = 0;
    std::FILE *out_;
    std::vector<std::string> notes_;
    struct Area { std::uint32_t frame, z, width, rows; bool writes_z; PixelRect rect; };
    std::vector<Area> drawn_;
};

// ---- Casos sintéticos: sin datos de ningún juego, siempre iguales ------------------------------------------------
struct Stream {
    std::vector<std::uint64_t> q;
    void ad(std::uint32_t reg, std::uint64_t value) { q.push_back(1 | 0x8000u | (1ull << 60)), q.push_back(0xE), q.push_back(value), q.push_back(reg); }
    std::vector<std::uint8_t> bytes() const {
        std::vector<std::uint8_t> b(q.size() * 8);
        std::memcpy(b.data(), q.data(), b.size());
        return b;
    }
};
enum Kind { flat, gouraud, uv_sprite, stq, blend, depth, kinds };
const char *const kNames[] = {"triangulos_planos", "gouraud", "sprites_uv", "triangulos_stq", "mezcla_alfa", "z_interpolada"};  // solo el último varía Z dentro de un triángulo

cpuref::CaptureWriter synthetic(Kind kind) {
    std::mt19937 rng(20261226u + kind);
    const auto r = [&](std::uint32_t n) { return static_cast<std::uint32_t>(rng() % n); };
    Stream s;
    // Textura CT32 de 64 x 64 en la página 64 y destino CT32 de 256 x 256 en la 0. Z en la 128, siempre pasa.
    s.ad(0x50, (std::uint64_t{64 * 32} << 32) | (1ull << 48)), s.ad(0x51, 0), s.ad(0x52, 64 | (64ull << 32)), s.ad(0x53, 0);
    s.q.push_back(1024 | 0x8000u | (2ull << 58)), s.q.push_back(0);
    for (int i = 0; i < 2048; ++i) s.q.push_back((std::uint64_t{rng()} << 32) | rng());
    s.ad(0x4C, 4ull << 16), s.ad(0x4E, 128), s.ad(0x40, (255ull << 16) | (255ull << 48)), s.ad(0x18, 0);
    s.ad(0x47, (1ull << 16) | (1ull << 17)), s.ad(0x1A, 1), s.ad(0x46, 1), s.ad(0x3F, 0);
    s.ad(0x06, (64u * 32) | (1ull << 14) | (6ull << 26) | (6ull << 30) | (1ull << 34));  // TEX0: MODULATE con alfa
    s.ad(0x14, (1ull << 5) | (1ull << 6));                                             // bilineal
    s.ad(0x42, 0x44);                                                                    // (Cs - Cd) * As + Cd
    const bool sprite = kind == uv_sprite, texture = kind == uv_sprite || kind == stq;
    const std::uint64_t prim = (sprite ? 6u : 3u) | (kind != flat && kind != depth && !sprite ? 1u << 3 : 0u) | (texture ? 1u << 4 : 0u) | (kind == blend ? 1u << 6 : 0u) | (sprite ? 1u << 8 : 0u);
    for (int n = 0; n < 400; ++n) {
        s.ad(0x00, prim);
        const std::uint32_t x = r(200 * 16), y = r(200 * 16), z = r(1u << 24);
        for (int v = 0; v < (sprite ? 2 : 3); ++v) {
            const float q = 0.25f + static_cast<float>(r(1024)) / 512.0f, a = q * static_cast<float>(r(1024)) / 1024.0f, b = q * static_cast<float>(r(1024)) / 1024.0f;
            s.ad(0x01, rng() | (std::uint64_t{std::bit_cast<std::uint32_t>(q)} << 32));
            if (sprite) s.ad(0x03, r(1024) | (r(1024) << 16));
            else s.ad(0x02, std::bit_cast<std::uint32_t>(a) | (std::uint64_t{std::bit_cast<std::uint32_t>(b)} << 32));
            const std::uint32_t px = sprite && v ? x + 1 + r(56 * 16) : x + r(56 * 16) * !sprite, py = sprite && v ? y + 1 + r(56 * 16) : y + r(56 * 16) * !sprite;
            s.ad(0x05, px | (std::uint64_t{py} << 16) | (std::uint64_t{kind == depth ? r(1u << 24) : z} << 32));
        }
    }
    cpuref::CaptureWriter w;
    w.Privileged(0x12000000u, 1u | (1u << 5) | (0xFFu << 8));
    w.Privileged(0x12000070u, 4ull << 9);
    w.Privileged(0x12000080u, (255ull << 32) | (255ull << 44));
    w.Gif(3, s.bytes());
    w.FrameEnd(1);
    return w;
}

int usage() {
    std::fprintf(stderr, "alchemy_m1b [--api cpu|vulkan|d3d12|d3d11] [--sin-orden] [--sin-especializar] [--solo-ultimo] [--referencia-doble] [--realimentacion-pixel] [--adaptador NOMBRE] [--traza F.gs]... [--json F]\n"
                         "            [--inyectar] [--exigir-iguales] [--lotes CAMPO:F.jsonl] [--volcar F] [--censo F.jsonl [--pixel X,Y]] [--auditoria F.jsonl]\nSin --traza usa los casos sinteticos. --api cpu compara la referencia consigo misma.\n");
    return 2;
}
}

int main(int argc, char **argv) {
    std::string api = "vulkan", adapter, json, batches, census, audit;
    bool ordered = true, specialise = true, inject = false, strict = false;
    std::vector<std::string> traces;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--sin-orden") ordered = false;
        else if (a == "--referencia-doble") g_oldDouble = true;
        else if (a == "--realimentacion-pixel") g_oldPixel = true;
        else if (a == "--solo-ultimo") g_onlyLast = true;
        else if (a == "--sin-especializar") specialise = false;  // solo el shader general, el que cubre mientras compila el resto
        else if (a == "--inyectar") inject = true;
        else if (a == "--exigir-iguales") strict = true;
        else if (i + 1 >= argc) return usage();
        else if (a == "--api") api = argv[++i];
        else if (a == "--adaptador") adapter = argv[++i];
        else if (a == "--traza") traces.push_back(argv[++i]);
        else if (a == "--json") json = argv[++i];
        else if (a == "--volcar") g_dump = argv[++i];
        else if (a == "--pixel") g_pixel = argv[++i];
        else if (a == "--lotes") batches = argv[++i];
        else if (a == "--censo") census = argv[++i];
        else if (a == "--auditoria") audit = argv[++i];
        else return usage();
    }
    if (api != "cpu" && api != "vulkan" && api != "d3d12" && api != "d3d11") return usage();
    _putenv_s("COREGS_HW_CORE", "2");
    _putenv_s("COREGS_CORE2_SPECIALIZE", specialise ? "sync" : "0");
    if (!std::getenv("COREGS_CORE2_WHOLE_BLOCK_WRITES")) _putenv_s("COREGS_CORE2_WHOLE_BLOCK_WRITES", "1");  // como el producto (src/gfx/gs_host.cpp)  // los mismos shaders en todas las ejecuciones
    if (!ordered) _putenv_s("COREGS_HW_INTERLOCK", "0");
    // Sin DXC, D3D12 mide solo el shader general y no los especializados que usará el juego.
    if (const char *sdk = std::getenv("VULKAN_SDK"); sdk && !std::getenv("COREGS_HW_DXC")) _putenv_s("COREGS_HW_DXC", (std::string(sdk) + "/Bin/dxcompiler.dll").c_str());
    if (!adapter.empty()) _putenv_s("COREGS_HW_ADAPTER", adapter.c_str());

    std::string error, device = "referencia de CPU";
    bool used_order = false;
    static Vulkan vk;  // viven hasta el final del proceso
#ifdef IRONGS_DX12
    static dx12::Device d12;
#endif
#ifdef IRONGS_DX11
    static dx11::Device d11;
#endif
    bool ready = api == "cpu";
    if (api == "vulkan") ready = vk.create(adapter, ordered, error), device = vk.name, used_order = vk.handles.pixelInterlock;
#ifdef IRONGS_DX12
    if (api == "d3d12") ready = d12.Create(error), device = ready ? adapter_name(d12.Get().adapter) : "", used_order = ready && ordered && d12.Get().caps.rov;
#endif
#ifdef IRONGS_DX11
    if (api == "d3d11") ready = d11.Create(error), device = ready ? adapter_name(d11.Get().adapter) : "", used_order = ready && ordered && d11.Get().caps.rov;
#endif
    if (!ready) return std::fprintf(stderr, "m1b: %s no disponible: %s\n", api.c_str(), error.c_str()), 2;

    std::vector<Result> results;
    const auto measure = [&](const std::string &name, const std::vector<std::uint8_t> &stream, bool v2) {
        Result out;
        out.name = name;
        Reference reference;
        OldReference twin;
        std::unique_ptr<writeback::Renderer> renderer;
        std::unique_ptr<writeback::WritebackReplayTarget> target;
        std::function<const std::uint8_t *()> memory = [&] { return twin.memory(); };
        if (api != "cpu") {
            renderer = std::make_unique<writeback::Renderer>();
            renderer->SetScale(1, 1.0f);
            bool ok = false;
            if (api == "vulkan") ok = renderer->Init(vk.handles, error);
#ifdef IRONGS_DX12
            if (api == "d3d12") ok = renderer->Init(d12.Get(), error);
#endif
#ifdef IRONGS_DX11
            if (api == "d3d11") ok = renderer->Init(d11.Get(), error);
#endif
            if (!ok || !renderer->Core2()) return std::fprintf(stderr, "m1b: core 2 no arranca: %s\n", error.c_str()), false;
            target = std::make_unique<writeback::WritebackReplayTarget>(*renderer);
            memory = [&] { return renderer->Slm(); };
        }
        Pair pair(reference, target ? static_cast<cpuref::ReplayTarget &>(*target) : static_cast<cpuref::ReplayTarget &>(twin), memory, inject, out);
        cpuref::ReplaySummary summary;
        if (g_onlyLast && v2) {  // cuantos campos tiene la traza
            struct Count final : cpuref::ReplayTarget {
                bool GifTransfer(std::uint32_t, const std::vector<std::uint8_t> &) override { return true; }
                bool WritePrivileged(std::uint32_t, std::uint64_t) override { return true; }
                std::vector<std::uint8_t> ReadFifo(std::uint32_t q) override { return std::vector<std::uint8_t>(q * 16u); }
                cpuref::FrameImage EndFrame() override { ++fields; return {}; }
                void SetDisplayField(bool) override {}
                bool DisplayField() const override { return false; }
                void ResetGs(bool) override {}
                void ResetGif(std::uint32_t) override {}
                std::uint64_t fields = 0;
            } count;
            cpuref::ReplayCaptureV2(stream, count, summary, [](std::uint64_t, const cpuref::FrameImage &) {}, error);
            g_lastField = count.fields, summary = {}, error.clear();
        }
        if (!census.empty() && v2) {
            std::FILE *f = std::fopen(census.c_str(), "wb");
            if (!f) return false;
            Census counter(reference, f);
            const bool ok = cpuref::ReplayCaptureV2(stream, counter, summary, [](std::uint64_t, const cpuref::FrameImage &) {}, error);
            std::fclose(f);
            return ok;
        }
        if (!audit.empty() && renderer && v2) {
            std::FILE *f = std::fopen(audit.c_str(), "wb");
            if (!f) return false;
            Audit counter(*target, *renderer, f);
            const bool ok = cpuref::ReplayCaptureV2(stream, counter, summary, [](std::uint64_t, const cpuref::FrameImage &) {}, error);
            std::fclose(f);
            return ok && !renderer->Failed();
        }
        if (!batches.empty() && renderer) {
            const auto colon = batches.find(':');
            std::FILE *f = std::fopen(batches.c_str() + colon + 1, "ab");
            if (!f) return false;
            const std::uint64_t field = std::stoull(batches.substr(0, colon));
            Locator locator(reference, *target, *renderer, field, f);
            const bool ok = cpuref::ReplayCaptureV2(stream, locator, summary, [](std::uint64_t, const cpuref::FrameImage &) {}, error);
            std::fclose(f);
            if (!ok) std::fprintf(stderr, "m1b: %s\n", error.c_str());
            return ok;
        }
        const auto nothing = [](std::uint64_t, const cpuref::FrameImage &) {};
        const bool ok = v2 ? cpuref::ReplayCaptureV2(stream, pair, summary, nothing, error) : cpuref::ReplayCapture(stream, pair, summary, nothing, error);
        if (!ok || (renderer && renderer->Failed())) return std::fprintf(stderr, "m1b: %s: %s %s\n", name.c_str(), error.c_str(), renderer ? renderer->LastError().c_str() : ""), false;
        if (renderer)
            if (const auto *stats = renderer->Core2Stats()) out.specialised = stats->specialisedBatches;
        if (!out.frames || !out.written) return std::fprintf(stderr, "m1b: %s no dibuja nada\n", name.c_str()), false;
        std::printf("%-20s campos %llu (distintos %llu)  palabras distintas: ultimo %llu, maximo %llu de %zu  (escritas solo por uno: %llu)  bytes a +-1: %llu de %llu  FIFO %llu/%llu", name.c_str(),
                    static_cast<unsigned long long>(out.frames), static_cast<unsigned long long>(out.frames_different), static_cast<unsigned long long>(out.words_last),
                    static_cast<unsigned long long>(out.words_most), kMemory / 4, static_cast<unsigned long long>(out.covered_by_one), static_cast<unsigned long long>(out.bytes_off_by_one), static_cast<unsigned long long>(out.bytes_different),
                    static_cast<unsigned long long>(out.fifo_different), static_cast<unsigned long long>(out.fifo));
        std::printf("  lotes especializados %llu", static_cast<unsigned long long>(out.specialised));
        if (out.first_frame >= 0) std::printf("  primera: campo %lld byte 0x%06X ref %08X med %08X", static_cast<long long>(out.first_frame), out.first_address, out.first_reference, out.first_measured);
        std::printf("\n");
        results.push_back(out);
        return true;
    };
    std::printf("api=%s dispositivo=\"%s\" orden_por_pixel=%d cuarentena_uv=%d escala=1\n", api.c_str(), device.c_str(), used_order, ALCHEMY_UV_CUARENTENA);
    if (traces.empty())
        for (int k = 0; k < kinds; ++k)
            if (!measure(kNames[k], synthetic(static_cast<Kind>(k)).Bytes(), false)) return 2;
    for (const std::string &path : traces) {
        std::ifstream f(path, std::ios::binary);
        const std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(f), {}};
        if (bytes.size() < 64 || std::memcmp(bytes.data(), "GSSTREAM", 8)) return std::fprintf(stderr, "m1b: %s no es una traza GSSTREAM v2\n", path.c_str()), 2;
        if (!measure(path.substr(path.find_last_of("/\\") + 1), bytes, true)) return 2;
    }
    if (!json.empty()) {
        std::ofstream f(json, std::ios::binary);
        f << "{\"api\":\"" << api << "\",\"dispositivo\":\"" << device << "\",\"orden_por_pixel\":" << used_order << ",\"cuarentena_uv\":" << ALCHEMY_UV_CUARENTENA << ",\"inyectado\":" << inject << ",\"casos\":[";
        for (std::size_t i = 0; i < results.size(); ++i) {
            const Result &r = results[i];
            f << (i ? "," : "") << "\n {\"caso\":\"" << r.name << "\",\"campos\":" << r.frames << ",\"campos_distintos\":" << r.frames_different << ",\"palabras_ultimo\":" << r.words_last
              << ",\"palabras_maximo\":" << r.words_most << ",\"bytes_distintos\":" << r.bytes_different << ",\"bytes_a_uno\":" << r.bytes_off_by_one << ",\"lotes_especializados\":" << r.specialised << ",\"escritas_solo_por_uno\":" << r.covered_by_one << ",\"lecturas\":" << r.fifo
              << ",\"lecturas_distintas\":" << r.fifo_different << "}";
        }
        f << "\n]}\n";
        if (!f) return std::fprintf(stderr, "m1b: no se puede escribir %s\n", json.c_str()), 2;
    }
    bool equal = true;
    for (const Result &r : results) equal &= !r.frames_different && !r.fifo_different;
    return strict && !equal ? 1 : 0;
}
