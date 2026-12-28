// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Graba el tráfico GS del runtime en un fichero GSSTREAM v2, el formato que ya leen las herramientas de IronGS.
// Contiene datos del juego: los ficheros se quedan en cache/ y captures/, nunca en Git (docs/TRAZAS_M0.md).
#pragma once
#include "ps2/gs_observer.hpp"

#include <cstdint>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

namespace alchemy::trace {

// Paquetes GIF que reconstruyen en otro GS la memoria, la paleta y los registros del GS del runtime.
std::vector<std::uint64_t> gs_snapshot();
// Los registros privilegiados que programa la BIOS con SetGsCrt; vacío si el modo no se conoce.
std::map<std::uint32_t, std::uint64_t> crt_registers(std::uint32_t interlace, std::uint32_t mode, std::uint32_t field);

class GsTrace final : public ps2::gs::Observer {
public:
    // Graba `count` VBlanks a partir del VBlank `first`. Con first 0, desde el encendido. Si no, la traza empieza
    // con una instantánea de la memoria y los registros del GS, tomada en el primer VBlank sin paquetes GIF a medias.
    GsTrace(std::string path, std::uint64_t first, std::uint64_t count);
    ~GsTrace() override;
    GsTrace(const GsTrace &) = delete;
    GsTrace &operator=(const GsTrace &) = delete;
    // Empieza en el siguiente VBlank, sea cual sea.
    void start_at_next() { immediate_ = true; }

    void gif(int path, const std::uint8_t *data, std::size_t bytes) override;
    void privileged(std::uint32_t address, std::uint64_t value) override;
    void set_crt(std::uint32_t interlace, std::uint32_t mode, std::uint32_t field) override;
    void vblank(bool odd_field) override;
    bool read_image(std::uint8_t *data, std::uint32_t qwords) override;
    // Los registros privilegiados no se pueden leer del runtime: viajan con el estado guardado.
    void save(std::vector<std::uint8_t> &out) override;
    void load(const std::vector<std::uint8_t> &data) override;

    bool finished() const { return state_ == State::done; }
    bool failed() const { return failed_; }
    std::uint64_t recorded() const { return recorded_; }
    std::uint64_t bytes() const { return bytes_; }
    std::uint64_t started_at() const { return started_at_; }
    // FNV-1a de 64 bits de la memoria GS del runtime en la instantánea (0 si la traza va desde el encendido).
    std::uint64_t snapshot_hash() const { return snapshot_hash_; }

private:
    enum class State { waiting, recording, done };
    void open(std::uint64_t first_frame);
    void record(std::uint16_t type, const void *head, std::size_t head_bytes, const void *data = nullptr, std::size_t data_bytes = 0, std::uint16_t flags = 0);
    void snapshot();
    void close();

    std::string path_;
    std::uint64_t first_, count_, recorded_ = 0, bytes_ = 0, sequence_ = 0, started_at_ = 0, snapshot_hash_ = 0;
    std::uint64_t fifo_request_ = 0;
    std::map<std::uint32_t, std::uint64_t> privileged_;  // último valor de cada registro desde el encendido
    std::FILE *file_ = nullptr;
    State state_ = State::waiting;
    bool failed_ = false, immediate_ = false;
};

}
