// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Adventure Launcher: una ventana, un proceso. Las páginas están en app_*.cpp.
#pragma once
#include "gfx/window.hpp"
#include "launch/dq8_camera.hpp"
#include "launcher/builder.hpp"
#include "launcher/disc.hpp"
#include "launcher/language.hpp"
#include "launcher/music.hpp"
#include "launcher/saves.hpp"
#include "launcher/settings.hpp"
#include "launcher/ui.hpp"
#include "launcher/updates.hpp"
#include "launcher/zing_job.hpp"
#include "session/session.hpp"
#include "util/files.hpp"

#include <future>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace alchemy::launcher {

// «--opcion=valor» es lo mismo que «--opcion valor».
std::vector<std::string> split_options(const std::vector<std::string> &args);
int run(const std::vector<std::string> &args);
// `preparar`: lo mismo que «Recompilar juego», sin ventana, para otros lanzadores (docs/RECOMPLAUNCHER.md).
int prepare(const std::vector<std::string> &args);

struct Arguments {
    std::filesystem::path root;   // donde están temas/, external/ y tools/
    std::filesystem::path data;   // config/, partidas/ y actualizaciones/; por defecto, root
    std::filesystem::path script; // pruebas: pulsaciones y capturas
    std::filesystem::path iso;    // disco dado por quien llama; vacío, el de la configuración
    bool play = false;            // directo a la pantalla de título del juego, sin pasar por el menú
    std::string profile = "principal", theme;
    std::optional<Language> language;
    std::string updated;             // versión recién instalada
    std::vector<std::string> again;  // argumentos para volver a abrirse
    std::uint32_t width = 0, height = 0;  // fuerza ventana de ese tamaño
};

class App {
public:
    explicit App(Arguments a);
    ~App();
    int run();

private:
    enum class Stage { boot, menu, loading, playing, paused };

    // app.cpp
    bool open(std::string &error);
    void frame();
    void draw(double now);
    void input();
    void act(Nav nav);
    void character(char32_t c);
    void mouse(const gfx::Input &e);
    void boot();
    void main_menu();
    void fill_main(Page &p);
    Page &push(Page p);
    void pop();
    void refresh();                                   // rehace las opciones de lo que esté abierto
    void message(const std::string &title, std::vector<std::string> body);
    void ask(const std::string &title, std::vector<std::string> body, const std::string &yes, std::function<void()> go, const std::string &no = {});
    void note(const std::string &text);
    void quit() { running_ = false; }
    double now() const;
    Icons icons() const;
    void step_script();
    std::string describe();

    // app_options.cpp
    void options();
    void options_general();
    void options_graphics();
    void options_sound();
    void options_controls();
    void options_system();
    void diagnostics();
    // app_install.cpp
    bool prepared() const;                            // esta compilación lleva el juego traducido
    void enter_menu();
    void legal();
    void legal_info();
    std::string disc_reason() const;
    void use_disc(const std::filesystem::path &iso);
    void browse_disc();
    void build();
    void read_log();
    void restart();

    void change(const std::function<void()> &f);      // cambia, guarda y rehace
    void apply_display();
    void apply_language();
    void shortcuts();

