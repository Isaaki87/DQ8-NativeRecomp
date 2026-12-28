// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Descodificador de lo que usan las cinemáticas: MPEG-2 (ISO/IEC 13818-2) progresivo, 4:2:0 e imágenes completas. Usa la misma transformada
// y las mismas tablas que la IPU del runtime, así que da exactamente las imágenes que ve el juego.
#pragma once
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace alchemy::zing {

struct Picture {
    int width = 0, height = 0;
    std::vector<std::uint8_t> y, cb, cr;  // cb y cr, a la mitad en los dos sentidos
};

class Mpeg2 {
public:
    explicit Mpeg2(std::vector<std::uint8_t> stream);  // lanza si no es del tipo esperado
    int width() const { return width_; }
    int height() const { return height_; }
    std::uint32_t pictures() const { return static_cast<std::uint32_t>(count_); }
    int rate_code() const { return rate_; }  // 3: 25 por segundo
    void seek(std::uint32_t picture);  // en orden de presentación
    std::uint32_t picture_at(std::size_t byte) const;  // cuántas imágenes empiezan antes de ese byte
    std::size_t bytes() const { return stream_.size(); }
    std::shared_ptr<const Picture> next();  // nada al acabar

private:
    struct Group { std::size_t at; std::uint32_t first; };
    struct Unit;
    std::shared_ptr<Picture> decode(std::size_t begin, std::size_t end);
    std::shared_ptr<const Picture> step();
    void header(std::size_t at);
    std::vector<std::uint8_t> stream_;
    std::vector<Group> groups_;
    std::vector<std::size_t> starts_;  // todos los códigos de comienzo
    int width_ = 0, height_ = 0, rate_ = 0;
    std::size_t count_ = 0, cursor_ = 0;
    std::uint32_t position_ = 0;  // de la próxima imagen que saldrá
    bool flushed_ = false;
    std::uint8_t intra_[64], inter_[64];
    std::shared_ptr<const Picture> before_, after_;  // referencias; `after_` está pendiente de salir
};

// RGB entrelazado de 8 bits con la matriz de la IPU. `smooth`: color interpolado, como conviene al restaurar; si no, repetido, como la consola.
void to_rgb(const Picture &p, bool smooth, std::vector<std::uint8_t> &rgb);

}
