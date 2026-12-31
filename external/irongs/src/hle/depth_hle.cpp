// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
#include "depth_hle.hpp"

#include "core2/core2_upload.hpp"
#include "cpuref_draw.hpp"
#include "cpuref_memory.hpp"
#include "hw_front_end.hpp"
#include "hw_gs_pixel.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <bitset>
#include <chrono>
#include <climits>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <map>
#include <optional>
#include <tuple>
#include <utility>
#include <variant>

namespace coregs::hle {
namespace {

using Pages = std::bitset<512>;
using Clock = std::chrono::steady_clock;
constexpr std::size_t kMostBytes = 64u << 20, kMostSteps = 20000;
double since(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

// Memoria de los datos subidos: el juego manda casi las mismas texturas en cada escena, y pedirla nueva cada vez costaba más que colocarlas.
class Pool {
public:
    using Bytes = std::vector<std::uint8_t>;
    std::shared_ptr<const Bytes> copy(const std::uint8_t *data, std::size_t n) {
        const auto size = static_cast<std::size_t>(std::bit_width(n | 1));
        auto &shelf = store_->shelves[size];
        std::unique_ptr<Bytes> b;
        if (shelf.empty()) b = std::make_unique<Bytes>(), b->reserve(std::size_t{1} << size);
        else b = std::move(shelf.back()), shelf.pop_back(), store_->free -= b->capacity();
        b->assign(data, data + n);
        return {b.release(), [store = store_, size](const Bytes *p) {
            std::unique_ptr<Bytes> back(const_cast<Bytes *>(p));
            if (store->free + back->capacity() <= kMostFree) store->free += back->capacity(), store->shelves[size].push_back(std::move(back));
        }};
    }
private:
    static constexpr std::size_t kMostFree = 16u << 20;
    struct Store { std::array<std::vector<std::unique_ptr<Bytes>>, 65> shelves; std::size_t free = 0; };
    std::shared_ptr<Store> store_ = std::make_shared<Store>();
};

struct Upload { UploadCommit where; std::shared_ptr<const std::vector<std::uint8_t>> bytes; };
using Step = std::variant<Batch, Upload, LocalMoveCommit>;

// Trozos de 16 medias palabras del búfer de paletas que usa una textura indexada o rellena una carga.
std::uint32_t palette_rows(std::uint32_t psm, std::uint32_t cpsm, std::uint32_t csa) {
    const bool eight = (psm & 7u) == 3;  // 256 entradas; si no, 16
    if (cpsm & 2u) return eight ? 0xFFFFu << (csa & 16u) : 1u << (csa & 31u);
    return eight ? 0xFFFFFFFFu : 0x10001u << (csa & 15u);
}

// Páginas de 8 KB que toca un rectángulo que empieza en el origen del búfer. Por exceso.
void mark(Pages &out, std::uint32_t block, std::uint32_t width, std::uint32_t psm, int right, int bottom) {
    const auto p = memory::decodePsm(psm);
    if (!p || right < 0 || bottom < 0) return;
    const auto &info = memory::psmInfo(*p);
    const std::uint32_t row = memory::pagesPerRow(width, *p), first = block / 32;
    const std::uint32_t extra = block % 32 ? 1 : 0;  // la base puede no empezar en página
    for (std::uint32_t y = 0; y <= static_cast<std::uint32_t>(bottom) / info.pageHeight; ++y)
        for (std::uint32_t x = 0; x <= static_cast<std::uint32_t>(right) / info.pageWidth + extra; ++x) out.set((first + y * row + x) % 512);
}

// Las texturas de 8 y 4 bits «H» viven en el byte alto de los píxeles de 24: no comparten nada con quien solo escribe los otros tres.
struct Bits { Pages low, high; };
bool only_low(std::uint32_t psm) { return psm == 0x01 || psm == 0x31; }
bool only_high(std::uint32_t psm) { return psm == 0x1B || psm == 0x24 || psm == 0x2C; }
void mark(Bits &out, std::uint32_t block, std::uint32_t width, std::uint32_t psm, int right, int bottom) {
    if (!only_high(psm)) mark(out.low, block, width, psm, right, bottom);
    if (!only_low(psm)) mark(out.high, block, width, psm, right, bottom);
}
bool meet(const Bits &a, const Bits &b) { return (a.low & b.low).any() || (a.high & b.high).any(); }

// Lo que ha dibujado el juego y la sombra no tiene, por bloques de 256 bytes y separando el byte alto. Una subida que tapa el bloque lo limpia.
class Dirty {
public:
    struct Area { memory::BufferView view; int x0, y0, x1, y1; };
    void all() { std::fill(bits_.begin(), bits_.end(), std::uint8_t{7}), late_.clear(); }
    // Se junta por lienzos y se marca cuando alguien pregunta o sube algo: son miles de lotes por escena, casi todos en la misma pantalla.
    void draw(const Area &a) {
        for (auto &m : late_)
            if (m.view.basePointer == a.view.basePointer && m.view.bufferWidth == a.view.bufferWidth && m.view.psm == a.view.psm) {
                m.x0 = std::min(m.x0, a.x0), m.y0 = std::min(m.y0, a.y0), m.x1 = std::max(m.x1, a.x1), m.y1 = std::max(m.y1, a.y1);
                return;
            }
        late_.push_back(a);
    }
    bool any(std::uint32_t block, std::uint32_t count) const {
        flush();
        for (std::uint32_t i = 0; i < count; ++i) if (bits_[(block + i) % 16384]) return true;
        return false;
    }
    void upload(const Area &a) {
        flush();
        blocks(a, true, [&](std::uint32_t b, unsigned planes) { bits_[b] &= ~planes; });
    }
    bool any(const Area &a, unsigned mask = 7) const {
        flush();
        bool found = false;
        blocks(a, false, [&](std::uint32_t b, unsigned planes) { found |= (bits_[b] & planes & mask) != 0; });
        return found;
    }
private:
    void flush() const {
        for (const auto &a : late_) blocks(a, false, [this](std::uint32_t b, unsigned planes) { bits_[b] |= planes; });
        late_.clear();
    }
    void blocks(const Area &a, bool whole, const auto &each) const {
        const std::uint32_t psm = static_cast<std::uint32_t>(a.view.psm);
        const unsigned planes = only_low(psm) ? 1 : only_high(psm) ? (psm == 0x1B ? 6 : psm == 0x24 ? 2 : 4) : 7;
        if (known_ > kMostKnown) places_.clear(), known_ = 0;
        const auto [at, fresh] = places_.try_emplace({a.view.basePointer, a.view.bufferWidth, psm, a.x0, a.y0, a.x1, a.y1, whole});
        auto &list = at->second;
        if (fresh) {
            const auto &info = memory::psmInfo(a.view.psm);
            const int w = info.blockWidth, h = info.blockHeight;
            for (int y = a.y0 / h * h; y <= a.y1; y += h)
                for (int x = a.x0 / w * w; x <= a.x1; x += w) {
                    if (whole && (x < a.x0 || y < a.y0 || x + w - 1 > a.x1 || y + h - 1 > a.y1)) continue;
                    list.push_back(static_cast<std::uint16_t>(memory::pixelSlot(a.view, static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y)).byteOffset / 256 % 16384));
                }
            known_ += list.size() + 64;
        }
        for (const auto b : list) each(b, planes);
    }
    // Los bloques de cada rectángulo no cambian nunca, y los mismos vuelven en cada escena.
    static constexpr std::size_t kMostKnown = 1u << 20;
    mutable std::map<std::tuple<std::uint32_t, std::uint32_t, std::uint32_t, int, int, int, int, bool>, std::vector<std::uint16_t>> places_;
    mutable std::size_t known_ = 0;
    mutable std::vector<std::uint8_t> bits_ = std::vector<std::uint8_t>(16384);
    mutable std::vector<Area> late_;
};

// Memoria del GS que solo coloca las subidas cuando alguien va a leer sus páginas. El orden entre las que se pisan se respeta.
struct LazyMemory {
    std::unique_ptr<cpuref::LocalMemorySink> sink = std::make_unique<cpuref::LocalMemorySink>();
    struct Pending { Upload up; Pages pages; };
    std::vector<Pending> pending;
    double ms = 0;
    std::uint64_t bytes = 0, slow = 0;

