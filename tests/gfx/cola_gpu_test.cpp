// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// La cola de ordenes de GPU (core2_gpu_queue.hpp) contra un dispositivo de mentira que apunta todo lo que recibe. Una secuencia al
// azar se da a un dispositivo directo y a otro a traves de la cola: los dos diarios deben ser iguales, orden y datos. El que llama
// machaca sus datos en cuanto vuelve cada llamada: si la cola guardara un puntero, el diario cambiaria.
//   cola_gpu_test [--inyectar | --avisos SEMILLA SEGUNDOS]     --inyectar altera una orden: la prueba tiene que notarlo
#include "core2/core2_gpu_queue.hpp"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <thread>

using namespace coregs;
using namespace coregs::core2;

namespace {

struct Fake final : GsDevice {
    std::uint64_t log = 14695981039346656037ull, calls = 0, fail_at = ~0ull;
    std::vector<ImageId> free_ids;
    ImageId next = 0;
    const std::uint8_t *window = nullptr;
    std::uint32_t window_first = 0, window_pages = 0;
    bool altered = false, direct = false;  // direct: el fallo ocurrio en una llamada que espera, no en una diferida
    const std::thread::id owner = std::this_thread::get_id();
    std::vector<std::uint8_t> glm = std::vector<std::uint8_t>(4u << 20);
    Core2GpuStats stats;