    // app_play.cpp
    launch::LaunchConfig game_config() const;
    void order(session::Order o);                     // la manda cuando la sesión pueda atenderla; la primera la crea
    void tick_game();
    bool preparing(Progress &g);
    void answered(const session::Reply &r);
    void reopen(const std::string &why);
    void end_game();                                  // espera a que la sesión termine de guardar
    void play_title();                                // la primera pantalla del juego, con sus propios menús
    void begin(session::Order o);                     // cubre el juego mientras se prepara
    void pause_menu();
    void leave(bool to_menu);
    void records();
    void cheats();                                    // app_whack.cpp
    void cheats_editor();
    void whack(const std::string &text);
    void whack_number(const std::string &label, const std::string &key, const std::string &limits);
    void overlay(double at);
    // app_movies.cpp
    void options_movies();
    void prepare_movies();
    void zing_page();
    void zing(ZingJob::Kind kind, std::vector<std::string> args);
    void pack(bool out);
    std::filesystem::path zing_exe() const;
    // app_updates.cpp
    void check_updates();
    void updates();
    void swap_program(bool back);
    void credits();
    std::filesystem::path updates_dir() const { return args_.data / "actualizaciones"; }
    void new_adventure();
    void type_name();
    void continue_last();
    void load_page();
    void save_page();
    void load_entry(const SaveEntry &e);
    void start_entry(const SaveEntry &e);
    void read_saves();
    Item save_item(const SaveEntry &e);
    std::string moment(std::int64_t when) const;
    void play_input();
    int camera() const;
    void back_to_game(bool talk);
    std::optional<launch::Graphics> new_graphics() const;  // los que harían falta si no son los que hay en marcha
    void apply_graphics(launch::Graphics g, std::function<void()> then);
    void pause_now() { if (stage_ == Stage::playing) control_->ask_pause(); }
    bool in_game() const { return stage_ == Stage::paused; }
    std::filesystem::path profile_dir() const { return args_.data / "partidas" / util::from_utf8(args_.profile); }

    std::filesystem::path config_file() const { return args_.data / "config" / "launcher.conf"; }
    std::filesystem::path disc_file() const;

    Arguments args_;
    std::vector<std::string> notes_;
    Settings settings_;
    Theme theme_;
    gfx::Window window_;
    Canvas canvas_;
    Ui ui_;
    Music music_;
    Picture logo_;
    std::vector<std::unique_ptr<Page>> pages_, closed_;  // closed_: se borran al acabar el fotograma
    Stage stage_ = Stage::boot;
    bool running_ = true;
    int exit_ = 0;
    double turns_ = 0, last_ = 0, boot_at_ = 0, menu_at_ = 0;
    std::uint64_t next_frame_ = 0;
    Text boot_text_ = Text::boot_install;

    std::future<DiscCheck> disc_check_;
    DiscCheck disc_ = DiscCheck::missing;

    Places places_;
    Builder builder_;
    ZingJob zing_;
    Updater updater_;
    unsigned build_seen_ = 0, zing_seen_ = 0, updates_seen_ = 0;
    bool legal_ticked_ = false;

    // Partida
    std::unique_ptr<session::Control> control_;
    launch::LaunchConfig config_;
    session::Result result_;
    std::thread game_thread_;
    std::optional<session::Order> waiting_;
    std::function<void()> then_;            // lo que se iba a hacer cuando hubo que rehacer los gráficos
    launch::Graphics wanted_;
    std::optional<save::Identity> identity_;
    session::Game game_;
    Saves saves_;
    std::vector<SaveEntry> entries_;
    std::map<std::string, Picture> pictures_;
    enum class After { nothing, quit, menu } after_save_ = After::nothing;
    bool asked_close_ = false, from_pause_ = false;
    std::string script_file_, name_, notice_, whack_error_;
    double cover_end_ = 0, welcome_until_ = 0, overlay_at_ = 0;
    double notice_at_ = 0, cover_at_ = 0, shaders_at_ = 0, start_down_ = 0, fps_at_ = 0;
    std::uint64_t fps_from_ = 0;
    std::string fps_text_;
    bool start_held_ = false, start_used_ = false, upper_ = true;
    std::uint16_t rumble_ = 0;

    // Mando
    std::uint16_t held_ = 0;
    double repeat_at_ = 0, brand_at_ = 0;
    gfx::PadBrand brand_ = gfx::PadBrand::none;
    bool pad_last_ = false;

    // Guion de pruebas
    std::vector<std::string> script_;
    std::size_t script_at_ = 0;
    double script_wait_ = 0, script_limit_ = 0;
};

}
