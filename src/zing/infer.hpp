// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
// Los dos modelos de ZING con ONNX Runtime: DirectML en cualquier GPU con DirectX 12 (AMD, Intel o NVIDIA) o la CPU. Los mismos pesos y las
// mismas cuentas en todas. Las bibliotecas se cargan solo aquí: ni el juego ni quien importe un paquete las necesita.
#pragma once
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace alchemy::zing {

struct Gpu {
    int index = -1;  // el orden de DXGI, que es el que entiende DirectML
    std::string name;
    std::uint64_t memory = 0;
    bool integrated = false;
    std::uint32_t luid_low = 0;
    std::int32_t luid_high = 0;
};
std::vector<Gpu> gpus();  // la de más rendimiento, la primera; sin emuladas

struct GpuState { double temperature = 0, power_percent = 0; };  // ceros si el controlador no lo dice
std::uint64_t free_memory(const Gpu &gpu);  // lo que Windows deja usar todavía a este proceso
GpuState gpu_state(const Gpu &gpu);  // la misma vía que el Administrador de tareas: no pide permisos ni cambia nada

using Rgb = std::vector<std::uint8_t>;

class Engine {
public:
    // `folder`: onnxruntime.dll, DirectML.dll y los modelos. Sin `gpu`, con la CPU y `threads` hilos.
    Engine(const std::filesystem::path &folder, const Gpu *gpu, int threads, bool interpolate);
    ~Engine();
    std::string model() const;  // nombre y huella de los modelos, para el índice
    void output(int width, int height);
    void reset();  // corte de plano o comienzo: olvida las imágenes anteriores
    // La restaurada de `now`. Hay que llamar en orden: usa lo aprendido de las anteriores.
    void restore(const Rgb &before, const Rgb &now, const Rgb &after, Rgb &out);
    // La imagen que habría en el instante t, entre 0 y 1, de dos ya restauradas.
    void between(const Rgb &a, const Rgb &b, float t, Rgb &out);
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}