    static Pages pages(std::uint32_t block, std::uint32_t width, std::uint32_t psm, std::uint32_t x, std::uint32_t y, std::uint32_t w, std::uint32_t h) {
        Pages out;
        if (!w || !h) return out;
        if (x + w > 2048 || y + h > 2048) return out.set();
        mark(out, block, width, psm, static_cast<int>(x + w) - 1, static_cast<int>(y + h) - 1);
        return out;
    }
    void place(const Upload &u) {
        const auto &c = u.where;
        const auto p = memory::decodePsm(c.dpsm);
        if (p && core2::FastHostToLocal(sink->Local().bytes().data(), {c.dbp, c.dbw, *p}, c.dsax, c.dsay, c.rrw, c.rrh, u.bytes->data(), u.bytes->size(), core2::UploadSwizzle::PageRuns)) return;
        sink->CommitUpload(c, u.bytes->data(), u.bytes->size()), ++slow;
    }
    void add(const Upload &u) {
        const auto &c = u.where;
        std::erase_if(pending, [&](const Pending &p) { return !std::memcmp(&p.up.where, &c, offsetof(UploadCommit, partial)); });  // la nueva la tapa entera
        if (pending.size() >= 512) settle(Pages{}.set());
        pending.push_back({u, pages(c.dbp, c.dbw, c.dpsm, c.dsax, c.dsay, c.rrw, c.rrh)});
    }
    void settle(Pages need) {
        std::vector<char> take(pending.size());
        bool any = false;
        for (std::size_t i = pending.size(); i-- > 0;)
            if ((pending[i].pages & need).any()) take[i] = 1, any = true, need |= pending[i].pages;
        if (!any) return;
        const auto began = Clock::now();
        std::vector<Pending> rest;
        for (std::size_t i = 0; i < pending.size(); ++i) {
            if (take[i]) bytes += pending[i].up.bytes->size(), place(pending[i].up);
            else rest.push_back(std::move(pending[i]));
        }
        pending = std::move(rest), ms += since(began);
    }
    void move(const LocalMoveCommit &m) {
        settle(pages(m.sbp, m.sbw, m.spsm, m.ssax, m.ssay, m.rrw, m.rrh) | pages(m.dbp, m.dbw, m.dpsm, m.dsax, m.dsay, m.rrw, m.rrh));
        sink->LocalToLocalMove(m);
    }
};

// Z24 y Z32 colocan los píxeles igual; Z24 deja quieto el byte alto.
bool alike(std::uint32_t a, std::uint32_t b) { return a == b || ((a == 0x30 || a == 0x31) && (b == 0x30 || b == 0x31)); }
struct Targets { std::uint32_t frame_page, frame_psm, width, z_page, z_psm; bool z_write, z_test; };
Targets targets(const Batch &b) {
    const auto &c = b.state.ctx;
    const bool test_on = test::Zte(c.test) != 0;
    return {frame::Fbp(c.frame), frame::Psm(c.frame), frame::Fbw(c.frame), zbuf::Zbp(c.zbuf), 0x30u | zbuf::Psm(c.zbuf), test_on && !zbuf::Zmsk(c.zbuf), test_on};
}
bool textured(const Batch &b) { return (b.state.effectivePrim >> primbit::kTme) & 1u; }
// ¿Decide la textura qué píxeles se descartan? Con TCC=0 el alfa que se prueba es el del vértice, y su contenido da igual.
bool holed(const Batch &b) {
    const auto &c = b.state.ctx;
    return textured(b) && tex0::Tcc(c.tex0) && test::Ate(c.test) && test::Atst(c.test) != 1;
}

}

struct DepthHle::Core final : TransferSink, BatchSink, SyncSink {
    LazyMemory now;    // solo transferencias: para las paletas
    LazyMemory later;  // va por detrás, con la zona dibujada
    std::unique_ptr<FrontEnd> front;
    std::vector<Step> steps;
    LocalToHostSetup asked;
    bool asking = false;
    std::vector<Qword> packet;
    Pool pool;
    std::vector<std::tuple<std::vector<Vertex>, std::vector<PrimRecord>, std::vector<PaletteSegment>>> spare;  // de lotes ya usados
    DepthStats stats;
    std::size_t held = 0;  // bytes que ocupa lo apuntado
    Dirty drawn;      // páginas dibujadas por el juego que `later` no tiene bien
    Dirty drawn_now;  // lo mismo al día, para las paletas
    std::uint32_t good_rows = 0;            // del búfer de paletas, lo que salió de memoria de fiar
    std::vector<char> poor;                 // de cada paso: es un lote cuya paleta no es de fiar
    bool no_holes = false;
    std::FILE *log = nullptr;

