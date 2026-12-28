// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
#include "zing/player.hpp"
#include "util/sleep.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

#include <emmintrin.h>
#include <future>

namespace alchemy::zing {
namespace {
constexpr std::uint32_t kAhead = 100, kBack = 110;  // originales preparadas por delante, y lo que puede ir el disco por delante de la imagen
constexpr float kSame = 1.6f;                       // diferencia media, en niveles de 0 a 255, para dar por reconocida una imagen
double ms(std::uint64_t from) { return static_cast<double>(util::now_ns() - from) / 1e6; }
}

Player::Player(const std::filesystem::path &iso, const std::filesystem::path &store, int height, int fps, Placement placement)
    : iso_(iso), store_(store), height_(height), asked_fps_(fps), placement_(placement), movies_(iso) {
    worker_ = std::thread([this] { util::defer_this_thread(), work(); });
}

Player::~Player() {
    { std::lock_guard lock(mutex_); stop_ = true; }
    wake_.notify_all();
    worker_.join();
}

void Player::on_read(std::uint32_t sector) {
    const auto &list = movies_.list();
    const int now = movie_.load(std::memory_order_relaxed);
    const auto inside = [&](const Movie &m) { return sector >= m.sector && sector - m.sector < (m.bytes + 2047) / 2048; };
    int which = now >= 0 && inside(list[static_cast<std::size_t>(now)]) ? now : -1;
    for (std::size_t i = 0; which < 0 && i < list.size(); ++i)
        if (inside(list[i])) which = static_cast<int>(i);
    if (which < 0) return;
    offset_.store(sector - list[static_cast<std::size_t>(which)].sector, std::memory_order_relaxed);
    reads_.fetch_add(1, std::memory_order_relaxed);
    if (which != now) last_ = which, movie_ = which, wake_.notify_all();
}

// El juego amplía 448 líneas a 512 con filtro bilineal y un pequeño desplazamiento. En el hilo de trabajo.
std::shared_ptr<const std::vector<std::uint32_t>> Player::place(const Picture &p) const {
    std::vector<std::uint8_t> flat;
    to_rgb(p, false, flat);
    auto out = std::make_shared<std::vector<std::uint32_t>>(static_cast<std::size_t>(kSide) * kSide);
    const int w = p.width, h = p.height;
    // En horizontal el desplazamiento es el mismo para todas: con 512 columnas, siempre las dos mismas partes.
    std::vector<std::uint16_t> wide(static_cast<std::size_t>(h + 2) * kSide * 4);  // con una fila negra por arriba y otra por abajo; valores por 128
    for (int x = 0; x < kSide; ++x) {
        const float fx = (static_cast<float>(x) + 0.5f) * static_cast<float>(w) / kSide - 0.5f - static_cast<float>(placement_.x);
        const int x0 = static_cast<int>(std::floor(fx)), t = static_cast<int>(std::lround((fx - static_cast<float>(x0)) * 128));
        for (int k = 0; k < 2; ++k) {
            const int sx = x0 + k, weight = k ? t : 128 - t;
            if (sx < 0 || sx >= w) continue;
            for (int y = 0; y < h; ++y) {
                const std::uint8_t *s = &flat[(static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(sx)) * 3];
                std::uint16_t *o = &wide[(static_cast<std::size_t>(y + 1) * kSide + static_cast<std::size_t>(x)) * 4];
                for (int c = 0; c < 3; ++c) o[c] = static_cast<std::uint16_t>(o[c] + weight * s[c]);
            }
        }
    }
    for (int y = 0; y < kSide; ++y) {
        const float fy = (static_cast<float>(y) + 0.5f) * static_cast<float>(h) / kSide - 0.5f - static_cast<float>(placement_.y);
        const int y0 = static_cast<int>(std::floor(fy)), t = static_cast<int>(std::lround((fy - static_cast<float>(y0)) * 128));
        const auto row = [&](int r) { return &wide[static_cast<std::size_t>(std::clamp(r + 1, 0, h + 1)) * kSide * 4]; };
        const std::uint16_t *a = row(y0), *b = row(y0 + 1);
        auto *o = reinterpret_cast<std::uint8_t *>(&(*out)[static_cast<std::size_t>(y) * kSide]);
        for (int i = 0; i < kSide * 4; ++i) o[i] = static_cast<std::uint8_t>((a[i] * (128 - t) + b[i] * t + 8192) >> 14);
    }
    return out;
}

// Luminancia media de cada celda de 16x16.
void Player::shrink(const std::uint32_t *px, Thumb &thumb) {
    const __m128i pairs = _mm_set1_epi32(0x00FF00FF), rb = _mm_set1_epi32(29 << 16 | 77), g = _mm_set1_epi32(150);
    for (int cy = 0; cy < kCells; ++cy)
        for (int cx = 0; cx < kCells; ++cx) {
            __m128i sum = _mm_setzero_si128();
            for (int y = 0; y < 16; ++y)
                for (int x = 0; x < 16; x += 4) {
                    const __m128i p = _mm_loadu_si128(reinterpret_cast<const __m128i *>(px + (cy * 16 + y) * kSide + cx * 16 + x));
                    sum = _mm_add_epi32(sum, _mm_add_epi32(_mm_madd_epi16(_mm_and_si128(p, pairs), rb), _mm_madd_epi16(_mm_and_si128(_mm_srli_epi32(p, 8), _mm_set1_epi32(255)), g)));
                }
            alignas(16) std::int32_t v[4];
            _mm_store_si128(reinterpret_cast<__m128i *>(v), sum);
            thumb[static_cast<std::size_t>(cy * kCells + cx)] = static_cast<float>(v[0] + v[1] + v[2] + v[3]) / 65536;
        }
}

// mostrada = ganancia·original + sesgo en la mayor parte de la pantalla. Lo que se sale son textos y otros añadidos: se descarta y se repite.
Player::Fit Player::fit(const Thumb &a, const Thumb &b) {
    Fit f;
    std::array<float, kCells * kCells> off{};
    float limit = 1e9f;
    std::size_t used = 0;
    double var = 0;
    for (int pass = 0; pass < 4; ++pass) {
        double n = 0, sa = 0, sb = 0, saa = 0, sab = 0;
        for (std::size_t i = kCells; i < a.size() - kCells; ++i) {  // sin la primera fila ni la última, que el juego recorta
            if (pass && off[i] > limit) continue;
            n += 1, sa += a[i], sb += b[i], saa += static_cast<double>(a[i]) * a[i], sab += static_cast<double>(a[i]) * b[i];
        }
        if (n < 8) return {};
        var = saa / n - sa / n * (sa / n);
        f.flat = var < 9;
        f.gain = f.flat ? (sa / n > 4 ? static_cast<float>(sb / sa) : 1.0f) : static_cast<float>((sab / n - sa / n * (sb / n)) / var);
        f.bias = static_cast<float>(sb / n - f.gain * (sa / n));
        std::vector<float> sorted;
        for (std::size_t i = kCells; i < a.size() - kCells; ++i) off[i] = std::abs(b[i] - f.gain * a[i] - f.bias), sorted.push_back(off[i]);
        std::nth_element(sorted.begin(), sorted.begin() + static_cast<std::ptrdiff_t>(sorted.size() * 6 / 10), sorted.end());
        limit = std::max(2.0f, 2.5f * sorted[sorted.size() * 6 / 10]);
        double e = 0;
        used = 0;
        for (const float v : sorted) if (v <= limit) e += v, ++used;
        f.error = static_cast<float>(e / static_cast<double>(std::max<std::size_t>(used, 1)));
    }
    // Un fundido va de 0 a 1; con la imagen casi apagada ya no hay nada que reconocer.
    f.good = f.error < kSame && used * 2 > a.size() && f.gain > 0.12f && f.gain < 1.1f && std::abs(f.bias) < 12;
    return f;
}

bool Player::track(const std::uint32_t *px, std::uint32_t width, std::uint32_t height, double field) {
    // Con otra resolución interna, la imagen llega más grande: se compara a su tamaño de consola.
    if (watching() && width == height && width > kSide && width * 2 <= kSide * 4) {
        small_.resize(static_cast<std::size_t>(kSide) * kSide);
        // Con una escala entera, los píxeles de consola están tal cual entre los demás: es más fiel que promediar, que suaviza los contornos.
        const std::uint32_t step = width % kSide ? 0 : width / kSide;
        for (std::size_t y = 0; y < kSide; ++y) {
            if (step) {
                for (std::size_t x = 0; x < kSide; ++x) small_[y * kSide + x] = px[(y * width + x) * step];
                continue;
            }
            const std::uint32_t *a = px + (y * 2 + 0) * height / (2 * kSide) * width, *b = px + (y * 2 + 1) * height / (2 * kSide) * width;
            for (std::size_t x = 0; x < kSide; ++x) {
                const std::uint32_t p[4] = {a[x * 2 * width / (2 * kSide)], a[(x * 2 + 1) * width / (2 * kSide)], b[x * 2 * width / (2 * kSide)], b[(x * 2 + 1) * width / (2 * kSide)]};
                std::uint32_t q = 0xFF000000u;
                for (int c = 0; c < 24; c += 8) q |= ((p[0] >> c & 255) + (p[1] >> c & 255) + (p[2] >> c & 255) + (p[3] >> c & 255) + 2) / 4 << c;
                small_[y * kSide + x] = q;
            }
        }
        px = small_.data(), width = height = kSide;
    }
    if (width != kSide || height != kSide || !watching()) return unlock(), false;
    const auto start = util::now_ns();
    ++stats_.watched;
    const std::uint64_t reads = reads_.load(std::memory_order_relaxed);
    if (reads != reads_seen_) reads_seen_ = reads, idle_since_ = field;
    Thumb thumb;
    shrink(px, thumb);
    bool found = false;
    std::uint32_t number = 0;
    {
        std::lock_guard lock(mutex_);
        const int movie = movie_.load(std::memory_order_relaxed);
        if (open_ == movie && available_ && !originals_.empty()) {
            const std::uint32_t last = first_ + static_cast<std::uint32_t>(originals_.size());
            Fit best;
            const auto try_at = [&](std::uint32_t n) {
                if (n < first_ || n >= last) return Fit{};
                return fit(originals_[n - first_].thumb, thumb);
            };
            const bool known = base_movie_ == movie && field >= base_;
            if (locked_ || known) {
                // El juego lleva dos campos por imagen. Se admite que se adelante o se atrase una.
                const double at = std::max(0.0, (field - base_) / 2);
                const auto guess = static_cast<std::uint32_t>(at);
                best = try_at(guess), number = guess, found = best.good;
                if (!best.flat)
                    for (const int d : {-1, 1, 2, -2}) {
                        if (static_cast<std::int64_t>(guess) + d < 0) continue;
                        const std::uint32_t n = guess + static_cast<std::uint32_t>(d);
                        const Fit f = try_at(n);
                        if (f.good && !f.flat && f.error < best.error - 0.25f) best = f, number = n, found = true;
                    }
            }
            if (!found) {
                Fit top;
                std::uint32_t where = 0;
                // Hay tramos quietos, con imágenes casi iguales: entre las que se parecen igual de bien vale la que toca por tiempo.
                const double due = known ? (field - base_) / 2 : 0;
                double cost = 1e9;
                for (std::uint32_t n = first_; n < last; ++n) {
                    const Fit f = try_at(n);
                    if (!f.good || f.flat) continue;
                    const double c = f.error + (known ? std::min(0.75, std::abs(n - due) * 0.02) : 0);
                    if (c < cost) cost = c, top = f, where = n;
                }
                // Un parecido suelto no basta: el fundido y el sesgo tienen que ser los de un vídeo.
                if (top.good) best = top, number = where, found = true, locked_ = false;
            }
            if (found) {
                if (!locked_ || std::abs((field - base_) / 2 - number - 0.5) > 1.01) base_ = field - 2.0 * number, base_movie_ = movie, locked_ = true;
                now_ = best, original_ = originals_[number - first_].placed, want_ = number, search_ = false, lost_ = 0;
            } else if (++lost_ == 25) search_ = true;
        }
    }
    wake_.notify_one();
    if (found) ++stats_.matched, overlay(px);
    else unlock();
    // Ni se reconoce ni se lee: la cinemática ha terminado o se ha saltado.
    if (!found && field - idle_since_ > 250) {
        int movie = movie_.load();
        if (reads == reads_.load()) movie_.compare_exchange_strong(movie, -1);
    }
    const double took = ms(start);
    stats_.track_ms += took, stats_.worst_track_ms = std::max(stats_.worst_track_ms, took);
    return found;
}

void Player::overlay(const std::uint32_t *px) {
    constexpr std::size_t n = static_cast<std::size_t>(kSide) * kSide;
    const std::uint32_t *placed = original_->data();
    const auto gain = static_cast<short>(std::lround(now_.gain * 256)), bias = static_cast<short>(std::lround(now_.bias));
    const __m128i zero = _mm_setzero_si128(), vgain = _mm_set1_epi16(gain), vbias = _mm_set1_epi16(bias), limit = _mm_set1_epi16(9), colour = _mm_set1_epi32(0x00FFFFFF);
    if (has_rest_) std::fill(rest_.begin(), rest_.end(), std::int16_t{0});
    rest_.resize((n + kSide) * 4), busy_.fill(false);
    std::size_t marked = 0;
    // El borde lo recorta el juego y no cuenta.
    for (std::size_t y = 8; y < kSide - 4; ++y)
        for (std::size_t x = 0; x < kSide; x += 4) {
            const std::size_t i = y * kSide + x;
            const __m128i a = _mm_and_si128(_mm_loadu_si128(reinterpret_cast<const __m128i *>(px + i)), colour), b = _mm_and_si128(_mm_loadu_si128(reinterpret_cast<const __m128i *>(placed + i)), colour);
            const auto far = [&](__m128i shown, __m128i original) {
                const __m128i d = _mm_sub_epi16(_mm_sub_epi16(shown, _mm_mulhi_epu16(_mm_slli_epi16(original, 8), vgain)), vbias);
                return _mm_or_si128(_mm_cmpgt_epi16(d, limit), _mm_cmpgt_epi16(_mm_sub_epi16(zero, d), limit));
            };
            if (!_mm_movemask_epi8(_mm_or_si128(far(_mm_unpacklo_epi8(a, zero), _mm_unpacklo_epi8(b, zero)), far(_mm_unpackhi_epi8(a, zero), _mm_unpackhi_epi8(b, zero))))) continue;
            for (std::size_t k = i; k < i + 4; ++k) {
                if (const std::size_t c = k - y * kSide; c < 2 || c > kSide - 3) continue;
                float r[3], most = 0;
                for (std::size_t c = 0; c < 3; ++c) r[c] = static_cast<float>(px[k] >> (8 * c) & 255) - now_.gain * static_cast<float>(placed[k] >> (8 * c) & 255) - now_.bias, most = std::max(most, std::abs(r[c]));
                const float keep = std::clamp((most - 9) / 9, 0.0f, 1.0f);
                if (keep <= 0) continue;
                ++marked, busy_[y / 16 * kCells + x / 16] = true;
                for (std::size_t c = 0; c < 3; ++c) rest_[k * 4 + c] = static_cast<std::int16_t>(std::lround(keep * r[c]));
            }
        }
    const bool any = marked > 24;
    if (!any && marked) std::fill(rest_.begin(), rest_.end(), std::int16_t{0});
    has_rest_ = any;
}

// La restaurada con el fundido del juego y lo que este haya puesto encima.
void Player::compose(const std::uint32_t *from, int width, int height) {
    const std::size_t w = static_cast<std::size_t>(width), h = static_cast<std::size_t>(height);
    out_.resize(w * h);
    const bool same = std::abs(now_.gain - 1) <= 0.01f && std::abs(now_.bias) <= 1.5f;
    const __m128i zero = _mm_setzero_si128(), gain = _mm_set1_epi16(static_cast<short>(std::lround(now_.gain * 256))), bias = _mm_set1_epi16(static_cast<short>(std::abs(now_.bias) > 1.5f ? std::lround(now_.bias) : 0)), solid = _mm_set1_epi32(static_cast<int>(0xFF000000u));
    const auto dim = [&](__m128i v) { return _mm_add_epi16(_mm_mulhi_epu16(_mm_slli_epi16(v, 8), gain), bias); };
    // De dónde sale cada columna de lo añadido, y qué columnas toca cada celda.
    struct Column { std::uint32_t from; std::int16_t weight; };
    std::vector<Column> columns;
    std::array<std::size_t, kCells + 1> begin{};
    if (has_rest_) {
        columns.resize(w), line_.resize((kSide + 1) * 4);
        for (std::size_t x = 0; x < w; ++x) {
            const float fx = std::clamp((static_cast<float>(x) + 0.5f) * kSide / static_cast<float>(w) - 0.5f, 0.0f, kSide - 1.001f);
            const auto x0 = static_cast<std::uint32_t>(fx);
            columns[x] = {x0, static_cast<std::int16_t>((fx - static_cast<float>(x0)) * 128)};
            for (std::size_t c = x0 / 16 + 1; c <= kCells; ++c) begin[c] = x + 1;
        }
    }
    for (std::size_t y = 0; y < h; ++y) {
        const std::uint32_t *in = from + y * w;
        std::uint32_t *out = &out_[y * w];
        if (same) std::memcpy(out, in, w * 4);
        else {
            std::size_t x = 0;
            for (; x + 4 <= w; x += 4) {
                const __m128i p = _mm_loadu_si128(reinterpret_cast<const __m128i *>(in + x));
                _mm_storeu_si128(reinterpret_cast<__m128i *>(out + x), _mm_or_si128(_mm_packus_epi16(dim(_mm_unpacklo_epi8(p, zero)), dim(_mm_unpackhi_epi8(p, zero))), solid));
            }
            for (; x < w; ++x) out[x] = static_cast<std::uint32_t>(_mm_cvtsi128_si32(_mm_or_si128(_mm_packus_epi16(dim(_mm_unpacklo_epi8(_mm_cvtsi32_si128(static_cast<int>(in[x])), zero)), zero), solid)));
        }
        if (!has_rest_) continue;
        const float fy = std::clamp((static_cast<float>(y) + 0.5f) * kSide / static_cast<float>(h) - 0.5f, 0.0f, kSide - 1.001f);
        const auto y0 = static_cast<std::size_t>(fy);
        const auto ty = static_cast<short>((fy - static_cast<float>(y0)) * 128);
        const bool *row = &busy_[y0 / 16 * kCells], *below = &busy_[std::min<std::size_t>((y0 + 1) / 16, kCells - 1) * kCells];
        const auto busy = [&](std::size_t c) { return c < kCells && (row[c] || below[c]); };
        const __m128i up = _mm_set1_epi16(static_cast<short>(128 - ty)), down = _mm_set1_epi16(ty);
        const std::int16_t *a = &rest_[y0 * kSide * 4], *b = a + kSide * 4;
        for (std::size_t c = 0; c < kCells; ++c) {
            if (!busy(c) && !busy(c + 1)) continue;
            for (std::size_t i = c * 64; i < std::min<std::size_t>(c * 64 + 72, kSide * 4); i += 8)
                _mm_storeu_si128(reinterpret_cast<__m128i *>(&line_[i]), _mm_srai_epi16(_mm_add_epi16(_mm_mullo_epi16(_mm_loadu_si128(reinterpret_cast<const __m128i *>(a + i)), up), _mm_mullo_epi16(_mm_loadu_si128(reinterpret_cast<const __m128i *>(b + i)), down)), 7));
            for (std::size_t x = begin[c]; x < begin[c + 1]; ++x) {
                const __m128i t = _mm_set1_epi16(columns[x].weight), weight = _mm_unpacklo_epi64(_mm_sub_epi16(_mm_set1_epi16(128), t), t);
                const __m128i v = _mm_mullo_epi16(_mm_loadu_si128(reinterpret_cast<const __m128i *>(&line_[columns[x].from * 4])), weight);
                const __m128i add = _mm_srai_epi16(_mm_add_epi16(v, _mm_srli_si128(v, 8)), 7), p = _mm_unpacklo_epi8(_mm_cvtsi32_si128(static_cast<int>(out[x])), zero);
                out[x] = static_cast<std::uint32_t>(_mm_cvtsi128_si32(_mm_packus_epi16(_mm_add_epi16(p, add), zero))) | 0xFF000000u;
            }
        }
    }
}

const std::uint32_t *Player::picture(double field, int &width, int &height) {
    if (!locked_) return nullptr;
    const auto start = util::now_ns();
    const double at = std::max(0.0, (field - base_) / 2);  // en imágenes originales
    // Por delante de la última reconocida, como mucho lo que falta hasta la siguiente.
    const auto k = static_cast<std::uint32_t>(fps_ == 60 ? std::min(at, want_ + 0.999) * 12 / 5 + 1e-6 : std::min<double>(want_, at));
    std::shared_ptr<const Restored> r;
    {
        std::lock_guard lock(mutex_);
        const auto it = ready_.find(k);
        if (it != ready_.end()) r = it->second;
    }
    const int movie = movie_.load(std::memory_order_relaxed);
    if (movie != known_) known_ = movie, known_since_ = field, dropped_ = false;
    if (!r) {
        if (showing_ == movie && !dropped_) dropped_ = true, ++stats_.relapses;
        return ++stats_.missing, nullptr;
    }
    if (showing_ != movie) showing_ = movie, stats_.late_ms = std::max(stats_.late_ms, (field - known_since_) * 20);
    dropped_ = false;
    const bool plain = !has_rest_ && std::abs(now_.gain - 1) <= 0.01f && std::abs(now_.bias) <= 1.5f;
    repeated_ = plain && plain_ && shown_ == k, plain_ = plain;
    stats_.restored += shown_ != k;
    shown_ = k, held_ = r, width = r->width, height = r->height;
    const std::uint32_t *result = r->pixels.data();
    if (!plain) {
        compose(result, width, height);
        result = out_.data();
    }
    if (const auto &name = movies_.list()[static_cast<std::size_t>(std::max(0, movie_.load()))].name; stats_.movies.find(name + " ") == std::string::npos) stats_.movies += name + " ";
    const double took = ms(start);
    stats_.compose_ms += took, stats_.worst_compose_ms = std::max(stats_.worst_compose_ms, took), stats_.damaged = damaged_;
    return result;
}

// Fuera de la cola; si nadie más la mira, su memoria sirve para la siguiente.
void Player::retire(std::map<std::uint32_t, std::shared_ptr<Restored>>::iterator it) {
    if (it->second.use_count() == 1 && spare_.size() < 3) spare_.push_back(std::move(it->second));
    ready_.erase(it);
}

PlayerStats Player::stats() {
    std::lock_guard lock(mutex_);
    PlayerStats s = stats_;
    s.prepared = prepared_, s.prepare_ms = prepare_ms_, s.worst_prepare_ms = worst_prepare_ms_;
    return s;
}

// Abrir un bloque lleva hasta un cuarto de segundo: se hace antes de necesitarlo.
struct Player::Opened { std::unique_ptr<ClipReader> clip; std::uint32_t block = 0; std::vector<std::uint8_t> first; };

std::unique_ptr<Player::Opened> Player::open(const Index &index, const Block &block) const {
    store_.read(index, block);  // comprueba la huella antes de usarlo
    auto o = std::make_unique<Opened>();
    o->clip = std::make_unique<ClipReader>(store_.file(index, block)), o->block = block.first;
    if (o->clip->width() != index.width || o->clip->height() != index.height) throw std::runtime_error("tamano");
    if (!o->clip->next(o->first)) throw std::runtime_error("corto");
    return o;
}

void Player::work() {
    std::future<std::unique_ptr<Opened>> coming;  // el bloque siguiente
    std::uint32_t coming_block = 0;
    try {  // la primera apertura arranca además el descodificador de Windows: mejor ahora que con el vídeo empezado
        for (const auto &i : store_.all()) if (i.height == height_ && !i.blocks.empty()) { open(i, i.blocks.front()); break; }
    } catch (const std::exception &) {}
    std::unique_ptr<Mpeg2> source;
    std::unique_ptr<ClipReader> clip;
    std::optional<Index> index;
    std::uint32_t next_original = 0, clip_at = 0;
    std::vector<std::uint32_t> bad;  // bloques que no valen: no se reintentan
    std::uint32_t clip_block = 0;
    bool held = false;  // nv12 tiene, sin tocar, la imagen anterior a clip_at
    std::vector<std::uint8_t> nv12;
    std::filesystem::path clip_path;
    const auto rate = [&](std::uint32_t original) { return fps_ == 60 ? original * 12 / 5 : original; };

    std::unique_lock lock(mutex_);
    for (;;) {
        if (stop_) return;
        const int movie = movie_.load();
        if (movie != open_) {
            originals_.clear(), ready_.clear(), first_ = want_ = 0, available_ = false, open_ = movie, search_ = false;
            lock.unlock();
            source.reset(), clip.reset(), index.reset(), bad.clear(), coming = {};
            if (movie >= 0) try {
                    const Movie &m = movies_.list()[static_cast<std::size_t>(movie)];
                    for (const int fps : {asked_fps_, 25}) {
                        index = store_.load(m.name, height_, fps);
                        if (index && !index->blocks.empty()) { fps_ = fps; break; }
                        index.reset();
                    }
                    if (index) {
                        source = std::make_unique<Mpeg2>(movies_.video(m));
                        if (pictures_at(source->pictures(), fps_) != index->pictures) index.reset(), source.reset();
                    }
                } catch (const std::exception &) { index.reset(), source.reset(); }
            lock.lock();
            if (movie == open_) available_ = source != nullptr, total_ = source ? source->pictures() : 0;
            next_original = 0;
            // Si el juego ya iba por la mitad (un estado cargado), se busca alrededor de lo que está leyendo.
            search_ = available_ && offset_.load() > 1024;
            continue;
        }
        if (!available_) { wake_.wait(lock); continue; }
        if (search_) {
            const Movie &m = movies_.list()[static_cast<std::size_t>(movie)];
            const double part = static_cast<double>(offset_.load()) * 2048 / static_cast<double>(m.bytes);
            search_ = false;
            const std::uint32_t going = want_;
            lock.unlock();
            const std::uint32_t at = source->picture_at(static_cast<std::size_t>(part * static_cast<double>(source->bytes())));
            // En un fundido a negro no hay nada que reconocer, pero lo que lee el disco dice que sigue por donde iba: lo preparado vale.
            const bool here = at + 10 >= going && at <= going + kBack + 25;
            if (here) { lock.lock(); continue; }
            const std::uint32_t from = at > kBack ? at - kBack : 0;
            source->seek(from);
            lock.lock();
            originals_.clear(), ready_.clear();
            first_ = want_ = next_original = from;
            continue;
        }
        while (!originals_.empty() && first_ + 4 < want_) originals_.pop_front(), ++first_;
        // 1. La restaurada que hará falta antes.
        const std::size_t depth = fps_ == 60 ? 16 : 10;
        const std::uint32_t from = rate(want_), until = std::min<std::uint32_t>(from + static_cast<std::uint32_t>(depth), index->pictures);
        while (!ready_.empty() && ready_.begin()->first + 2 < from) retire(ready_.begin());
        while (!ready_.empty() && ready_.rbegin()->first > from + 2 * depth) retire(std::prev(ready_.end()));
        std::uint32_t k = from;
        while (k < until && (ready_.count(k) || !index->at(k) || std::find(bad.begin(), bad.end(), index->at(k)->first) != bad.end())) ++k;
        const bool near_enough = next_original > want_ + 12 || next_original >= total_;  // primero, poder reconocer
        if (k < until && near_enough) {
            const Block block = *index->at(k);
            std::shared_ptr<Restored> made;
            if (!spare_.empty()) made = std::move(spare_.back()), spare_.pop_back();
            lock.unlock();
            const auto began = util::now_ns();
            try {
                if (!clip || clip_at > k + (held ? 1 : 0) || clip_block != block.first) {
                    clip.reset();
                    std::unique_ptr<Opened> o;
                    if (coming.valid()) {
                        const std::uint32_t which = coming_block;
                        try { o = coming.get(); } catch (const std::exception &) { if (which == block.first) throw; }
                    }
                    if (!o || o->block != block.first) o = open(*index, block);
                    clip = std::move(o->clip), nv12.swap(o->first), clip_block = block.first, clip_at = block.first + 1, held = true;
                }
                if (clip_at <= k) {
                    clip->skip(k - clip_at), clip_at = k + 1;
                    if (!clip->next(nv12)) throw std::runtime_error("corto");
                }
                if (const Block *after = index->at(block.first + block.count); after && !coming.valid()) {
                    coming_block = after->first;
                    coming = std::async(std::launch::async, [this, index = *index, after = *after] { return util::defer_this_thread(), open(index, after); });
                }
                if (!made) made = std::make_shared<Restored>();
                made->width = index->width, made->height = index->height;
                held = false;
                if (const int dw = display_w_, dh = display_h_; dw >= 64 && dh >= 64) reduce_nv12(nv12, made->width, made->height, dw, dh);
                // En el mismo sitio en que el juego pone el original: un poco a la derecha y abajo.
                const auto w = static_cast<std::size_t>(made->width), h = static_cast<std::size_t>(made->height);
                const auto dx = static_cast<std::size_t>(std::lround(std::max(0.0, placement_.x) / 512 * made->width)), dy = static_cast<std::size_t>(std::lround(std::max(0.0, placement_.y) / 448 * made->height));
                made->pixels.resize(w * (h + dy + 1));
                nv12_to_rgba(nv12.data(), made->width, made->height, &made->pixels[dy * w + dx]);
                std::fill_n(made->pixels.begin(), dy * w, 0xFF000000u);
                for (std::size_t y = dy; y < h; ++y) std::fill_n(&made->pixels[y * w], dx, 0xFF000000u);
                made->pixels.resize(w * h);
            } catch (const std::exception &) { clip.reset(), bad.push_back(block.first), made.reset(); }
            lock.lock();
            if (const double took = ms(began); made) ++prepared_, prepare_ms_ += took, worst_prepare_ms_ = std::max(worst_prepare_ms_, took);
            if (!made) ++damaged_;
            else if (open_ == movie && !search_) ready_[k] = std::move(made);
            continue;
        }
        // 2. Originales con las que comparar.
        if (next_original < total_ && next_original < want_ + kAhead) {
            lock.unlock();
            Original o;
            bool good = false;
            try { o.picture = source->next(); } catch (const std::exception &) {}
            if (o.picture) {
                o.placed = place(*o.picture), shrink(o.placed->data(), o.thumb), o.picture.reset();
                good = true;
            }
            lock.lock();
            if (!good) total_ = next_original;  // ilegible: hasta aquí se puede seguir
            else if (open_ == movie && !search_) {
                if (originals_.empty()) first_ = next_original;
                originals_.push_back(std::move(o)), ++next_original;
            }
            continue;
        }
        wake_.wait(lock);
    }
}

}
