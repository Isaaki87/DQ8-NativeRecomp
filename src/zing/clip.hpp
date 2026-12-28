// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Bloques de vídeo restaurado: MP4 con H.264 (BT.709, 4:2:0). Usa Media Foundation, que viene con Windows: no hay códec que repartir.
#pragma once
#include <cstdint>
#include <filesystem>
#include <memory>
#include <vector>

namespace alchemy::zing {

class ClipWriter {
public:
    // quality: de 1 a 100. Lanza si el sistema no puede codificar.
    ClipWriter(const std::filesystem::path &path, int width, int height, int quality);
    ~ClipWriter();
    void add(const std::uint8_t *nv12);  // filas seguidas, sin relleno
    void finish();
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

class ClipReader {
public:
    explicit ClipReader(const std::filesystem::path &path);  // lanza si no se puede abrir
    ~ClipReader();
    int width() const;
    int height() const;
    bool next(std::vector<std::uint8_t> &nv12);  // no al acabar; lanza si está dañado
    void skip(std::uint32_t pictures);           // las siguientes se descodifican, pero no se traen
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// Conversión BT.709 limitada. `rgb`: 3 bytes por píxel; `rgba`: R en el byte bajo.
void rgb_to_nv12(const std::uint8_t *rgb, int width, int height, std::vector<std::uint8_t> &nv12);
void nv12_to_rgba(const std::uint8_t *nv12, int width, int height, std::uint32_t *rgba);
// Media por áreas hasta ese tamaño, en pares: la resolución que sobra se reparte en vez de saltarse píxeles. Si no es menor, no hace nada.
void reduce_nv12(std::vector<std::uint8_t> &nv12, int &width, int &height, int to_width, int to_height);

}