    Core() { reset(); }

    void reset() {
        FrontEndOptions o;
        o.vertexTrace = false;
        front = std::make_unique<FrontEnd>(o, *this, *this, *this);
        front->SetLocalMemory(now.sink->Local().bytes().data());
        front->SetBeforeClutRead([this](const clut::Tex0Write &w) {
            std::uint32_t first = 0, count = 0;
            Pages p;
            const bool known = clut::ClutUnit::SourceRange(w, first, count);
            if (!known) p.set();
            else for (std::uint32_t b = 0; b < count; ++b) p.set((first + b) / 32 % 512);
            now.settle(p);
            const std::uint32_t rows = palette_rows(w.psm, w.cpsm, w.csa);
            if (known && !drawn_now.any(first, count)) good_rows |= rows;
            else good_rows &= ~rows;
        });
        now.pending.clear(), later.pending.clear(), steps.clear(), poor.clear(), drawn.all(), drawn_now.all(), good_rows = 0, asking = false, held = 0;
    }

    // Lo que ve el GS, en orden.
    void InvalidateDestination(const UploadCommit &) override {}
    void CommitUpload(const UploadCommit &c, const std::uint8_t *bytes, std::size_t n) override {
        const Upload u{c, pool.copy(bytes, n)};
        now.add(u), clean(drawn_now, c), steps.emplace_back(u), grown(n);
    }
    void LocalToLocalMove(const LocalMoveCommit &m) override { now.move(m), smear(drawn_now, m), steps.emplace_back(m), grown(0); }
    void BeginLocalToHost(const LocalToHostSetup &s) override { asked = s, asking = true; }
    void CancelLocalToHost() override { asking = false; }
    bool OnSync(SyncKind, std::uint32_t, std::uint32_t) override { return true; }
    void OnBatch(Batch &&b) override {
        ++stats.batches;
        const std::uint32_t psm = tex0::Psm(b.state.ctx.tex0);
        if (textured(b) && (psm & 7u) >= 3 && b.paletteSegments.empty()) {
            PaletteSegment s;
            s.clutGeneration = front->Clut().Generation();
            std::copy_n(front->Clut().Halfwords(), clut::kClutHalfwords, s.clut.begin());
            b.paletteSegments.push_back(s);
        }
        note(drawn_now, b);
        const std::uint64_t x = b.state.ctx.tex0;
        const bool bad = textured(b) && (psm & 7u) >= 3 && (palette_rows(psm, tex0::Cpsm(x), tex0::Csa(x)) & ~good_rows);
        poor.resize(steps.size()), poor.push_back(bad);
        const std::size_t size = b.vertices.size() * sizeof(Vertex) + b.prims.size() * sizeof(PrimRecord);
        steps.emplace_back(std::move(b)), grown(size);
        if (!spare.empty()) std::tie(b.vertices, b.prims, b.paletteSegments) = std::move(spare.back()), spare.pop_back();
    }
    // Lo apuntado ya no hace falta; su memoria, para los lotes siguientes.
    void finish() {
        for (auto &s : steps)
            if (auto *b = std::get_if<Batch>(&s); b && spare.size() < 4096 && b->vertices.capacity() <= 4096)
                b->vertices.clear(), b->prims.clear(), b->paletteSegments.clear(), spare.emplace_back(std::move(b->vertices), std::move(b->prims), std::move(b->paletteSegments));
        steps.clear(), poor.clear(), held = 0;
    }
    // Memoria acotada: con el juego sin leer, lo viejo se resume en lo que ha ensuciado. La lectura siguiente puede quedarse sin borrado y va al respaldo.
    void grown(std::size_t bytes) {
        held += bytes + sizeof(Step);
        stats.peak_steps = std::max<std::uint64_t>(stats.peak_steps, steps.size()), stats.peak_bytes = std::max<std::uint64_t>(stats.peak_bytes, held);
        if (held > kMostBytes || steps.size() > kMostSteps) forget(), ++stats.forgotten;
    }

