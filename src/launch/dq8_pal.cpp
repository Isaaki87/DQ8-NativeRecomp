// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
#include "launch/dq8_pal.hpp"

#include <cstdlib>
#include <cstring>
#include <utility>

namespace alchemy::launch::dq8_pal {
namespace {

constexpr std::uint32_t kOverlay = 0x45EC80, kOverlayMagic = 0x336F574D /* "MWo3" */, kOverlayTitle = 6;
constexpr std::uint32_t kScreen = 0x4643B0, kAspect = 0x40EDE0, kHeroName = 0x409B30, kSelectedLog = 0x3E0984;
constexpr std::uint32_t kMainMenu = 0x3E1C5C, kSlotWindow = 0x464390, kSettingsWindow = 0x464394, kKeyboard = 0x464408;
// Dentro de una ventana (0x1F50 bytes)
constexpr std::uint32_t kWindowState = 0x80, kWindowRows = 0x110, kWindowConfirmed = 0x1F2B, kWindowCursor = 0x1F38, kWindowBytes = 0x1F50;
constexpr std::uint32_t kStateOpen = 4;
// Dentro del teclado
constexpr std::uint32_t kLimit = 0x12, kText = 0x14, kCount = 0x56, kX = 0x80, kY = 0x84;

// El dibujado: su raíz, y en ella el búfer y las cuatro peticiones de medir la profundidad (pedida, x, y, medida)
constexpr std::uint32_t kRenderer = 0x3E0298, kDrawBuffer = 0x270, kDepthAsked = 0x3CC0;
constexpr std::int64_t kEdge = 4, kSlack = 8, kJump = 160;  // píxeles: lo que el juego deja al borde, la holgura de la previsión y lo que ya es un cambio de plano

constexpr std::uint8_t kRows[8][16] = {
    {'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M', 'N', 'O'},
    {'P', 'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z', ' ', '-', '?', '!'},
    {'a', 'b', 'c', 'd', 'e', 'f', 'g', 'h', 'i', 'j', 'k', 'l', 'm', 'n', 'o'},
    {'p', 'q', 'r', 's', 't', 'u', 'v', 'w', 'x', 'y', 'z'},
    {0xC0, 0xC1, 0xC2, 0xC4, 0xC7, 0xC8, 0xC9, 0xCA, 0xCB, 0xCC, 0xCD, 0xCE, 0xCF, 0xD1, 0xD2},
    {0xD3, 0xD4, 0xD6, 0xD9, 0xDA, 0xDB, 0xDC},
    {0xE0, 0xE1, 0xE2, 0xE4, 0xE7, 0xE8, 0xE9, 0xEA, 0xEB, 0xEC, 0xED, 0xEE, 0xEF, 0xF1, 0xF2},
    {0xF3, 0xF4, 0xF6, 0xF9, 0xFA, 0xFB, 0xFC, 0xDF}};

}

bool SkyRead::coming(std::span<const std::uint8_t> ram) {
    const auto word = [&](std::uint32_t at) {
        std::uint32_t v = 0;
        if (at + std::uint64_t{4} <= ram.size()) std::memcpy(&v, &ram[at], 4);
        return static_cast<std::int32_t>(v);
    };
    const auto root = static_cast<std::uint32_t>(word(kRenderer)), buffer = root ? static_cast<std::uint32_t>(word(root + kDrawBuffer)) : 0;
    if (!buffer || !word(root + kDepthAsked)) return known_ = false;
    const std::int64_t x = word(root + kDepthAsked + 4), y = word(root + kDepthAsked + 8), dx = x - x_, dy = y - y_;
    const bool before = std::exchange(known_, true);
    x_ = x, y_ = y;
    // Sin moverse no va a entrar; y de un salto no se deduce nada: es otro plano.
    if (!before || (!dx && !dy) || std::abs(dx) > kJump || std::abs(dy) > kJump) return false;
    const auto inside = [](std::int64_t v, std::int64_t size) { return v >= kEdge - kSlack && v <= size - kEdge + kSlack; };
    return inside(x + dx, word(buffer + 4)) && inside(y + dy, word(buffer + 8));
}

std::uint8_t TitleView::u8(std::uint32_t at) const { return at < ram_.size() ? ram_[at] : 0; }
std::uint16_t TitleView::u16(std::uint32_t at) const { return static_cast<std::uint16_t>(u8(at) | u8(at + 1) << 8); }
std::uint32_t TitleView::u32(std::uint32_t at) const { return u16(at) | static_cast<std::uint32_t>(u16(at + 2)) << 16; }

bool TitleView::active() const { return u32(kOverlay) == kOverlayMagic && u32(kOverlay + 4) == kOverlayTitle; }
bool TitleView::in_game() const { return u32(kOverlay) == kOverlayMagic && u32(kOverlay + 4) != kOverlayTitle; }
int TitleView::screen() const { return static_cast<std::int16_t>(u16(kScreen)); }
int TitleView::aspect() const { return static_cast<int>(u32(kAspect)); }
int TitleView::selected_log() const { return static_cast<int>(u32(kSelectedLog)); }

// El bloque de la partida, tal como el juego lo escribe después en la tarjeta (docs/LANZADOR_F2.md).
namespace block { constexpr std::uint32_t kAt = 0x409100, kArea = 0x0C, kFields = 0x40, kWide = 0x50, kHero = 0xA30, kLevel = 0xA80, kBytes = 0x5CE0; }
std::int64_t TitleView::play_fields() const { return u32(block::kAt + block::kFields); }
int TitleView::area() const { return static_cast<int>(u32(block::kAt + block::kArea)); }

std::string to_utf8(const std::string &latin1) {
    std::string s;
    for (const char c : latin1) {
        const auto b = static_cast<unsigned char>(c);
        if (b < 0x80) s += c;
        else s += static_cast<char>(0xC0 | b >> 6), s += static_cast<char>(0x80 | (b & 63));
    }
    return s;
}

std::optional<LogInfo> read_log(std::span<const std::uint8_t> file) {
    if (file.size() != block::kBytes) return std::nullopt;
    const auto word = [&](std::uint32_t at) { return static_cast<std::uint32_t>(file[at] | file[at + 1] << 8 | file[at + 2] << 16) | static_cast<std::uint32_t>(file[at + 3]) << 24; };
    LogInfo i;
    std::string name;
    for (std::uint32_t at = block::kHero; at < block::kHero + kMaxName && file[at]; ++at) name += static_cast<char>(file[at]);
    i.hero = to_utf8(name);
    i.level = static_cast<int>(word(block::kLevel)) + 1, i.fields = word(block::kFields), i.wide = word(block::kWide) == 1, i.area = static_cast<int>(word(block::kArea));
    return i;
}

std::string TitleView::hero_name() const {
    std::string s;
    for (int i = 0; i < kMaxName; ++i) {
        const std::uint8_t c = u8(kHeroName + static_cast<std::uint32_t>(i));
        if (!c) break;
        s += static_cast<char>(c);
    }
    return s;
}

std::optional<Window> TitleView::window(std::uint32_t pointer) const {
    const std::uint32_t p = u32(pointer);
    if (p < 0x480000 || p % 16 || p + kWindowBytes > ram_.size()) return std::nullopt;
    return Window{u32(p + kWindowState) == kStateOpen, u8(p + kWindowConfirmed) == 1, static_cast<int>(u32(p + kWindowRows)), static_cast<int>(u32(p + kWindowCursor))};
}
std::optional<Window> TitleView::settings_window() const { return window(kSettingsWindow); }
std::optional<Window> TitleView::main_menu() const { return window(kMainMenu); }
std::optional<Window> TitleView::slot_window() const { return window(kSlotWindow); }

std::optional<Keyboard> TitleView::keyboard() const {
    const std::uint32_t p = u32(kKeyboard);
    if (p < 0x480000 || p % 16 || p + 0x100 > ram_.size() || u16(p + kLimit) != kMaxName) return std::nullopt;
    const std::uint32_t xb = u32(p + kX), yb = u32(p + kY);
    float x, y;
    std::memcpy(&x, &xb, 4), std::memcpy(&y, &yb, 4);
    if (!(x >= 14 && x <= 389 && y >= 148 && y <= 330)) return std::nullopt;
    Keyboard k;
    k.column = static_cast<int>((x - 14) / 25 + 0.5f), k.row = static_cast<int>((y - 148) / 26 + 0.5f);
    const std::uint16_t count = u16(p + kCount);
    if (count > kMaxName) return std::nullopt;
    for (std::uint32_t i = 0; i < count; ++i) k.text += static_cast<char>(u16(p + kText + 2 * i));  // 16 bits por letra
    return k;
}

// Filas 4 y 5 en francés y en español (medidas en F11 con los cinco idiomas).
constexpr std::uint8_t kOther[2][16] = {{0xC0, 0xC1, 0xC2, 0xC4, 0xC8, 0xC9, 0xCA, 0xCB, 0xCC, 0xCD, 0xCE, 0xCF, 0xD1, 0xD2, 0xD3}, {0xD4, 0xD5, 0xD6, 0xD9, 0xDA, 0xDB, 0xDC}};
std::optional<Key> key_for(std::uint8_t c, int language) {
    const bool other = language == 2 || language == 3;
    if (c)
        for (int r = 0; r < 8; ++r)
            for (int k = 0; k < 15; ++k)
                if ((other && (r == 4 || r == 5) ? kOther[r - 4] : kRows[r])[k] == c) return Key{k, r};
    return std::nullopt;
}

std::optional<std::string> encode_name(const std::string &utf8, int language) {
    std::string out;
    for (std::size_t i = 0; i < utf8.size(); ++i) {
        std::uint8_t c = static_cast<std::uint8_t>(utf8[i]);
        if (c >= 0x80) {
            if ((c != 0xC2 && c != 0xC3) || i + 1 >= utf8.size() || (static_cast<std::uint8_t>(utf8[i + 1]) & 0xC0) != 0x80) return std::nullopt;
            c = static_cast<std::uint8_t>((c & 3) << 6 | (static_cast<std::uint8_t>(utf8[++i]) & 0x3F));
        }
        if (!key_for(c, language)) return std::nullopt;
        out += static_cast<char>(c);
    }
    if (out.empty() || out.size() > kMaxName || out.front() == ' ' || out.back() == ' ') return std::nullopt;
    return out;
}

}
