// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Los cinco idiomas del juego PAL, para todo lo que dice el lanzador. El idioma sale de las preferencias de Windows, nunca del lugar.
#pragma once
#include <string>
#include <string_view>

namespace alchemy::launcher {

enum class Language { spanish, english, french, german, italian };
inline constexpr int kLanguages = 5;

enum class Text {
#define T(id, ...) id,
#include "launcher/texts.inc"
#undef T
    count
};

Language system_language();                       // el primero de la lista del usuario; si no es uno de los cinco, inglés
Language language_from(std::string_view locale);  // «es-MX», «de»...
const char *language_name(Language l);            // en su propio idioma
const char *language_code(Language l);            // es, en, fr, de, it
int console_language(Language l);                 // el que entiende el juego (ConfigParam.language)

void set_language(Language l);
Language language();
const char *tr(Text id);
const char *tr(Text id, Language l);
std::string tr(Text id, std::string_view a, std::string_view b = {}, std::string_view c = {});  // cambia {1}, {2} y {3}

}
