// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
#include "launcher/language.hpp"

#include <atomic>
#include <vector>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#endif

namespace alchemy::launcher {
namespace {
struct Row { const char *in[kLanguages]; };
constexpr Row kRows[] = {
#define T(id, es, en, fr, de, it) {{es, en, fr, de, it}},
#include "launcher/texts.inc"
#undef T
};
static_assert(std::size(kRows) == static_cast<std::size_t>(Text::count));
std::atomic<Language> current{Language::english};
}

Language language_from(std::string_view s) {
    const std::string_view code = s.substr(0, 2);
    if (s.size() > 2 && s[2] != '-' && s[2] != '_') return Language::english;  // códigos de tres letras: ninguno es de los cinco
    return code == "es" ? Language::spanish : code == "fr" ? Language::french : code == "de" ? Language::german : code == "it" ? Language::italian : Language::english;
}

Language system_language() {
#ifdef _WIN32
    ULONG n = 0, size = 0;
    if (GetUserPreferredUILanguages(MUI_LANGUAGE_NAME, &n, nullptr, &size) && size > 2) {
        std::vector<wchar_t> list(size);
        if (GetUserPreferredUILanguages(MUI_LANGUAGE_NAME, &n, list.data(), &size) && n) {
            std::string first;
            for (const wchar_t *p = list.data(); *p; ++p) first += static_cast<char>(*p);
            return language_from(first);
        }
    }
#endif
    return Language::english;
}

const char *language_name(Language l) { return (const char *[]){"Español", "English", "Français", "Deutsch", "Italiano"}[static_cast<int>(l)]; }
const char *language_code(Language l) { return (const char *[]){"es", "en", "fr", "de", "it"}[static_cast<int>(l)]; }
int console_language(Language l) { return (const int[]){3, 1, 2, 4, 5}[static_cast<int>(l)]; }

void set_language(Language l) { current = l; }
Language language() { return current; }
const char *tr(Text id, Language l) { return kRows[static_cast<int>(id)].in[static_cast<int>(l)]; }
const char *tr(Text id) { return tr(id, current); }

std::string tr(Text id, std::string_view a, std::string_view b, std::string_view c) {
    std::string s = tr(id);
    const std::string_view with[] = {a, b, c};
    for (int i = 0; i < 3; ++i) {
        const char mark[] = {'{', static_cast<char>('1' + i), '}', 0};
        if (const auto at = s.find(mark); at != std::string::npos) s.replace(at, 3, with[i]);
    }
    return s;
}

}
