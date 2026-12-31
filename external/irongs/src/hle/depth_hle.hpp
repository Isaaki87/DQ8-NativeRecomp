// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// DepthHLE: contesta en la CPU las lecturas pequeñas del búfer de profundidad (LOCAL->HOST) con las que un juego pregunta si algo tapa
// un punto de la pantalla, sin esperar a la gráfica. El valor es el de la resolución original, sea cual sea la escala con la que se dibuja.
//
// Recibe los mismos paquetes GIF que el GS, en orden. Los interpreta una vez y los apunta; al llegar la lectura, cuando ya se sabe dónde es,
// dibuja solo esos píxeles con las reglas exactas de la referencia en CPU. Si no puede asegurar el resultado lo dice, y la lectura la tiene
// que contestar el camino normal. No conoce ni el juego ni la API gráfica, y no usa hilos propios: todo va en el del que llama.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <memory>

namespace coregs {
class RegisterFile;
}

namespace coregs::hle {

// Motivos para no contestar. 0: la respuesta es exacta.
enum Doubt : unsigned {
    kNoClear = 1,       // no se ha visto el borrado que hace irrelevante lo anterior
    kDrawnTexture = 2,  // una textura con descartes, o su paleta, la ha dibujado el propio juego y no se ha podido componer
    kShape = 4,         // la zona, o lo que se dibuja encima, tiene una forma que no se sabe repetir
    kFrameBits = 8,     // depende de lo que haya en el búfer de color
    kNoRequest = 16,    // no hay ninguna lectura pedida
    kHighByte = 32,     // el byte que acompaña a los 24 de profundidad no se borra con ellos, y no se sabe qué hay
};

struct DepthStats {
    std::uint64_t reads = 0, answered = 0;
    std::uint64_t no_clear = 0, drawn_texture = 0, other_shape = 0, frame_bits = 0, high_byte = 0;
    std::uint64_t batches = 0, drawn_batches = 0, prims = 0, holes = 0, composed = 0;  // holes: lecturas en que una textura con huecos toca la zona
    std::uint64_t forgotten = 0, peak_steps = 0, peak_bytes = 0, placed_bytes = 0;
    double parse_ms = 0, answer_ms = 0, worst_answer_ms = 0;
    double draw_ms = 0, place_ms = 0, compose_ms = 0;  // dentro de lo anterior: dibujar la zona, colocar texturas y componerlas
};

class DepthHle {
public:
    explicit DepthHle(bool ignore_holes = false);  // `ignore_holes`: control negativo, trata las texturas como si no tuvieran huecos
    ~DepthHle();
    void gif(int path, const void *data, std::size_t bytes);  // paquetes de quadwords enteros
    void reset();                                             // reinicio del GS (CSR.RESET)
    // Empieza, o vuelve a empezar, a mitad de una partida: basta con los registros del GS en ese punto. Nada de lo que haya en su memoria se da
    // por bueno hasta que el juego lo vuelva a subir, así que no hay que bajarla de la gráfica.
    void begin(const RegisterFile &registers);
    void rest();  // suelta lo apuntado. Sin lecturas pueden ser 64 MB, y devolverlos en begin() costaba 20-40 ms con el juego esperando
    // Contesta la última lectura pedida por el juego. Devuelve los motivos para no fiarse: con alguno, `out` no vale.
    unsigned answer(void *out, std::size_t bytes);
    const DepthStats &stats() const;
    void log(std::FILE *file);

private:
    struct Core;
    std::unique_ptr<Core> core_;
};

}  // namespace coregs::hle
