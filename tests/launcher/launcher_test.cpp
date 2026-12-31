// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Lanzador sin ventana ni datos del juego: idiomas, textos, configuración, tema y reconocimiento del disco.
#include "launcher/app.hpp"
#include "launcher/disc.hpp"
#include "launcher/language.hpp"
#include "launcher/process.hpp"
#include "launcher/settings.hpp"
#include "launcher/updates.hpp"
#include "launcher/version.hpp"
#include "launcher/theme.hpp"
#include "text/outline_font.hpp"
#include "util/files.hpp"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <regex>
#include <set>

using namespace alchemy;
using namespace alchemy::launcher;
#define NOMINMAX
#include <windows.h>

namespace {
int failures = 0;
void check(bool ok, const char *what) { if (!ok) std::printf("FALLO: %s\n", what), ++failures; }
void write(const std::filesystem::path &p, const std::string &s) { std::filesystem::create_directories(p.parent_path()); std::ofstream(p, std::ios::binary) << s; }

void languages(const std::filesystem::path &root, bool inject) {
    check(language_from("es-MX") == Language::spanish && language_from("fr-CA") == Language::french && language_from("de") == Language::german && language_from("it-CH") == Language::italian, "variantes regionales");
    check(language_from("en-US") == Language::english && language_from("ja-JP") == Language::english && language_from("pt-BR") == Language::english && language_from("") == Language::english, "otros idiomas, en ingles");
    check(language_from("est") == Language::english && language_from("ita") == Language::english, "codigos de tres letras");
    const auto file = util::read_file(root / "external/charis-sil/CharisSIL-Regular.ttf", 32u << 20);
    const text::OutlineFont font(file);
    for (int t = 0; t < static_cast<int>(Text::count); ++t)
        for (int l = 0; l < kLanguages; ++l) {
            const std::string s = tr(static_cast<Text>(t), static_cast<Language>(l)), es = tr(static_cast<Text>(t), Language::spanish);
            if (s.empty()) std::printf("texto %d vacio en %s\n", t, language_code(static_cast<Language>(l))), ++failures;
            for (const char *mark : {"{1}", "{2}", "{3}"}) if ((s.find(mark) == std::string::npos) != (es.find(mark) == std::string::npos)) std::printf("texto %d: %s distinto en %s\n", t, mark, language_code(static_cast<Language>(l))), ++failures;
            for (std::size_t i = 0; i < s.size();) {  // todo lo que se escribe está en la fuente
                const auto b = [&](std::size_t k) { return static_cast<unsigned char>(s[k]); };
                char32_t c = b(i);
                if (c < 0x80) ++i;
                else if (c < 0xE0) c = (c & 31) << 6 | (b(i + 1) & 63), i += 2;
                else c = (c & 15) << 12 | (b(i + 1) & 63) << 6 | (b(i + 2) & 63), i += 3;
                if (c > 32 && font.advance(c) <= 0) std::printf("texto %d: la fuente no tiene U+%04X\n", t, static_cast<unsigned>(c)), ++failures;
            }
        }
    set_language(Language::italian);
    check(tr(Text::version, "9.9") == "Versione 9.9, sperimentale", "sustitucion");
    check(std::strcmp(tr(Text::m_quit), inject ? "Salir" : "Esci") == 0, "idioma en uso");
    std::set<int> console;
    for (int l = 0; l < kLanguages; ++l) console.insert(console_language(static_cast<Language>(l)));
    check(console == std::set<int>{1, 2, 3, 4, 5} && console_language(Language::spanish) == 3 && console_language(Language::english) == 1, "idioma de la consola");
}

void settings(const std::filesystem::path &dir) {
    std::vector<std::string> notes;
    Settings s = Settings::load(dir / "nada.conf", notes);
    check(s == Settings{} && notes.empty() && s.fps == 60 && s.hd_text && !s.enhanced && !s.on_battery && s.background == 0 && !s.language && !s.camera_x && !s.camera_y && !s.camera_chosen, "de fabrica");
    s.language = Language::french, s.enhanced = true, s.fps = 40, s.display = Display::window, s.output = 1440, s.wide = false, s.api = launch::GpuApi::d3d12, s.scale = 2, s.filter = launch::Filter::fsr1, s.vsync = false, s.volume = 35;
    s.movies = 2160, s.movies_fps = 60, s.background = 3, s.on_battery = true, s.icons = IconChoice::nintendo, s.classic_start = true, s.show_fps = true, s.welcomed = true, s.camera_y = true, s.camera_chosen = true, s.iso = "D:/Juegos/Dragón Quest = VIII.iso";
    s.save(dir / "a.conf");
    check(Settings::load(dir / "a.conf", notes) == s && notes.empty(), "guardar y leer");
    write(dir / "b.conf", "\xEF\xBB\xBF# comentario\r\nfps = 144\r\nescala=3\nvolumen = mucho\nvolumen = 900\nvsync = quiza\napi = glide\ntema = ../../otro\nbasura\nmodo_mejorado = si\n");
    const Settings b = Settings::load(dir / "b.conf", notes);
    Settings want;
    want.enhanced = true;
    check(b == want && notes.size() >= 4, "valores estropeados: los de fabrica, y se dice");
}

void themes(const std::filesystem::path &root, const std::filesystem::path &dir) {
    std::vector<std::string> notes;
    const Theme a = load_theme(root, "aventura", notes), p = load_theme(root, "pergamino", notes);
    check(notes.empty(), "los dos temas se entienden enteros");
    check(a.logo.filename() == "logo.png" && a.cycle == 120 && p.logo.empty() && p.background.empty(), "recursos de cada tema");
    write(dir / "temas/roto/tema.conf", "oro = dorado\nfondo_ciclo = 0\ninventado = 1\ntexto = #FF000080\n");
    const Theme r = load_theme(dir, "roto", notes);
    check(notes.size() == 3 && r.cycle == 120 && r.text.r == 1 && r.text.g == 0 && r.text.a > 0.49f && r.text.a < 0.51f, "tema con errores");
    std::vector<std::uint32_t> map;
    int w = 0, h = 0;
    own_map(map, w, h);
    double join = 0, inside = 0;
    for (int y = 0; y < h; ++y) {
        const auto g = [&](int x) { return static_cast<int>(map[static_cast<std::size_t>(y) * w + x] >> 8 & 255); };
        join += std::abs(g(0) - g(w - 1)), inside += std::abs(g(700) - g(699));
    }
    check(join < inside * 2, "mapa propio continuo a lo ancho");
}

void disc(const std::filesystem::path &dir) {
    check(check_disc(dir / "no.iso") == DiscCheck::missing && check_disc({}) == DiscCheck::missing, "sin disco");
    write(dir / "iso/vacio.iso", "");
    check(check_disc(dir / "iso/vacio.iso") == DiscCheck::unreadable, "fichero vacio");
    write(dir / "iso/otro.iso", std::string(200000, 'x'));
    check(check_disc(dir / "iso/otro.iso") == DiscCheck::not_a_game, "no es un disco");
    // Un disco mínimo: descriptor, raíz y SYSTEM.CNF.
    const auto fake = [&](const char *name, const std::string &cnf) {
        std::string b(2048 * 24, '\0');
        const auto put = [&](std::size_t at, std::uint32_t v) { std::memcpy(b.data() + at, &v, 4); };
        std::memcpy(b.data() + 16 * 2048 + 1, "CD001", 5), put(16 * 2048 + 158, 20), put(16 * 2048 + 166, 2048);
        const std::string file = "SYSTEM.CNF;1";
        const std::size_t r = 20 * 2048;
        b[r] = static_cast<char>(34 + file.size()), put(r + 2, 21), put(r + 10, static_cast<std::uint32_t>(cnf.size())), b[r + 32] = static_cast<char>(file.size());
        std::memcpy(b.data() + r + 33, file.data(), file.size()), std::memcpy(b.data() + 21 * 2048, cnf.data(), cnf.size());
        write(dir / "iso" / name, b);
        return check_disc(dir / "iso" / name);
    };
    check(fake("usa.iso", "BOOT2 = cdrom0:\\SLUS_212.07;1") == DiscCheck::other_region, "edicion americana");
    check(fake("ajeno.iso", "BOOT2 = cdrom0:\\SLES_111.11;1") == DiscCheck::other_game, "otro juego");
    check(fake("roto.iso", "BOOT2 = cdrom0:\\SLES_539.74;1") == DiscCheck::damaged, "PAL incompleta");
    check(find_disc(dir / "ninguna").empty() && !find_disc(dir / "iso").empty(), "busqueda en la carpeta");
}

std::string slurp(const std::filesystem::path &f) { std::ifstream i(f, std::ios::binary); return {std::istreambuf_iterator<char>(i), {}}; }

void updates(const std::filesystem::path &dir) {
    check(compare_versions("v0.0.2", "0.0.1") > 0 && compare_versions("0.0.10", "0.0.9") > 0 && compare_versions("0.0.1", "v0.0.1") == 0 && compare_versions("0.1.0-beta", "0.1.0") < 0, "orden de versiones");
    const std::string hash(64, 'a'), good = "{\"tag_name\":\"v0.0.2\",\"draft\":false,\"id\":12,\"body\":\"Ma\\u00f1ana\\ncompatibilidad: modulo=abc runtime=def\\r\\nfin\",\"assets\":[{\"name\":\"notas.txt\"},{\"name\":\"a.zip\",\"size\":77,\"digest\":\"sha256:" + hash + "\",\"browser_download_url\":\"https://ejemplo.test/a.zip\"}]}";
    const Release r = parse_release(good);
    check(r.version == "0.0.2" && r.notes == "Mañana\nfin" && r.module == "abc" && r.runtime == "def" && r.bytes == 77 && r.sha256 == hash && r.address == "https://ejemplo.test/a.zip", "publicacion leida");
    const auto refuses = [](std::string t) { try { (void)parse_release(t); return false; } catch (const std::exception &) { return true; } };
    const auto without = [&](const std::string &a, const std::string &b) { std::string t = good; return t.replace(t.find(a), a.size(), b); };
    check(refuses("") && refuses("{") && refuses("[]") && refuses(good + "x") && refuses(without("sha256:", "md5:")) && refuses(without("v0.0.2", "../../x")) && refuses(std::string(500, '[')), "publicaciones que no valen");

    const auto other = [&](const std::string &v) { return without("v0.0.2", v); };
    std::string draft = other("v0.0.9");
    draft.replace(draft.find("\"draft\":false"), 13, "\"draft\":true");
    check(parse_release("[" + other("v0.0.1") + "," + other("v0.0.3") + ",{\"tag_name\":\"v0.0.8\",\"assets\":[]}," + good + "," + draft + "]").version == "0.0.3", "lista: la mas alta, sin borradores ni publicaciones vacias");
    check(refuses("[{\"tag_name\":\"v0.0.8\",\"assets\":[]}]"), "lista sin ningun paquete");
    {
        std::vector<std::string> n;
        write(dir / "vacia.conf", "versiones = \n");
        const Settings s = Settings::load(dir / "vacia.conf", n);
        check(s.releases == kReleases, "sin direccion, la oficial");
        s.save(dir / "vacia.conf");
        check(slurp(dir / "vacia.conf").find("github") == std::string::npos, "la oficial no se escribe");
    }

    const auto root = dir / "programa", up = root / "actualizaciones", fresh = up / "nueva";
    const auto lay = [&] {
        std::filesystem::remove_all(root);
        write(root / "DQ8 Native Recomp.exe", "viejo"), write(root / "kit/kit.txt", "viejo"), write(root / "kit/solo_viejo", "x"), write(root / "partidas/principal/tarjeta.ps2", "mia"), write(root / "config/launcher.conf", "mia");
        write(fresh / "DQ8 Native Recomp.exe", "nuevo"), write(fresh / "kit/kit.txt", "nuevo"), write(fresh / "extra/a", "nuevo"), write(fresh / "Partidas/principal/tarjeta.ps2", "ajena"), write(fresh / "config/launcher.conf", "ajena");
    };
    const auto is = [&](const char *what) { return slurp(root / "DQ8 Native Recomp.exe") == what && slurp(root / "kit/kit.txt") == what && slurp(root / "partidas/principal/tarjeta.ps2") == "mia" && slurp(root / "config/launcher.conf") == "mia"; };
    lay(), write(root / "temas/aventura/tema.conf", "viejo"), write(root / "temas/mio/tema.conf", "mio"), write(root / "temas/mio/img/logo.png", "mio"), write(root / "recursos/logo.png", "mio");
    write(fresh / "temas/aventura/tema.conf", "nuevo");
    apply_update(root, fresh, up, "0.0.2");
    check(is("nuevo") && !std::filesystem::exists(root / "kit/solo_viejo") && std::filesystem::exists(root / "extra/a"), "actualizacion puesta sin tocar lo del jugador");
    auto s = settle_update(root, up);
    check(s.fresh == "0.0.2" && !s.restored && !can_restore(up), "primer arranque de la nueva");
    check(slurp(root / "temas/mio/tema.conf") == "mio" && slurp(root / "temas/mio/img/logo.png") == "mio" && slurp(root / "temas/aventura/tema.conf") == "nuevo" && slurp(root / "recursos/logo.png") == "mio", "los temas y los recursos del jugador siguen tras actualizar");
    confirm_update(up);
    s = settle_update(root, up);
    check(s.fresh.empty() && !s.restored && can_restore(up) && is("nuevo"), "la nueva se queda");
    restore_previous(root, up);
    check(is("viejo") && std::filesystem::exists(root / "kit/solo_viejo") && !can_restore(up), "vuelta a la anterior a mano");

    lay(), write(up / "retirada/1/kit/kit.txt", "resto"), write(up / "retirada/1/DQ8 Native Recomp.exe", "resto");
    apply_update(root, fresh, up, "0.0.2"), write(up / "retirada/1/kit/kit.txt", "resto"), settle_update(root, up);  // arranca y no llega al menú
    s = settle_update(root, up);
    check(s.restored && is("viejo"), "la nueva no llego al menu: vuelve la anterior");
    s = settle_update(root, up);
    check(!s.restored && s.fresh.empty() && is("viejo"), "y no se repite");

    lay();  // cortada a mitad: la marca escrita, el kit ya cambiado y el ejecutable todavía no
    write(up / "estado.txt", "sustituyendo 0.0.2\n");
    std::filesystem::create_directories(up / "anterior"), std::filesystem::rename(root / "kit", up / "anterior/kit"), std::filesystem::rename(fresh / "kit", root / "kit");
    s = settle_update(root, up);
    check(s.restored && is("viejo"), "sustitucion cortada a mitad");

    lay();  // un fichero retenido impide cambiar el ejecutable
    {
        const HANDLE h = CreateFileW((root / "DQ8 Native Recomp.exe").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        bool threw = false;
        try { apply_update(root, fresh, up, "0.0.2"); } catch (const std::exception &) { threw = true; }
        CloseHandle(h);
        check(threw && is("viejo") && !can_restore(up), "fallo al sustituir: todo como estaba");
    }
}

// F12: las variables de compilador del equipo rompían la recompilación.
void environment() {
    for (const wchar_t *v : {L"LINK", L"LIB", L"INCLUDE", L"CPATH", L"CCC_OVERRIDE_OPTIONS", L"PYTHONHOME", L"ALCHEMY_PRUEBA"}) SetEnvironmentVariableW(v, L"ajeno");
    wchar_t system[MAX_PATH]{};
    GetSystemDirectoryW(system, MAX_PATH);
    std::string all;
    const int code = run_process({std::filesystem::path(system) / "cmd.exe", {"/c", "set"}, {}, {}, false}, [&](const std::string &l) { all += "\n" + l; }, std::atomic<bool>{false});
    check(code == 0 && all.find("\nALCHEMY_PRUEBA=ajeno") != std::string::npos, "el proceso hereda el entorno");
    for (const char *v : {"\nLINK=", "\nLIB=", "\nINCLUDE=", "\nCPATH=", "\nCCC_OVERRIDE_OPTIONS=", "\nPYTHONHOME="}) check(all.find(v) == std::string::npos, "pero no las variables de compilador");
}

// Lo que recomplauncher.json escribe en launcher.conf tiene que ser lo que lee Settings: ni claves ni valores inventados.
void managed_launch(const std::filesystem::path &root, const std::filesystem::path &dir) {
    SetEnvironmentVariableW(L"RECOMPLAUNCHER", nullptr), SetEnvironmentVariableW(L"RECOMPLAUNCHER_DATA", L"C:/ajena");
    check(!managed() && data_folder(dir) == dir, "sin RecompLauncher, los datos de siempre");
    SetEnvironmentVariableW(L"RECOMPLAUNCHER", L"1");
    check(managed() && data_folder(dir) == std::filesystem::path(L"C:/ajena"), "con el, su carpeta");
    SetEnvironmentVariableW(L"RECOMPLAUNCHER_DATA", nullptr);
    check(data_folder(dir) == dir, "sin carpeta dada, la de siempre");
    SetEnvironmentVariableW(L"RECOMPLAUNCHER", nullptr);
    check(split_options({"--iso=C:/a=b.iso", "--jugar", "--datos", "D:/x=y"}) == std::vector<std::string>{"--iso", "C:/a=b.iso", "--jugar", "--datos", "D:/x=y"}, "opciones con igual");

    const auto data = util::read_file(root / "recomplauncher.json", 1u << 20);
    const std::string json(data.begin(), data.end());
    const std::regex pair("\"(?:set|defaults)\": \\{\"([a-z0-9_]+)\": \"([^\"]*)\"\\}");
    int pairs = 0;
    for (std::sregex_iterator i(json.begin(), json.end(), pair), end; i != end; ++i, ++pairs) {
        const std::string line = (*i)[1].str() + " = " + (*i)[2].str();
        std::vector<std::string> notes;
        write(dir / "rl.conf", line + "\n");
        const Settings s = Settings::load(dir / "rl.conf", notes);
        s.save(dir / "rl2.conf");
        const auto back = util::read_file(dir / "rl2.conf", 1u << 20);
        if (!notes.empty() || ("\n" + std::string(back.begin(), back.end())).find("\n" + line + "\n") == std::string::npos) std::printf("recomplauncher.json: %s\n", line.c_str()), ++failures;
        if ((*i)[0].str().starts_with("\"defaults") && !(s == Settings{})) std::printf("recomplauncher.json: no es el valor de fabrica: %s\n", line.c_str()), ++failures;
    }
    check(pairs >= 50, "el manifiesto trae sus ajustes");
}
}

int main(int argc, char **argv) {
    if (argc < 3) return 2;
    const bool inject = argc > 3 && !std::strcmp(argv[3], "--inyectar");
    const std::filesystem::path root = argv[1], dir = argv[2];
    std::filesystem::remove_all(dir);
    languages(root, inject), settings(dir), themes(root, dir), disc(dir), updates(dir), environment(), managed_launch(root, dir);
    std::filesystem::remove_all(dir);
    std::printf("%s\n", failures ? "CON FALLOS" : "ok");
    return failures ? 1 : 0;
}
