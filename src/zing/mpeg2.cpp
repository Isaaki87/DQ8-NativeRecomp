// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
#include "zing/mpeg2.hpp"

#include "ipu/kernels.hpp"
#include "ipu/tables.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <string>

namespace alchemy::zing {
namespace {
namespace tab = ps2::ipu::tables;
namespace ker = ps2::ipu::kernels;
[[noreturn]] void bad(const char *what) { throw std::runtime_error(std::string("video MPEG-2: ") + what); }

struct Entry { std::uint8_t length = 0, run = 0; std::int16_t value = 0; };
template <unsigned Bits, std::size_t N> std::vector<Entry> build(const tab::Vlc (&in)[N]) {
    std::vector<Entry> t(1u << Bits);
    for (const auto &v : in) {
        const std::uint32_t first = static_cast<std::uint32_t>(v.code) << (Bits - v.length);
        std::fill_n(t.begin() + first, 1u << (Bits - v.length), Entry{v.length, 0, static_cast<std::int16_t>(v.value & 0xFFFF)});
    }
    return t;
}
template <std::size_t N> std::vector<Entry> build(const tab::Dct (&in)[N]) {
    std::vector<Entry> t(1u << 16);
    for (const auto &v : in) std::fill_n(t.begin() + (static_cast<std::uint32_t>(v.code) << (16 - v.length)), 1u << (16 - v.length), Entry{v.length, v.run, v.level});
    return t;
}
struct Tables {
    std::vector<Entry> address = build<11>(tab::kMbAddressIncrement), type[4] = {{}, build<2>(tab::kMbTypeI), build<6>(tab::kMbTypeP), build<6>(tab::kMbTypeB)}, motion = build<11>(tab::kMotionCode),
                       pattern = build<9>(tab::kCodedBlockPattern), luma = build<9>(tab::kDcSizeLuma), chroma = build<10>(tab::kDcSizeChroma), dct[2] = {build(tab::kDctTable0), build(tab::kDctTable1)};
};
const Tables &tables() { static const Tables t; return t; }

class Bits {
public:
    Bits(const std::uint8_t *data, std::size_t begin, std::size_t end) : data_(data), size_(end), at_(begin * 8) {}
    std::uint32_t peek(unsigned n) const { return ker::bits_at(data_, size_, at_, n); }
    void skip(unsigned n) { at_ += n; if (at_ > size_ * 8 + 64) bad("datos cortados"); }
    std::uint32_t get(unsigned n) { const auto v = peek(n); skip(n); return v; }
    const Entry &code(const std::vector<Entry> &t, unsigned bits) {
        const Entry &e = t[peek(bits)];
        if (!e.length) bad("codigo desconocido");
        skip(e.length);
        return e;
    }
private:
    const std::uint8_t *data_;
    std::size_t size_, at_;
};

constexpr std::uint8_t kDefaultIntra[64] = {8, 16, 19, 22, 26, 27, 29, 34, 16, 16, 22, 24, 27, 29, 34, 37, 19, 22, 26, 27, 29, 34, 34, 38, 22, 22, 26, 27, 29, 34, 37, 40,
                                            22, 26, 27, 29, 32, 35, 40, 48, 26, 27, 29, 32, 35, 40, 48, 58, 26, 27, 29, 34, 38, 46, 56, 69, 27, 29, 35, 38, 46, 56, 69, 83};
constexpr std::uint8_t kNonLinear[32] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 10, 12, 14, 16, 18, 20, 22, 24, 28, 32, 36, 40, 44, 48, 52, 56, 64, 72, 80, 88, 96, 104, 112};

// Bloque de la referencia desplazado en medios píxeles.
void predict(const std::vector<std::uint8_t> &ref, int stride, int rows, int x, int y, int mx, int my, int n, std::uint8_t *out, bool average) {
    const int px = x + (mx >> 1), py = y + (my >> 1), hx = mx & 1, hy = my & 1;
    if (px < 0 || py < 0 || px + n + hx > stride || py + n + hy > rows) bad("vector fuera de la imagen");
    const std::uint8_t *p = ref.data() + py * stride + px;
    for (int r = 0; r < n; ++r, p += stride, out += n)
        for (int c = 0; c < n; ++c) {
            const int v = hx ? hy ? (p[c] + p[c + 1] + p[c + stride] + p[c + stride + 1] + 2) >> 2 : (p[c] + p[c + 1] + 1) >> 1 : hy ? (p[c] + p[c + stride] + 1) >> 1 : p[c];
            out[c] = static_cast<std::uint8_t>(average ? (out[c] + v + 1) >> 1 : v);
        }
}
}

