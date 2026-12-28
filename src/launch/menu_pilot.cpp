// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
#include "launch/menu_pilot.hpp"

namespace alchemy::launch {
namespace {
constexpr std::uint32_t kHold = 3;        // campos con el botón pulsado
constexpr std::uint32_t kStep = 9;        // entre movimientos del cursor: el título atiende cada 2 o 3 campos
constexpr std::uint32_t kAccept = 40;     // entre confirmaciones
constexpr std::uint64_t kPatience = 2500; // 50 s de consola sin ningún cambio visible
}

std::uint16_t MenuPilot::press(std::uint16_t button, std::uint32_t wait) {
    held_ = button, release_at_ = now_ + kHold, ready_at_ = now_ + wait;
    return button;
}

std::uint16_t MenuPilot::move(int from, int to, std::uint16_t less, std::uint16_t more) { return press(to < from ? less : more, kStep); }

std::uint16_t MenuPilot::fail(std::string why) {
    status_ = Status::failed, message_ = std::move(why), held_ = 0;
    return 0;
}

std::uint16_t MenuPilot::tick(const dq8_pal::TitleView &view, std::uint64_t vblank) {
    now_ = vblank;
    if (status_ != Status::running) return 0;
    // Cualquier cambio de lo observado cuenta como avance.
    std::uint64_t signature = view.active() ? 1 : 0;
    const auto mix = [&](std::uint64_t v) { signature = signature * 1099511628211u ^ v; };
    if (view.active()) {
        mix(static_cast<std::uint64_t>(view.screen())), mix(static_cast<std::uint64_t>(view.selected_log()));
        for (const auto &w : {view.main_menu(), view.slot_window(), view.settings_window()})
            if (w) mix(static_cast<std::uint64_t>(w->open) | w->confirmed << 1 | w->rows << 2 | static_cast<std::uint64_t>(w->cursor) << 16);
        if (const auto k = view.keyboard()) mix(static_cast<std::uint64_t>(k->column | k->row << 8 | static_cast<int>(k->text.size()) << 16));
    }
    if (signature != signature_ || !progress_at_) signature_ = signature, progress_at_ = vblank;
    if (vblank - progress_at_ > kPatience) return fail("el juego no avanza desde hace demasiado tiempo; se devuelve el mando");
    if (vblank < release_at_) return held_;
    if (vblank < ready_at_) return 0;
    return decide(view);
}

std::uint16_t MenuPilot::type_name(const dq8_pal::TitleView &view) {
    const auto k = view.keyboard();
    if (!k) return 0;  // el teclado todavía se está abriendo
    if (goal_.name.compare(0, k->text.size(), k->text) != 0) return fail("el juego ha escrito una letra distinta de la pedida");
    if (k->text.size() == goal_.name.size()) {
        if (k->column != dq8_pal::kEndColumn || k->row != dq8_pal::kEndRow) return press(kStart, kStep);
        return press(kCross, kAccept);  // «End» y, después, «Yes» a guardar el diario
    }
    const auto key = dq8_pal::key_for(static_cast<std::uint8_t>(goal_.name[k->text.size()]), goal_.language);
    if (!key) return fail("el nombre tiene una letra que el juego no ofrece");
    // Las filas cortas acaban en la séptima columna: se cambia de fila desde la zona común.
    if (k->row != key->row) return k->column > 6 ? press(kLeft, kStep) : move(k->row, key->row, kUp, kDown);
    if (k->column != key->column) return move(k->column, key->column, kLeft, kRight);
    return press(kCross, kStep + 3);
}

std::uint16_t MenuPilot::decide(const dq8_pal::TitleView &view) {
    using dq8_pal::Screen;
    if (!view.active()) {
        if (!seen_title_) return 0;
        if (!log_confirmed_) return fail("el juego salio del titulo antes de lo previsto");
        status_ = Status::done, message_ = goal_.start == Start::new_game ? "partida creada" : "partida cargada";
        return 0;
    }
    seen_title_ = true;
    const int wanted_aspect = goal_.aspect == Aspect::wide_16_9 ? 1 : 0;
    switch (static_cast<Screen>(view.screen())) {
    case Screen::settings: {
        const auto w = view.settings_window();
        if (!w || !w->open) return 0;
        if (w->rows == 2) {  // Screen Size
            if (w->cursor != 1 && w->cursor != 2) return 0;
            if (goal_.aspect && w->cursor != wanted_aspect + 1) return move(w->cursor, wanted_aspect + 1, kUp, kDown);
            aspect_chosen_ = true;
            return press(kCross, kAccept);
        }
        if (w->rows == 4 && aspect_chosen_) return press(kCross, kAccept);  // Sound: se aceptan los valores del juego
        return 0;
    }
    case Screen::menu: {
        if (log_confirmed_) return 0;
        const auto w = view.main_menu();
        if (!w) return 0;  // el título todavía no ha creado su menú
        if (!w->open || w->cursor < 0) return press(kStart, 30);  // logotipos y presentación
        if (goal_.aspect && view.aspect() != wanted_aspect) {
            const std::string why = "el juego ha tomado la relacion de aspecto de una partida de la tarjeta, distinta de la pedida";
            if (goal_.start != Start::load_game) return fail(why + "; para otra, use un perfil nuevo o los ajustes del propio juego");
            message_ = why;
        }
        if (goal_.start == Start::title) {
            status_ = Status::done, message_ = "en el titulo";
            return 0;
        }
        const int option = goal_.start == Start::new_game ? 1 : 0;
        if (w->cursor != option) return move(w->cursor, option, kUp, kDown);
        return press(kCross, kAccept);
    }
    case Screen::new_game:
        if (goal_.start != Start::new_game) return fail("el juego ha abierto una partida nueva sin pedirla");
        return type_name(view);
    case Screen::load_game: {  // elegir ranura y diario, tanto para cargar como para crear
        if (goal_.start == Start::new_game && !name_checked_) {
            if (view.hero_name() != goal_.name) return fail("el juego no ha aceptado el nombre pedido");
            name_checked_ = true;
        }
        const auto slot = view.slot_window(), list = view.settings_window();
        if (list && list->open && list->rows == 5) {
            const int at = view.selected_log();
            if (list->confirmed) {
                if (at != goal_.log) return fail("el juego ha aceptado un diario distinto del pedido");
                log_confirmed_ = true;
                // Al crear, el juego guarda y espera una confirmación; al cargar no hay nada más que pulsar.
                return goal_.start == Start::new_game ? press(kCross, 60) : 0;
            }
            if (log_confirmed_ && goal_.start == Start::new_game) return press(kCross, 60);
            if (at < 0 || at >= 30) return 0;
            if (at / 5 != goal_.log / 5) return press(kRight, kAccept / 2);
            if (at != goal_.log) return move(at, goal_.log, kUp, kDown);
            // Al cargar, el juego no marca la lista como confirmada: lee la partida y sale del título. Mientras lee la
            // tarjeta ignora el botón, así que se repite en tanto la lista siga abierta con el diario pedido.
            if (goal_.start == Start::load_game) log_confirmed_ = true;
            return press(kCross, kAccept);
        }
        if (slot && slot->open && !slot->confirmed && slot->rows == 1) {
            if (slot->cursor != 0) return move(slot->cursor, 0, kUp, kDown);
            return press(kCross, kAccept);
        }
        return 0;
    }
    }
    return 0;
}

}