    static void clean(Dirty &to, const UploadCommit &c) {
        if (const auto p = memory::decodePsm(c.dpsm); p && !c.partial) to.upload({{c.dbp, c.dbw, *p}, static_cast<int>(c.dsax), static_cast<int>(c.dsay), static_cast<int>(c.dsax + c.rrw) - 1, static_cast<int>(c.dsay + c.rrh) - 1});
    }
    // Una copia arrastra lo que no se tiene: el destino queda sucio, aunque el origen estuviera limpio.
    static void smear(Dirty &to, const LocalMoveCommit &m) {
        if (const auto p = memory::decodePsm(m.dpsm)) to.draw({{m.dbp, m.dbw, *p}, static_cast<int>(m.dsax), static_cast<int>(m.dsay), static_cast<int>(m.dsax + m.rrw) - 1, static_cast<int>(m.dsay + m.rrh) - 1});
    }
    void transfer(const Step &s) {
        if (const auto *u = std::get_if<Upload>(&s)) {
            const auto &c = u->where;
            later.add(*u);
            clean(drawn, c);
        }
        if (const auto *m = std::get_if<LocalMoveCommit>(&s)) {
            later.move(*m);
            smear(drawn, *m);
        }
    }
    static void note(Dirty &to, const Batch &b) {
        const Targets t = targets(b);
        const auto &r = b.drawRect;
        if (r.Empty()) return;
        const auto one = [&](std::uint32_t page, std::uint32_t psm) {
            if (const auto p = memory::decodePsm(psm)) to.draw({{page * 32, t.width, *p}, std::max(0, r.x0), std::max(0, r.y0), r.x1, r.y1});
        };
        if (frame::Fbmsk(b.state.ctx.frame) != 0xFFFFFFFFu) one(t.frame_page, t.frame_psm);
        if (t.z_write) one(t.z_page, t.z_psm);
    }
    void forget() {
        for (const auto &s : steps) {
            if (const auto *b = std::get_if<Batch>(&s)) note(drawn, *b);
            transfer(s);
        }
        finish();
    }

    static std::optional<Dirty::Area> texture(const Batch &b) {
        const std::uint64_t x = b.state.ctx.tex0;
        const auto p = memory::decodePsm(tex0::Psm(x));
        if (!p) return std::nullopt;
        return Dirty::Area{{tex0::Tbp0(x), tex0::Tbw(x), *p}, 0, 0, (1 << std::min(10u, tex0::Tw(x))) - 1, (1 << std::min(10u, tex0::Th(x))) - 1};
    }
    static std::optional<Dirty::Area> canvas(const Batch &b) {
        const Targets t = targets(b);
        const auto p = memory::decodePsm(t.frame_psm);
        if (!p || b.drawRect.Empty() || b.drawRect.x0 < 0 || b.drawRect.y0 < 0) return std::nullopt;
        return Dirty::Area{{t.frame_page * 32, t.width, *p}, b.drawRect.x0, b.drawRect.y0, b.drawRect.x1, b.drawRect.y1};
    }
    static Pages pages(const Dirty::Area &a) {
        return LazyMemory::pages(a.view.basePointer, a.view.bufferWidth, static_cast<std::uint32_t>(a.view.psm), 0, 0, static_cast<std::uint32_t>(a.x1) + 1, static_cast<std::uint32_t>(a.y1) + 1);
    }