Mpeg2::Mpeg2(std::vector<std::uint8_t> stream) : stream_(std::move(stream)) {
    const auto &s = stream_;
    for (std::size_t i = 0; i + 4 < s.size(); ++i)
        if (!s[i] && !s[i + 1] && s[i + 2] == 1) starts_.push_back(i), i += 3;
    if (starts_.empty() || s[starts_[0] + 3] != 0xB3) bad("no empieza por una secuencia");
    std::size_t opened = 0;
    bool sequence = false;
    for (std::size_t k = 0; k < starts_.size(); ++k) {
        const std::uint8_t kind = s[starts_[k] + 3];
        if (kind == 0xB3) opened = k, sequence = true;
        else if (kind == 0xB8) groups_.push_back({sequence ? opened : k, static_cast<std::uint32_t>(count_)}), sequence = false;
        else if (kind == 0) ++count_;
    }
    header(starts_[0]);
    starts_.push_back(s.size());
}

void Mpeg2::header(std::size_t at) {
    Bits b(stream_.data(), at + 4, stream_.size());
    const int w = static_cast<int>(b.get(12)), h = static_cast<int>(b.get(12));
    if (w % 16 || h % 16 || !w || !h || w > 1920 || h > 1152 || (width_ && (w != width_ || h != height_))) bad("tamano no admitido");
    width_ = w, height_ = h;
    b.skip(4), rate_ = static_cast<int>(b.get(4)), b.skip(18 + 1 + 10 + 1);
    std::copy(std::begin(kDefaultIntra), std::end(kDefaultIntra), intra_), std::fill(std::begin(inter_), std::end(inter_), std::uint8_t{16});
    if (b.get(1)) for (int i = 0; i < 64; ++i) intra_[tab::kZigzag[i]] = static_cast<std::uint8_t>(b.get(8));
    if (b.get(1)) for (int i = 0; i < 64; ++i) inter_[tab::kZigzag[i]] = static_cast<std::uint8_t>(b.get(8));
}

struct Mpeg2::Unit {  // una imagen a medio descodificar
    const std::uint8_t *intra, *inter;
    const Picture *before, *after;
    Picture *out;
    int type = 0, f[2][2]{}, precision = 0;
    bool nonlinear = false, vlc = false, alternate = false;
    int dc[3]{}, mv[2][2]{};
    int mbs = 0;

    void reset_dc() { dc[0] = dc[1] = dc[2] = 128 << precision; }
    void reset_mv() { mv[0][0] = mv[0][1] = mv[1][0] = mv[1][1] = 0; }

    void vector(Bits &b, int way) {
        for (int axis = 0; axis < 2; ++axis) {
            const int code = b.code(tables().motion, 11).value, bits = f[way][axis] - 1, range = 16 << bits;
            if (!code) continue;
            const int size = (std::abs(code) - 1) * (1 << bits) + static_cast<int>(bits ? b.get(static_cast<unsigned>(bits)) : 0) + 1;
            int v = mv[way][axis] + (code < 0 ? -size : size);
            if (v < -range) v += 2 * range;
            if (v >= range) v -= 2 * range;
            mv[way][axis] = v;
        }
    }