    void bytes(const void *p, std::size_t n) {
        for (std::size_t i = 0; i < n; ++i) log = (log ^ static_cast<const std::uint8_t *>(p)[i]) * 1099511628211ull;
    }
    template <typename... T> void note(const T &...v) { (bytes(&v, sizeof v), ...); }
    bool op(std::string &error) {
        if (++calls != fail_at) return true;
        error = "fallo pedido", direct = std::this_thread::get_id() == owner;
        return false;
    }
    bool Ready() const override { return true; }
    bool PrepareShaders(const ShaderProgress &, std::string &e) override { return op(e); }
    bool ReadyShaders(const ShaderProgress &, const std::atomic<bool> &, std::string &e) override { return op(e); }
    ShaderGuardState ShaderGuard() const override { return {}; }
    bool Integrated() const override { return false; }
    std::uint64_t LocalBudget() const override { return 0; }
    bool EffectPassSkipped() const override { return false; }
    RasterScale Scale() const override { return {}; }
    std::uint32_t MaxNativeSide() const override { return 2048; }
    ImageId CreateImage(std::uint32_t w, std::uint32_t h, bool s, std::string &e) override {
        ImageId id = next;
        if (free_ids.empty()) ++next; else id = free_ids.front(), free_ids.erase(free_ids.begin());  // otro orden que el de la cola
        note('c', id, w, h, s);
        return op(e) ? id : kNoImage;
    }
    bool GrowImage(ImageId id, std::uint32_t w, std::uint32_t h, std::string &e) override { note('g', id, w, h); return op(e); }
    void DestroyImage(ImageId id) override { note('d', id), free_ids.push_back(id); }
    void ImageSize(ImageId id, std::uint32_t &w, std::uint32_t &h) const override { w = static_cast<std::uint32_t>(id), h = 1; }
    bool CopyShifted(ImageId a, ImageId b, std::int32_t x, std::int32_t y, std::string &e) override { note('s', a, b, x, y); return op(e); }
    bool CopyImage(ImageId a, ImageId b, std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1, std::string &e) override { note('i', a, b, x0, y0, x1, y1); return op(e); }
    bool AllocateAtlas(std::uint32_t, std::uint32_t, std::uint32_t &, std::uint32_t &) override { return false; }
    void ResetAtlas() override {}
    bool UploadAtlas(std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t, const std::uint32_t *, std::string &e) override { return op(e); }
    bool UploadImage(ImageId id, std::uint32_t w, std::uint32_t h, const std::uint32_t *t, std::string &e) override { note('u', id, w, h), bytes(t, std::size_t{w} * h * 4); return op(e); }
    bool Draw(const DrawBatch &b, std::string &e) override {
        note('D', b.frame, b.depth, b.texture, b.memoryTexture, b.palettes, b.zMax, b.state.fields);
        if (b.vertices) for (const auto &v : *b.vertices) note(v.s, v.x, v.z);
        if (b.draws) for (const auto &v : *b.draws) note(v.first, v.count, v.x0);
        if (b.setups) bytes(b.setups->data(), b.setups->size() * sizeof(exact::Setup));
        if (b.segmentPaletteRows) bytes(b.segmentPaletteRows->data(), b.segmentPaletteRows->size() * 4);
        return op(e);
    }
    bool UploadGlm(const std::uint8_t *m, const std::vector<std::pair<std::uint32_t, std::uint32_t>> &r, std::string &e) override {
        for (const auto &[at, n] : r) if (n) note('m', at, n), bytes(m + at, n);
        return op(e);
    }
    bool DecodeTexture(ImageId id, std::uint32_t bp, std::uint32_t bw, std::uint32_t psm, std::uint32_t w, std::uint32_t h, const std::uint32_t *p, std::string &e, std::uint32_t ox, std::uint32_t oy) override {
        note('t', id, bp, bw, psm, w, h, ox, oy);
        if (p) bytes(p, 1024);
        for (std::uint32_t i = 0; window && i < window_pages; ++i) bytes(window + (window_first + i) % 512 * 8192, 8192);
        window = nullptr;
        return op(e);
    }
    void SetDecodeWindow(const std::uint8_t *m, std::uint32_t f, std::uint32_t n) override { window = m, window_first = f, window_pages = n; }
    bool ProfileStart(std::string &e) override { return op(e); }
    bool ProfileReport(std::string &e) override { return op(e); }
    bool DecodeTextureGpuClut(ImageId id, std::uint32_t bp, std::uint32_t bw, std::uint32_t psm, std::uint32_t w, std::uint32_t h, const GpuPalette &p, std::string &e, std::uint32_t ox, std::uint32_t oy) override {
        note('T', id, bp, bw, psm, w, h, p.cpsm, p.csa, p.texa, ox, oy);
        return op(e);
    }
    bool ClutFromTarget(ImageId id, const ClutTargetLoad &l, std::string &e) override { note('l', id, l.cbp, l.csa, l.tbp, l.heldX1, l.fullWord); return op(e); }
    bool PaletteRowFromGpuClut(ImageId id, std::uint32_t row, std::uint32_t psm, const GpuPalette &p, std::string &e) override { note('r', id, row, psm, p.csa); return op(e); }
    bool WriteClut(std::uint32_t f, std::uint32_t n, const std::uint16_t *h, std::string &e) override { note('w', f, n), bytes(h + f, n * 2); return op(e); }
    bool ReadClut(std::uint16_t h[512], std::string &e) override { h[0] = static_cast<std::uint16_t>(log); note('R'); return op(e); }
    bool MaterializeTarget(ImageId id, std::uint32_t psm, std::uint32_t bp, std::uint32_t bw, std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1, bool f, std::string &e) override { note('M', id, psm, bp, bw, x0, y0, x1, y1, f); return op(e); }
    bool Patch(ImageId id, std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1, const std::vector<std::uint32_t> &w, std::uint32_t m, std::string &e) override { note('p', id, x0, y0, x1, y1, m), bytes(w.data(), w.size() * 4); return op(e); }
    bool PatchFromGlm(ImageId id, std::uint32_t bp, std::uint32_t bw, std::uint32_t psm, std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1, std::uint32_t m, std::string &e) override { note('P', id, bp, bw, psm, x0, y0, x1, y1, m); return op(e); }
    bool Reduce(ImageId id, std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1, std::vector<std::uint32_t> &w, std::string &e) override { note('e', id, x0, y0, x1, y1); w.assign(1, static_cast<std::uint32_t>(log)); return op(e); }
    bool ReduceMany(const std::vector<ReduceRequest> &q, std::vector<std::vector<std::uint32_t>> &w, std::string &e) override { for (const auto &r : q) note('E', r.id, r.x0, r.y1); w.assign(1, {static_cast<std::uint32_t>(log)}); return op(e); }
    bool ReduceLater(ImageId id, std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1, std::uint32_t &t, std::string &e) override { note('L', id, x0, y0, x1, y1), t = static_cast<std::uint32_t>(calls); return op(e); }
    bool StoreLater(std::uint32_t s, ImageId id, std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1, std::string &e) override { note('S', s, id, x0, y0, x1, y1); return op(e); }
    bool TakeStore(std::uint32_t s, std::vector<std::uint32_t> &w, std::string &e) override { note('k', s), w.assign(1, static_cast<std::uint32_t>(log)); return op(e); }
    bool TakeReduced(std::uint32_t t, std::vector<std::uint32_t> &w, std::string &e) override { note('K', t), w.assign(1, static_cast<std::uint32_t>(log)); return op(e); }
    bool Tone(ImageId id, std::uint32_t w, std::uint32_t h, const std::uint32_t p[256], std::string &e) override { note('o', id, w, h), bytes(p, 1024); return op(e); }
    bool Compose(const std::uint32_t w[28], ImageId a, ImageId b, std::uint32_t x, std::uint32_t y, std::string &e) override { note('C', a, b, x, y), bytes(w, 112); return op(e); }
    std::uint64_t DisplayImage() const override { return log; }
    bool Deinterlace(const gpu::GpuDrawer::DeinterlaceStep &, std::string &e) override { return op(e); }
    bool Fxaa(std::uint32_t, std::uint32_t, std::string &e) override { return op(e); }
    bool PresentScale(bool, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t, float, std::uint32_t, std::string &e) override { return op(e); }
    bool OverlaySprites(ImageId id, std::uint32_t across, std::string &e) override { note('O', id, across); return op(e); }
    std::uint64_t PresentImage() const override { return log; }
    std::uint64_t FxaaImage() const override { return log; }
    bool ReadDisplay(std::uint32_t, std::uint32_t, std::vector<std::uint32_t> &, std::string &e, bool, bool) override { return op(e); }
    bool ReadImage(ImageId id, std::uint32_t w, std::uint32_t h, std::vector<std::uint32_t> &out, std::string &e) override { note('a', id, w, h), out.assign(1, static_cast<std::uint32_t>(log)); return op(e); }
    bool Submit(bool wait, std::string &e) override { note('.', wait || altered); return op(e); }
    std::uint32_t SubmitEvery() const override { return 64; }
    std::uint32_t SubmitAfterWait() const override { return 0; }
    const Core2GpuStats &Stats() const override { return stats; }
    std::string BarrierReport() const override { return {}; }
};

// Da al dispositivo `steps` llamadas decididas por la semilla. Devuelve un resumen de lo que ha contestado; para en el primer fallo.
std::uint64_t drive(GsDevice &d, std::uint32_t seed, int steps, std::string &error) {
    std::mt19937 rng(seed);
    const auto r = [&](std::uint32_t n) { return static_cast<std::uint32_t>(rng() % n); };
    std::uint64_t seen = 0;
    std::vector<ImageId> images;
    std::vector<std::uint8_t> memory(4u << 20);
    std::vector<std::uint32_t> words, out;
    for (std::size_t i = 0; i < memory.size(); i += 64) memory[i] = static_cast<std::uint8_t>(rng());
    const auto image = [&] { return images[r(static_cast<std::uint32_t>(images.size()))]; };
    const auto fill = [&](std::size_t n) { words.resize(n); for (auto &w : words) w = rng(); };
    for (int i = 0; i < 4; ++i) images.push_back(d.CreateImage(64, 64, false, error));
    for (int i = 0; i < steps && error.empty(); ++i) {
        bool ok = true;
        switch (r(24)) {
            case 0: images.push_back(d.CreateImage(r(512) + 1, 8, r(2), error)); ok = images.back() != kNoImage; break;
            case 1: if (images.size() > 4) { const auto at = r(static_cast<std::uint32_t>(images.size())); d.DestroyImage(images[at]); images.erase(images.begin() + at); } break;
            case 2: ok = d.GrowImage(image(), r(999), r(999), error); break;
            case 3: ok = d.CopyImage(image(), image(), 1, 2, static_cast<std::int32_t>(r(99)), -3, error); break;
            case 4: fill(16 * 16); ok = d.UploadImage(image(), 16, 16, words.data(), error); break;
            case 5: ok = d.UploadGlm(memory.data(), {{r(16000) * 256, r(9) * 256}, {r(4000) * 256 + 4, 37}}, error); break;
            case 6: d.SetDecodeWindow(memory.data(), 505 + r(7), r(20)); fill(256); ok = d.DecodeTexture(image(), r(99), 1, 2, 8, 8, r(2) ? words.data() : nullptr, error, r(3), r(3)); break;
            case 7: ok = d.DecodeTextureGpuClut(image(), r(99), 1, 2, 8, 8, {r(9), r(9), rng()}, error, 1, 2); break;
            case 8: { ClutTargetLoad l; l.cbp = rng(), l.heldX1 = static_cast<std::int32_t>(r(99)), l.fullWord = r(2); ok = d.ClutFromTarget(image(), l, error); break; }
            case 9: ok = d.PaletteRowFromGpuClut(image(), r(9), r(9), {1, r(9), 0}, error); break;
            case 10: { fill(256); const auto f = r(512); ok = d.WriteClut(f, r(513 - f), reinterpret_cast<std::uint16_t *>(words.data()), error); break; }
            case 11: ok = d.MaterializeTarget(image(), 1, r(99), 3, 4, 5, 6, 7, r(2), error); break;
            case 12: fill(r(3000)); ok = d.Patch(image(), 1, 2, 3, 4, words, rng(), error); break;
            case 13: ok = d.PatchFromGlm(image(), 1, r(99), 3, 4, 5, 6, 7, rng(), error); break;
            case 14: ok = d.StoreLater(r(2), image(), 1, 2, 3, 4, error); break;
            case 15: fill(256); ok = d.Tone(image(), 5, 6, words.data(), error); break;
            case 16: ok = d.Submit(r(4) == 0, error); break;
            case 17: ok = d.CopyShifted(image(), image(), -1, 2, error); break;
            case 18: if (r(6) == 0) ok = d.Reduce(image(), 1, 2, 3, 4, out, error), seen = seen * 31 + (out.empty() ? 0 : out[0]); break;
            case 19: if (r(6) == 0) { std::vector<std::vector<std::uint32_t>> many; ok = d.ReduceMany({{image(), 1, 2, 3, 4}}, many, error), seen = seen * 31 + (many.empty() || many[0].empty() ? 0 : many[0][0]); } break;
            case 20: if (r(6) == 0) seen = seen * 31 + d.DisplayImage(); break;
            case 21: if (r(6) == 0) ok = d.OverlaySprites(image(), r(99), error); break;
            default: {
                std::vector<gpu::GpuVertex> v(r(40) + 1);
                std::vector<gpu::GpuDraw> q(r(9) + 1);
                std::vector<exact::Setup> s(r(9));
                std::vector<std::int32_t> rows(r(4), 7);
                for (auto &x : v) x.s = static_cast<float>(r(9999)), x.x = static_cast<std::uint16_t>(rng()), x.z = rng();
                for (auto &x : q) x.first = r(99);
                for (auto &x : s) for (auto &w : x.words) w = rng();
                DrawBatch b;
                b.frame = image(), b.depth = r(2) ? image() : kNoImage, b.texture = r(2) ? image() : kNoImage, b.memoryTexture = image(), b.palettes = r(2) ? image() : kNoImage;
                b.vertices = &v, b.draws = &q, b.setups = r(2) ? &s : nullptr, b.segmentPaletteRows = r(2) ? &rows : nullptr, b.zMax = rng();
                b.state.fields[r(48)] = rng();
                ok = d.Draw(b, error);
                std::memset(static_cast<void *>(v.data()), 0xEE, v.size() * sizeof v[0]);
                std::memset(s.data(), 0xEE, s.size() * sizeof(exact::Setup));
            }
        }
        std::memset(words.data(), 0xDD, words.size() * 4);
        memory[r(16384) * 256] ^= 0x5A;
        if (!ok) break;
    }
    return seen;
}

// Envios sueltos con pausas parecidas a lo que tarda el hilo en dormirse: es cuando un aviso puede perderse. Si se pierde, la
// siguiente espera no acaba nunca; el vigilante lo da por fallo a los 10 s sin avanzar.
void wakes(std::uint32_t seed, double seconds) {
    using clock = std::chrono::steady_clock;
    Fake f;
    std::atomic<std::uint32_t> turn{0};
    std::atomic<bool> end{false};
    std::thread guard([&] {
        for (auto seen = turn.load(), idle = 0u; !end.load();) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            const auto now = turn.load();
            idle = now == seen ? idle + 1 : 0, seen = now;
            if (idle < 100) continue;
            std::printf("cola bloqueada en la vuelta %u\n", now), std::fflush(stdout);
            std::_Exit(2);
        }
    });
    {
        QueuedDevice q(f);
        std::mt19937 rng(seed);
        std::string error;
        for (const auto start = clock::now(); std::chrono::duration<double>(clock::now() - start).count() < seconds; ++turn) {
            for (std::uint32_t n = 1 + rng() % 3; n--;) {
                (void)q.Submit(false, error);
                for (const auto until = clock::now() + std::chrono::nanoseconds(rng() % 12000); clock::now() < until;) {}
            }
            if (rng() % 4 == 0) q.Drain();
        }
        q.Drain();
    }
    end = true, guard.join();
    std::printf("avisos vueltas=%u\n", turn.load());
}

}  // namespace