    // Trozo de una textura que compone el juego y que hace falta en esta respuesta. `clean`: lo que hay en él es lo auténtico.
    struct Piece { Dirty::Area at; bool clean = false; };
    std::vector<Piece> pieces;
    static bool same_view(const memory::BufferView &a, const memory::BufferView &b) { return a.basePointer == b.basePointer && a.bufferWidth == b.bufferWidth && a.psm == b.psm; }

    // Los téxeles que puede leer un lote en la zona, con los mismos planos exactos con los que se dibuja.
    static std::optional<Dirty::Area> texels(const Batch &b, int x0, int y0, int x1, int y1) {
        auto full = texture(b);
        if (!full) return full;
        const auto &c = b.state.ctx;
        const std::uint32_t w = tex0::Tw(c.tex0), h = tex0::Th(c.tex0);
        if (w > 10 || h > 10) return full;
        const bool fst = (b.state.effectivePrim >> primbit::kFst) & 1u;
        const pixel::WrapAxis sx{static_cast<pixel::WrapMode>(clampreg::Wms(c.clamp)), static_cast<std::int32_t>(clampreg::Minu(c.clamp)), static_cast<std::int32_t>(clampreg::Maxu(c.clamp))};
        const pixel::WrapAxis sy{static_cast<pixel::WrapMode>(clampreg::Wmt(c.clamp)), static_cast<std::int32_t>(clampreg::Minv(c.clamp)), static_cast<std::int32_t>(clampreg::Maxv(c.clamp))};
        Dirty::Area out{full->view, INT32_MAX, INT32_MAX, -1, -1};
        const auto add = [&](std::int32_t u, std::int32_t v) {
            for (const std::int32_t d : {-8, 8}) {
                const int x = pixel::wrap_texel((u + d) >> 4, static_cast<std::int32_t>(w), sx), y = pixel::wrap_texel((v + d) >> 4, static_cast<std::int32_t>(h), sy);
                out.x0 = std::min(out.x0, x), out.x1 = std::max(out.x1, x), out.y0 = std::min(out.y0, y), out.y1 = std::max(out.y1, y);
            }
        };
        for (const auto &p : b.prims) {
            const int px0 = std::max(x0, p.rect.x0), px1 = std::min(x1, p.rect.x1), py0 = std::max(y0, p.rect.y0), py1 = std::min(y1, p.rect.y1);
            if (px0 > px1 || py0 > py1) continue;
            const Vertex *v = &b.vertices[p.first];
            coregs::exact::Setup planes;
            if (p.type == PrimType::Sprite) planes = coregs::exact::PrepareSprite(cpuref::ExactCorner(v[0], fst), cpuref::ExactCorner(v[1], fst), fst, w, h);
            else if (p.count == 3) {
                coregs::exact::Basis basis;
                if (!coregs::exact::TriangleBasis(cpuref::ExactCorner(v[0], false), cpuref::ExactCorner(v[1], false), cpuref::ExactCorner(v[2], false), basis)) continue;
                planes = coregs::exact::Prepare(basis, cpuref::ExactCorner(v[0], fst), cpuref::ExactCorner(v[1], fst), cpuref::ExactCorner(v[2], fst), fst, w, h);
            } else return full;
            for (int y = py0; y <= py1; ++y)
                for (int x = px0; x <= px1; ++x)
                    if (p.count != 3 || cpuref::TriangleCoversPixel(v[0], v[1], v[2], x, y)) {
                        const auto at = coregs::exact::Evaluate(planes, x, y);
                        add(at.uvs, at.uvt);
                    }
        }
        if (out.x1 < 0) return std::nullopt;
        return out;
    }