    void compensate(int x, int y, int flags) {
        std::uint8_t luma[256], cb[64], cr[64];
        bool average = false;
        for (int way = 0; way < 2; ++way) {
            if (!(flags & (way ? 4 : 8))) continue;
            const Picture *ref = way ? after : before;
            if (!ref) bad("falta una referencia");
            const int mx = mv[way][0], my = mv[way][1], w = out->width, h = out->height;
            predict(ref->y, w, h, x, y, mx, my, 16, luma, average);
            predict(ref->cb, w / 2, h / 2, x / 2, y / 2, mx / 2, my / 2, 8, cb, average);
            predict(ref->cr, w / 2, h / 2, x / 2, y / 2, mx / 2, my / 2, 8, cr, average);
            average = true;
        }
        for (int r = 0; r < 16; ++r) std::copy_n(luma + r * 16, 16, out->y.data() + (y + r) * out->width + x);
        for (int r = 0; r < 8; ++r) std::copy_n(cb + r * 8, 8, out->cb.data() + (y / 2 + r) * out->width / 2 + x / 2), std::copy_n(cr + r * 8, 8, out->cr.data() + (y / 2 + r) * out->width / 2 + x / 2);
    }

    void block(Bits &b, int n, bool is_intra, int scale, int x, int y) {
        int c[64] = {}, sum = 0, i = 0;
        const int plane = n < 4 ? 0 : n - 3;
        const std::uint8_t *weight = is_intra ? intra : inter, *order = alternate ? tab::kAlternate : tab::kZigzag;
        const auto &codes = tables().dct[is_intra && vlc];
        if (is_intra) {
            const unsigned size = static_cast<unsigned>(b.code(plane ? tables().chroma : tables().luma, plane ? 10 : 9).value);
            if (size) {
                const int v = static_cast<int>(b.get(size));
                dc[plane] += v >= 1 << (size - 1) ? v : v + 1 - (1 << size);
            }
            sum = c[0] = std::clamp(dc[plane] * (1 << (3 - precision)), -2048, 2047);
            i = 1;
        }
        for (bool first = !is_intra;; first = false) {
            int run, level;
            if (first && b.peek(1)) run = 0, level = 1, b.skip(1), level = b.get(1) ? -1 : 1;
            else {
                if (b.peek(is_intra && vlc ? 4 : 2) == (is_intra && vlc ? 6u : 2u)) { b.skip(is_intra && vlc ? 4 : 2); break; }
                const Entry &e = b.code(codes, 16);
                if (e.run == tab::kEscape) {
                    run = static_cast<int>(b.get(6)), level = static_cast<int>(b.get(12));
                    if (level >= 2048) level -= 4096;
                } else run = e.run, level = b.get(1) ? -e.value : e.value;
            }
            i += run;
            if (i > 63) bad("bloque demasiado largo");
            const int at = order[i++];
            const int v = (2 * level + (is_intra ? 0 : level < 0 ? -1 : 1)) * weight[at] * scale / 32;
            sum += c[at] = std::clamp(v, -2048, 2047);
        }
        if (!(sum & 1)) c[63] ^= 1;
        std::int16_t d[64];
        ker::idct(c, d);
        const int stride = plane ? out->width / 2 : out->width;
        auto &to = plane == 0 ? out->y : plane == 1 ? out->cb : out->cr;
        std::uint8_t *p = to.data() + (plane ? y / 2 * stride + x / 2 : (y + (n >> 1) * 8) * stride + x + (n & 1) * 8);
        for (int r = 0; r < 8; ++r, p += stride)
            for (int k = 0; k < 8; ++k) p[k] = static_cast<std::uint8_t>(std::clamp((is_intra ? 0 : p[k]) + d[r * 8 + k], 0, 255));
    }