// El de mentira reparte sus identificadores con otra regla que la cola: el diario solo coincide si la cola los traduce siempre.
int main(int argc, char **argv) {
    const bool inject = argc > 1 && !std::strcmp(argv[1], "--inyectar");
    if (argc > 1 && !std::strcmp(argv[1], "--avisos")) {
        wakes(argc > 2 ? static_cast<std::uint32_t>(std::strtoul(argv[2], nullptr, 10)) : 1, argc > 3 ? std::atof(argv[3]) : 10);
        return 0;
    }
    int bad = 0;
    std::uint64_t calls = 0;
    for (std::uint32_t seed = 1; seed <= 60; ++seed) {
        Fake a, b;
        b.altered = inject;
        std::string ea, eb;
        const auto ra = drive(a, seed, 3000, ea);
        std::uint64_t rb;
        {
            QueuedDevice q(b);
            rb = drive(q, seed, 3000, eb);
        }
        bad += a.log != b.log || a.calls != b.calls || ra != rb || !ea.empty() || !eb.empty();
        calls += a.calls;
    }
    // Un fallo a mitad: se conoce despues, con su texto, y lo que venia detras no se ejecuta.
    int late = 0;
    for (std::uint32_t seed = 1; seed <= 60; ++seed) {
        Fake f;
        f.fail_at = 5 + seed * 13;
        std::string error;
        QueuedDevice q(f);
        (void)drive(q, seed, 3000, error);
        q.Drain();
        std::string again;
        late += error != "fallo pedido" || f.calls != f.fail_at || (!f.direct && (q.Submit(false, again) || again != "fallo pedido"));
    }
    std::printf("secuencias=60 llamadas=%llu distintas=%d fallos_mal_llevados=%d\n", static_cast<unsigned long long>(calls), bad, late);
    return bad || late ? 1 : 0;
}