    // Compone solo el trozo pedido de su lienzo. Si no se puede, el trozo deja de ser de fiar.
    void compose_piece(Batch b, Piece &piece, bool poor_palette) {
        const auto began = Clock::now();
        const auto &c = b.state.ctx;
        const Targets t = targets(b);
        const auto &a = piece.at;
        const auto fail = [&] { piece.clean = false; };
        if (b.drawRect.x0 > a.x1 || b.drawRect.x1 < a.x0 || b.drawRect.y0 > a.y1 || b.drawRect.y1 < a.y0) return;
        if (t.z_write || (t.z_test && test::Ztst(c.test) != 1) || test::Date(c.test) || poor_palette || b.paletteSegments.size() > 1) return fail();
        const std::uint64_t old = c.scissor;
        const auto field = [&](int at) { return static_cast<int>((old >> at) & 0x7FF); };
        b.state.ctx.scissor = static_cast<std::uint64_t>(std::max(a.x0, field(0))) | static_cast<std::uint64_t>(std::min(a.x1, field(16))) << 16 | static_cast<std::uint64_t>(std::max(a.y0, field(32))) << 32 | static_cast<std::uint64_t>(std::min(a.y1, field(48))) << 48;
        if (textured(b)) {
            const auto from = texels(b, a.x0, a.y0, a.x1, a.y1);
            if (!from) return;
            const auto other = std::find_if(pieces.begin(), pieces.end(), [&](const Piece &p) { return p.clean && same_view(p.at.view, from->view) && p.at.x0 <= from->x0 && p.at.y0 <= from->y0 && p.at.x1 >= from->x1 && p.at.y1 >= from->y1; });
            if (other == pieces.end() && drawn.any(*from)) return fail();
            later.settle(pages(*from));
        }
        later.settle(pages(a));
        const bool blend = (b.state.effectivePrim >> primbit::kAbe) & 1u, all = !test::Ate(c.test) || test::Atst(c.test) == 1;
        const bool plain = !blend && all && frame::Fbmsk(c.frame) == 0 && b.cls == PrimClass::Sprite && (b.state.env.scanmsk & 2) == 0;
        if (!plain && !piece.clean) return;
        cpuref::DrawStats d;
        cpuref::DrawBatch(b, later.sink->Local(), front->Clut(), d);
        if (plain && !piece.clean) {
            std::vector<char> seen(std::size_t(a.x1 - a.x0 + 1) * std::size_t(a.y1 - a.y0 + 1));
            for (const auto &p : b.prims)
                for (int y = std::max(p.rect.y0, a.y0); y <= std::min(p.rect.y1, a.y1); ++y)
                    for (int x = std::max(p.rect.x0, a.x0); x <= std::min(p.rect.x1, a.x1); ++x) seen[std::size_t(y - a.y0) * std::size_t(a.x1 - a.x0 + 1) + std::size_t(x - a.x0)] = 1;
            piece.clean = std::all_of(seen.begin(), seen.end(), [](char v) { return v; });
        }
        stats.compose_ms += since(began), ++stats.composed;
    }