    void slice(Bits &b, int row) {
        const auto scale_of = [&](std::uint32_t code) { return nonlinear ? kNonLinear[code] : static_cast<int>(code) * 2; };
        int scale = scale_of(b.get(5)), at = row * (out->width / 16) - 1, flags = 0;
        while (b.get(1)) b.skip(8);
        reset_dc(), reset_mv();
        const int across = out->width / 16, total = across * (out->height / 16);
        for (bool first = true; b.peek(23); first = false) {
            int step = 0;
            for (;;) {
                const int v = b.code(tables().address, 11).value;
                step += v == 35 ? 33 : v;
                if (v != 35) break;
            }
            if (at + step >= total) bad("macrobloque fuera de la imagen");
            if (!first && step > 1) {  // omitidos: iguales a su prediccion
                if (type == 1) bad("macrobloque omitido en una imagen completa");
                reset_dc();
                if (type == 2) reset_mv(), flags = 8;
                for (int k = 1; k < step; ++k) compensate((at + k) % across * 16, (at + k) / across * 16, flags & 12), ++mbs;
            }
            at += step;
            const int x = at % across * 16, y = at / across * 16;
            flags = b.code(tables().type[type], type == 1 ? 2 : 6).value;
            if (flags & 16) scale = scale_of(b.get(5));
            if (flags & 1) reset_mv();
            else {
                reset_dc();
                if (flags & 8) vector(b, 0);
                if (flags & 4) vector(b, 1);
                if (type == 2 && !(flags & 8)) reset_mv(), flags |= 8;
                compensate(x, y, flags);
            }
            const int pattern = flags & 1 ? 63 : flags & 2 ? b.code(tables().pattern, 9).value : 0;
            for (int n = 0; n < 6; ++n)
                if (pattern & 32 >> n) block(b, n, flags & 1, scale, x, y);
            ++mbs;
        }
    }
};

std::shared_ptr<Picture> Mpeg2::decode(std::size_t k, std::size_t end) {
    auto p = std::make_shared<Picture>();
    p->width = width_, p->height = height_;
    p->y.resize(static_cast<std::size_t>(width_) * height_), p->cb.resize(p->y.size() / 4), p->cr.resize(p->y.size() / 4);
    Unit u{};
    u.intra = intra_, u.inter = inter_, u.out = p.get();
    Bits head(stream_.data(), starts_[k] + 4, starts_[k + 1]);
    head.skip(10), u.type = static_cast<int>(head.get(3));
    if (u.type < 1 || u.type > 3) bad("tipo de imagen no admitido");
    u.before = u.type == 3 ? before_.get() : after_.get(), u.after = after_.get();
    bool extended = false;
    for (++k; k < end; ++k) {
        const std::uint8_t kind = stream_[starts_[k] + 3];
        Bits b(stream_.data(), starts_[k] + 4, starts_[k + 1]);
        if (kind == 0xB5 && b.get(4) == 8) {
            for (auto &way : u.f) for (int &axis : way) axis = static_cast<int>(b.get(4));
            u.precision = static_cast<int>(b.get(2));
            if (b.get(2) != 3) bad("imagen partida en campos");
            b.skip(1);
            if (!b.get(1) || b.get(1)) bad("prediccion por campos");
            u.nonlinear = b.get(1), u.vlc = b.get(1), u.alternate = b.get(1), extended = true;
        } else if (kind >= 1 && kind <= 0xAF) {
            if (!extended) bad("imagen MPEG-1");
            u.slice(b, kind - 1);
        }
    }
    if (u.mbs != width_ / 16 * (height_ / 16)) bad("imagen incompleta");
    return p;
}

// Descodifica una imagen y devuelve la que toca presentar, si toca alguna.
std::shared_ptr<const Picture> Mpeg2::step() {
    while (cursor_ + 1 < starts_.size()) {
        const std::size_t k = cursor_;
        const std::uint8_t kind = stream_[starts_[k] + 3];
        if (kind == 0xB3) header(starts_[k]);
        if (kind) { ++cursor_; continue; }
        std::size_t end = k + 1;
        while (end + 1 < starts_.size()) {
            const std::uint8_t c = stream_[starts_[end] + 3];
            if (!c || c == 0xB3 || c == 0xB8 || c == 0xB7) break;
            ++end;
        }
        cursor_ = end;
        const bool passing = (stream_[starts_[k] + 5] >> 3 & 7) == 3;
        if (passing && !before_) return nullptr;  // su referencia quedó antes del punto de entrada
        const auto p = decode(k, end);
        if (passing) return p;
        before_ = std::move(after_), after_ = p;
        if (before_) return before_;
    }
    if (!flushed_) return flushed_ = true, std::move(after_);
    return nullptr;
}

