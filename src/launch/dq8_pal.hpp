// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Lo único del proyecto que conoce direcciones del ejecutable PAL SLES_539.74. Todo es de solo lectura y vale
// exclusivamente para el SHA-256 indicado. Cómo se obtuvo cada dato: docs/LANZADOR_F2.md.
#pragma once
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace alchemy::launch::dq8_pal {

inline constexpr const char *kElfSha256 = "7e9dc0e8255bebb955c0c603cb3d22e962fc1454501d9ec58fdcce921e133a22";

enum class Screen { settings = 4, menu = 0, new_game = 1, load_game = 2 };

struct Window {
    bool open = false;
    bool confirmed = false;  // el juego ya aceptó la opción
    int rows = 0;
    int cursor = -1;
};
struct Keyboard {
    std::string text;  // letras aceptadas, en Latin-1
    int column = 0, row = 0;
};

// Vista del título a partir de una copia o de la RAM viva del EE (32 MB). Ningún método escribe.
// ¿Va el juego a medir la profundidad donde está el sol o la luna en la escena que acaba de mandar? 0x2364D0 apunta en cada escena su sitio en
// pantalla y, si cae dentro, 0x141D10 lee ahí el GS. Cuando la escena se manda solo está apuntado el de la anterior, así que se prevé con los dos
// últimos. Se mira desde otro hilo y sin tocar nada: vale como aviso, no como dato. Se pregunta una vez por escena.
class SkyRead {
public:
    bool coming(std::span<const std::uint8_t> ram);
private:
    std::int64_t x_ = 0, y_ = 0;
    bool known_ = false;
};

class TitleView {
public:
    explicit TitleView(std::span<const std::uint8_t> ram) : ram_(ram) {}
    bool active() const;  // el módulo del título está cargado
    bool in_game() const;  // hay otro módulo cargado: ni el arranque, que ya deja una partida de fábrica en memoria, ni el título
    int screen() const;
    int aspect() const;   // 0: 4:3, 1: 16:9
    std::string hero_name() const;
    int selected_log() const;  // 0 a 29
    std::int64_t play_fields() const;  // tiempo de juego, en campos de 1/50 s
    int area() const;          // zona del mapa; el juego no guarda su nombre
    std::optional<Window> settings_window() const;  // también es la lista de diarios
    std::optional<Window> main_menu() const;
    std::optional<Window> slot_window() const;
    std::optional<Keyboard> keyboard() const;

private:
    std::uint32_t u32(std::uint32_t at) const;
    std::uint16_t u16(std::uint32_t at) const;
    std::uint8_t u8(std::uint32_t at) const;
    std::optional<Window> window(std::uint32_t pointer) const;
    std::span<const std::uint8_t> ram_;
};

// Dónde pinta el juego sus vídeos de 512x448 en la imagen de 512x512: ampliados con filtro bilineal y corridos medio píxel a la derecha y
// cuatro líneas abajo (medido en docs/ZING.md).
inline constexpr double kMovieX = 0.5, kMovieY = 3.9375;

// Lo que dice un diario de la tarjeta sin abrir el juego: su fichero empieza por el mismo bloque que la memoria de la partida.
std::string to_utf8(const std::string &latin1);
struct LogInfo { std::string hero; int level = 0; std::int64_t fields = 0; bool wide = false; int area = 0; };
std::optional<LogInfo> read_log(std::span<const std::uint8_t> file);

inline constexpr int kMaxName = 8, kEndColumn = 15, kEndRow = 1;
struct Key { int column, row; };
// Tecla del teclado del juego para un carácter Latin-1; nada si el juego no lo ofrece.
// El teclado en español y en francés no es el de los otros tres idiomas: lleva la Õ y no la Ç. `language`, el de la consola; 0 es inglés.
std::optional<Key> key_for(std::uint8_t latin1, int language = 0);
// UTF-8 a los caracteres del juego. Nada si alguno no está en su teclado o la longitud no es de 1 a 8.
std::optional<std::string> encode_name(const std::string &utf8, int language = 0);

}