    // Repite lo pendiente en la zona pedida y devuelve los motivos para no fiarse.
    unsigned answer(const LocalToHostSetup &r, std::vector<std::uint8_t> &out, bool &holes) {
        unsigned doubt = 0;
        const int x0 = static_cast<int>(r.ssax), y0 = static_cast<int>(r.ssay), x1 = x0 + static_cast<int>(r.rrw) - 1, y1 = y0 + static_cast<int>(r.rrh) - 1;
        const auto psm = memory::decodePsm(r.spsm);
        if (!psm || !memory::psmInfo(*psm).isDepth || r.sbp % 32 || x1 >= 2048 || y1 >= 2048) return kShape;
        Bits zone;
        mark(zone, r.sbp, r.sbw, r.spsm, x1, y1);
        // Hacia atrás, el último borrado que cubre la zona entera: lo anterior no influye en la profundidad.
        std::size_t from = steps.size();
        for (std::size_t i = steps.size(); i-- > 0 && from == steps.size();) {
            const auto *b = std::get_if<Batch>(&steps[i]);
            if (!b) continue;
            const Targets t = targets(*b);
            const auto &c = b->state.ctx;
            if (!t.z_write || t.z_page * 32 != r.sbp || t.width != r.sbw || !alike(t.z_psm, r.spsm) || test::Ztst(c.test) != 1 || (test::Ate(c.test) && test::Atst(c.test) != 1) || test::Date(c.test) || (b->state.env.scanmsk & 2)) continue;
            std::vector<char> seen(std::size_t{r.rrw} * r.rrh);  // el juego borra por columnas de 32: la zona puede caer entre dos
            for (const auto &p : b->prims)
                if (p.type == PrimType::Sprite)
                    for (int y = std::max(y0, p.rect.y0); y <= std::min(y1, p.rect.y1); ++y)
                        for (int x = std::max(x0, p.rect.x0); x <= std::min(x1, p.rect.x1); ++x) seen[static_cast<std::size_t>(y - y0) * r.rrw + static_cast<std::size_t>(x - x0)] = 1;
            if (std::all_of(seen.begin(), seen.end(), [](char v) { return v; })) from = i;
        }
        std::uint32_t cleared = 0;
        if (from == steps.size()) doubt |= kNoClear, from = 0;
        else cleared = targets(std::get<Batch>(steps[from])).z_psm;
        // Hacia atrás: qué trozos de textura con descartes caen en la zona, y qué lotes pequeños los componen.
        std::vector<char> whole(steps.size());
        pieces.clear();
        const auto want = [&](const std::optional<Dirty::Area> &a) {
            if (!a) return;
            for (auto &p : pieces)
                if (same_view(p.at.view, a->view)) {
                    p.at.x0 = std::min(p.at.x0, a->x0), p.at.y0 = std::min(p.at.y0, a->y0), p.at.x1 = std::max(p.at.x1, a->x1), p.at.y1 = std::max(p.at.y1, a->y1);
                    return;
                }
            pieces.push_back({*a});
        };
        for (std::size_t i = steps.size(); i-- > 0;) {
            const auto *b = std::get_if<Batch>(&steps[i]);
            if (!b) continue;
            const Targets t = targets(*b);
            if (i >= from && t.z_write && t.z_page * 32 == r.sbp && holed(*b)) want(texels(*b, x0, y0, x1, y1));
            const auto to = canvas(*b);
            if (!to || (to->x1 - to->x0 + 1) * (to->y1 - to->y0 + 1) > 256 * 256) continue;
            for (std::size_t k = 0; k < pieces.size(); ++k) {
                if (!same_view(pieces[k].at.view, to->view)) continue;
                whole[i] = 1;
                const auto at = pieces[k].at;
                if (textured(*b)) want(texels(*b, at.x0, at.y0, at.x1, at.y1));
            }
        }
        for (auto &p : pieces) p.clean = !drawn.any(p.at);
        later.settle(zone.low | zone.high);
        poor.resize(steps.size());
        for (std::size_t i = 0; i < steps.size(); ++i) {
            auto *b = std::get_if<Batch>(&steps[i]);
            if (!b) {
                const std::size_t before = later.pending.size();
                transfer(steps[i]);
                if (later.pending.size() >= before && !later.pending.empty() && (later.pending.back().pages & (zone.low | zone.high)).any()) later.settle(zone.low | zone.high);  // lo que sube encima de la zona, en su orden
                continue;
            }
            if (whole[i]) {
                const auto to = canvas(*b);
                for (auto &p : pieces) if (same_view(p.at.view, to->view)) compose_piece(*b, p, poor[i]);
            } else if (const auto to = canvas(*b)) {
                // Un lienzo con otra forma cae en la misma memoria: el trozo ya no es de fiar.
                for (auto &p : pieces) if (p.clean && !same_view(p.at.view, to->view) && (pages(p.at) & pages(*to)).any()) {
                    Dirty other;
                    other.draw(*to);
                    if (other.any(p.at)) p.clean = false;
                }
            }
            const Targets t = targets(*b);
            const auto &c = b->state.ctx;
            const bool same = t.z_page * 32 == r.sbp && t.width == r.sbw && alike(t.z_psm, r.spsm);
            const bool meets = b->drawRect.x0 <= x1 && b->drawRect.x1 >= x0 && b->drawRect.y0 <= y1 && b->drawRect.y1 >= y0;
            if (i >= from) {
                // Otro dibujo que cae en la memoria de la zona con otra forma: no se sabe repetir por píxeles.
                Bits f;
                if (frame::Fbmsk(c.frame) != 0xFFFFFFFFu) mark(f, t.frame_page * 32, t.width, t.frame_psm, b->drawRect.x1, b->drawRect.y1);
                if (t.z_write && !same) mark(f, t.z_page * 32, t.width, t.z_psm, b->drawRect.x1, b->drawRect.y1);
                if (meet(f, zone)) doubt |= kShape;
                if (same && t.z_write && meets) {
                    const bool alpha = holed(*b);
                    if (test::Date(c.test)) doubt |= kFrameBits;
                    if (alpha) {
                        const auto a = texels(*b, x0, y0, x1, y1);
                        const bool ready = !poor[i] && (!a || !drawn.any(*a) || std::any_of(pieces.begin(), pieces.end(), [&](const Piece &p) { return p.clean && same_view(p.at.view, a->view) && p.at.x0 <= a->x0 && p.at.y0 <= a->y0 && p.at.x1 >= a->x1 && p.at.y1 >= a->y1; }));
                        if (!ready) {
                            doubt |= kDrawnTexture;
                            if (log) std::fprintf(log, "  textura bp=%u bw=%u psm=%02X %ux%u zona_del_lote=%d,%d-%d,%d prims=%zu\n", tex0::Tbp0(c.tex0), tex0::Tbw(c.tex0), tex0::Psm(c.tex0), 1u << tex0::Tw(c.tex0), 1u << tex0::Th(c.tex0), b->drawRect.x0, b->drawRect.y0, b->drawRect.x1, b->drawRect.y1, b->prims.size());
                        }
                    }
                    if (no_holes) b->state.ctx.test &= ~1ull;  // control negativo: como si las texturas no tuvieran huecos
                    const std::uint64_t whole = b->state.ctx.scissor;
                    const auto field = [&](int at) { return static_cast<int>((whole >> at) & 0x7FF); };
                    b->state.ctx.scissor = static_cast<std::uint64_t>(std::max(x0, field(0))) | static_cast<std::uint64_t>(std::min(x1, field(16))) << 16 |
                                           static_cast<std::uint64_t>(std::max(y0, field(32))) << 32 | static_cast<std::uint64_t>(std::min(y1, field(48))) << 48;
                    std::erase_if(b->prims, [&](const PrimRecord &p) { return p.rect.x0 > x1 || p.rect.x1 < x0 || p.rect.y0 > y1 || p.rect.y1 < y0; });
                    if (!b->prims.empty() && b->paletteSegments.size() <= 1) {
                        if (!alpha) b->state.effectivePrim &= ~(1ull << primbit::kTme);  // la textura no decide la profundidad
                        else later.settle(LazyMemory::pages(tex0::Tbp0(c.tex0), tex0::Tbw(c.tex0), tex0::Psm(c.tex0), 0, 0, 1u << std::min(10u, tex0::Tw(c.tex0)), 1u << std::min(10u, tex0::Th(c.tex0))));
                        cpuref::DrawStats d;
                        const auto began = Clock::now();
                        cpuref::DrawBatch(*b, later.sink->Local(), front->Clut(), d);
                        stats.draw_ms += since(began);
                        ++stats.drawn_batches, stats.prims += b->prims.size();
                        if (alpha && d.coveredPixels) holes = true;
                    } else if (!b->prims.empty()) doubt |= kShape;  // varias paletas en un lote: sin hacer
                }
            }
            note(drawn, *b);
        }
        // Un borrado de 24 bits deja el byte alto como estaba: restos de texturas u otra cosa. Si se lee y no se sabe cuáles son, no hay respuesta.
        if (r.spsm == 0x30 && cleared == 0x31 && drawn.any({{r.sbp, r.sbw, *psm}, x0, y0, x1, y1}, 6)) doubt |= kHighByte;
        finish();
        later.settle(zone.low | zone.high);
        later.sink->BeginLocalToHost(r);
        out = later.sink->TakeLocalToHostData();
        return doubt;
    }
};

DepthHle::DepthHle(bool ignore_holes) : core_(std::make_unique<Core>()) { core_->no_holes = ignore_holes; }
DepthHle::~DepthHle() = default;
const DepthStats &DepthHle::stats() const { return core_->stats; }
void DepthHle::log(std::FILE *file) { core_->log = file; }

void DepthHle::gif(int path, const void *data, std::size_t bytes) {
    auto &c = *core_;
    const auto t = Clock::now();
    const auto *q = static_cast<const Qword *>(data);
    if (reinterpret_cast<std::uintptr_t>(data) % alignof(Qword)) c.packet.resize(bytes / 16), std::memcpy(c.packet.data(), data, bytes / 16 * 16), q = c.packet.data();
    c.front->GifTransfer(static_cast<std::uint32_t>(path), q, bytes / 16);
    c.stats.parse_ms += since(t);
}

void DepthHle::reset() { core_->front->ResetGs(), core_->front->GifReset(7); }

void DepthHle::rest() { core_->finish(), core_->reset(); }

void DepthHle::begin(const RegisterFile &registers) {
    auto &c = *core_;
    c.reset();
    c.front->ResetGs(), c.front->GifReset(7);
    c.front->SetRegisters(registers);
}

unsigned DepthHle::answer(void *out, std::size_t bytes) {
    auto &c = *core_;
    auto &s = c.stats;
    const auto t = Clock::now();
    ++s.reads;
    c.front->FlushBatch(FlushReason::Transfer);
    std::vector<std::uint8_t> mine;
    bool holes = false;
    unsigned doubt = kNoRequest;
    const std::size_t steps = c.steps.size();
    const LocalToHostSetup r = c.asked;
    if (std::exchange(c.asking, false)) {
        doubt = c.answer(r, mine, holes);
        if (mine.size() != bytes) doubt |= kShape, mine.resize(bytes);
        std::memcpy(out, mine.data(), bytes);
    }
    const double ms = since(t);
    s.place_ms = c.now.ms + c.later.ms, s.placed_bytes = c.now.bytes + c.later.bytes;
    s.answer_ms += ms, s.worst_answer_ms = std::max(s.worst_answer_ms, ms), s.holes += holes, s.answered += !doubt;
    s.no_clear += !!(doubt & (kNoClear | kNoRequest)), s.drawn_texture += !!(doubt & kDrawnTexture), s.other_shape += !!(doubt & kShape), s.frame_bits += !!(doubt & kFrameBits), s.high_byte += !!(doubt & kHighByte);
    if (c.log) std::fprintf(c.log, "bp=%u bw=%u psm=%02X x=%u y=%u %ux%u dudas=%u huecos=%d ms=%.3f pasos=%zu\n", r.sbp, r.sbw, r.spsm, r.ssax, r.ssay, r.rrw, r.rrh, doubt, holes, ms, steps);
    return doubt;
}

}  // namespace coregs::hle