void Mpeg2::seek(std::uint32_t picture) {
    // Desde el grupo anterior al que la contiene: las primeras imágenes de un grupo pueden apoyarse en el de antes.
    std::size_t g = 0;
    while (g + 1 < groups_.size() && groups_[g + 1].first <= picture) ++g;
    if (g) --g;
    cursor_ = groups_[g].at, before_ = after_ = nullptr, flushed_ = false;
    // Desde el primer grupo sale todo. Desde otro faltan las que no se pueden formar: se cuenta desde su primera imagen de referencia.
    std::uint32_t lead = 0;
    if (g) {
        for (std::size_t k = cursor_; k + 1 < starts_.size(); ++k)
            if (!stream_[starts_[k] + 3]) { lead = static_cast<std::uint32_t>(stream_[starts_[k] + 4] << 2 | stream_[starts_[k] + 5] >> 6); break; }
    }
    position_ = groups_[g].first + lead;
    while (position_ < picture && next()) {}
}

std::uint32_t Mpeg2::picture_at(std::size_t byte) const {
    std::uint32_t n = 0;
    for (const auto at : starts_) {
        if (at >= byte) break;
        n += at + 3 < stream_.size() && !stream_[at + 3];
    }
    return n;
}

std::shared_ptr<const Picture> Mpeg2::next() {
    while (position_ < count_) {
        if (auto p = step()) return ++position_, p;
        if (flushed_) break;
    }
    return nullptr;
}

void to_rgb(const Picture &p, bool smooth, std::vector<std::uint8_t> &rgb) {
    const int w = p.width, h = p.height, cw = w / 2, ch = h / 2;
    rgb.resize(static_cast<std::size_t>(w) * h * 3);
    const auto put = [](std::uint8_t *o, int y, int cb16, int cr16) {  // color con 4 bits de fracción
        const int lum = 149 * std::max(0, y - 16) * 16;
        o[0] = static_cast<std::uint8_t>(std::clamp((lum + 204 * cr16 + 1024) >> 11, 0, 255));
        o[1] = static_cast<std::uint8_t>(std::clamp((lum - 50 * cb16 - 104 * cr16 + 1024) >> 11, 0, 255));
        o[2] = static_cast<std::uint8_t>(std::clamp((lum + 258 * cb16 + 1024) >> 11, 0, 255));
    };
    for (int y = 0; y < h; ++y) {
        // MPEG-2: el color cae sobre las columnas pares y entre dos líneas.
        const int near = y / 2, far = std::clamp(near + (y & 1 ? 1 : -1), 0, ch - 1);
        const std::uint8_t *b0 = &p.cb[static_cast<std::size_t>(near) * cw], *b1 = &p.cb[static_cast<std::size_t>(far) * cw], *r0 = &p.cr[static_cast<std::size_t>(near) * cw], *r1 = &p.cr[static_cast<std::size_t>(far) * cw];
        std::uint8_t *o = &rgb[static_cast<std::size_t>(y) * w * 3];
        for (int x = 0; x < w; ++x, o += 3) {
            const int c = x / 2, d = smooth ? std::min(c + (x & 1), cw - 1) : c;
            const auto at = [&](const std::uint8_t *a, const std::uint8_t *b) { return smooth ? (3 * (a[c] + a[d]) + b[c] + b[d]) * 2 - 2048 : (a[c] - 128) * 16; };
            put(o, p.y[static_cast<std::size_t>(y) * w + x], at(b0, b1), at(r0, r1));
        }
    }
}

}
