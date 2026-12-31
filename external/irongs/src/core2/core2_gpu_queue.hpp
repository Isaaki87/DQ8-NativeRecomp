// SPDX-License-Identifier: Apache-2.0
// Anadido por DQ8 Native Recomp (2026-12-27). No procede de IronGS.
//
// Graba las ordenes de la GPU en su propio hilo. Es un GsDevice que envuelve a otro, el mismo para las tres API: lo que solo
// escribe (dibujar, subir, descodificar, copiar) se anota en una cola con una copia de sus datos y lo ejecuta el hilo; lo que
// devuelve algo espera antes a que la cola se vacie y se ejecuta en el hilo que llama. El dispositivo de dentro recibe las mismas
// llamadas, en el mismo orden y nunca desde dos hilos a la vez: el resultado es el mismo.
//
// Un solo hilo llama a esta clase. Los identificadores de imagen que entrega son suyos; el hilo los traduce a los de dentro.
// Un fallo en una orden diferida se devuelve en la siguiente llamada, y desde entonces no se ejecuta nada mas.
#pragma once

#include <array>
#include <atomic>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "gs_device.hpp"

namespace coregs::core2 {

class QueuedDevice final : public GsDevice {
public:
    explicit QueuedDevice(GsDevice &inner);
    ~QueuedDevice() override;
    QueuedDevice(const QueuedDevice &) = delete;
    QueuedDevice &operator=(const QueuedDevice &) = delete;

    // Vuelve cuando todo lo anotado se ha ejecutado. Antes de que nadie mas toque el dispositivo o su cola.
    void Drain() const;

    bool Ready() const override { return ready_; }
    bool PrepareShaders(const ShaderProgress &progress, std::string &error) override;
    bool ReadyShaders(const ShaderProgress &progress, const std::atomic<bool> &stop, std::string &error) override;
    ShaderGuardState ShaderGuard() const override;
    bool Integrated() const override { return inner_.Integrated(); }
    std::uint64_t LocalBudget() const override;
    bool EffectPassSkipped() const override { return inner_.EffectPassSkipped(); }
    RasterScale Scale() const override { return inner_.Scale(); }
    std::uint32_t MaxNativeSide() const override { return maxNativeSide_; }
    ImageId CreateImage(std::uint32_t nativeWidth, std::uint32_t nativeHeight, bool scaled, std::string &error) override;
    bool GrowImage(ImageId id, std::uint32_t nativeWidth, std::uint32_t nativeHeight, std::string &error) override;
    void DestroyImage(ImageId id) override;
    void ImageSize(ImageId id, std::uint32_t &nativeWidth, std::uint32_t &nativeHeight) const override;
    bool CopyShifted(ImageId from, ImageId to, std::int32_t dx, std::int32_t dy, std::string &error) override;
    bool CopyImage(ImageId from, ImageId to, std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1, std::string &error) override;
    bool AllocateAtlas(std::uint32_t width, std::uint32_t height, std::uint32_t &x, std::uint32_t &y) override;
    void ResetAtlas() override;
    bool UploadAtlas(std::uint32_t x, std::uint32_t y, std::uint32_t width, std::uint32_t height, const std::uint32_t *texels, std::string &error) override;
    bool UploadImage(ImageId id, std::uint32_t width, std::uint32_t height, const std::uint32_t *texels, std::string &error) override;
    bool Draw(const DrawBatch &batch, std::string &error) override;
    bool UploadGlm(const std::uint8_t *memory, const std::vector<std::pair<std::uint32_t, std::uint32_t>> &ranges, std::string &error) override;
    bool DecodeTexture(ImageId id, std::uint32_t bp, std::uint32_t bw, std::uint32_t psm, std::uint32_t width, std::uint32_t height, const std::uint32_t *palette, std::string &error, std::uint32_t originX, std::uint32_t originY) override;
    void SetDecodeWindow(const std::uint8_t *memory, std::uint32_t firstPage, std::uint32_t pageCount) override;
    bool ProfileStart(std::string &error) override;
    bool ProfileReport(std::string &error) override;
    bool DecodeTextureGpuClut(ImageId id, std::uint32_t bp, std::uint32_t bw, std::uint32_t psm, std::uint32_t width, std::uint32_t height, const GpuPalette &palette, std::string &error, std::uint32_t originX, std::uint32_t originY) override;
    bool ClutFromTarget(ImageId target, const ClutTargetLoad &load, std::string &error) override;
    bool PaletteRowFromGpuClut(ImageId palettes, std::uint32_t row, std::uint32_t psm, const GpuPalette &palette, std::string &error) override;
    bool WriteClut(std::uint32_t first, std::uint32_t count, const std::uint16_t *halfwords, std::string &error) override;
    bool ReadClut(std::uint16_t halfwords[512], std::string &error) override;
    bool MaterializeTarget(ImageId id, std::uint32_t psm, std::uint32_t tbp, std::uint32_t tbw, std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1, bool fullWord, std::string &error) override;
    bool Patch(ImageId id, std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1, const std::vector<std::uint32_t> &words, std::uint32_t mask, std::string &error) override;
    bool PatchFromGlm(ImageId id, std::uint32_t bp, std::uint32_t bw, std::uint32_t psm, std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1, std::uint32_t mask, std::string &error) override;
    bool Reduce(ImageId id, std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1, std::vector<std::uint32_t> &words, std::string &error) override;
    bool ReduceMany(const std::vector<ReduceRequest> &requests, std::vector<std::vector<std::uint32_t>> &words, std::string &error) override;
    bool ReduceLater(ImageId id, std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1, std::uint32_t &ticket, std::string &error) override;
    bool StoreLater(std::uint32_t slot, ImageId id, std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1, std::string &error) override;
    bool TakeStore(std::uint32_t slot, std::vector<std::uint32_t> &words, std::string &error) override;
    bool TakeReduced(std::uint32_t ticket, std::vector<std::uint32_t> &words, std::string &error) override;
    bool Tone(ImageId id, std::uint32_t nativeWidth, std::uint32_t nativeHeight, const std::uint32_t palette[256], std::string &error) override;
    bool Compose(const std::uint32_t words[28], ImageId sourceA, ImageId sourceB, std::uint32_t outWidth, std::uint32_t outHeight, std::string &error) override;
    std::uint64_t DisplayImage() const override;
    bool Deinterlace(const gpu::GpuDrawer::DeinterlaceStep &step, std::string &error) override;
    bool Fxaa(std::uint32_t width, std::uint32_t height, std::string &error) override;
    bool PresentScale(bool fromFxaa, std::uint32_t width, std::uint32_t height, std::uint32_t outWidth, std::uint32_t outHeight, float sharpness, std::uint32_t picture, std::string &error) override;
    bool OverlaySprites(ImageId words, std::uint32_t tilesAcross, std::string &error) override;
    std::uint64_t PresentImage() const override;
    std::uint64_t FxaaImage() const override;
    bool ReadDisplay(std::uint32_t width, std::uint32_t height, std::vector<std::uint32_t> &pixels, std::string &error, bool presentScaled, bool fxaa) override;
    bool ReadImage(ImageId id, std::uint32_t width, std::uint32_t height, std::vector<std::uint32_t> &words, std::string &error) override;
    bool Submit(bool wait, std::string &error) override;
    std::uint32_t SubmitEvery() const override { return submitEvery_; }
    std::uint32_t SubmitAfterWait() const override { return submitAfterWait_; }
    const Core2GpuStats &Stats() const override;
    std::string BarrierReport() const override;

private:
    enum class Op : std::uint8_t {
        CreateImage, GrowImage, DestroyImage, CopyShifted, CopyImage, UploadImage, Draw, UploadGlm, DecodeTexture, SetDecodeWindow,
        DecodeTextureGpuClut, ClutFromTarget, PaletteRowFromGpuClut, WriteClut, MaterializeTarget, Patch, PatchFromGlm, StoreLater, Tone, Submit
    };
    // Una orden con sus datos. Se reutilizan: en marcha no se reserva memoria.
    struct Command {
        Op op = Op::Submit;
        bool flag = false;
        ImageId image = kNoImage, other = kNoImage;
        std::array<std::uint32_t, 10> u{};
        GpuPalette palette;
        ClutTargetLoad load;
        std::vector<std::uint32_t> words;
        std::vector<std::pair<std::uint32_t, std::uint32_t>> ranges;
        std::unique_ptr<DrawBatch> batch;
        std::vector<gpu::GpuVertex> vertices;
        std::vector<gpu::GpuDraw> draws;
        std::vector<exact::Setup> setups;
        std::vector<std::int32_t> rows;
    };
    static constexpr std::uint32_t kCommands = 256;  // potencia de dos
    static constexpr std::uint32_t kWake = 8;        // ordenes pendientes que despiertan al hilo; menos, esperan al envio o a la siguiente espera
    static constexpr std::uint32_t kGlmBytes = 4u << 20, kPageBytes = 8192;

    Command &Next(Op op);
    bool Push(std::string &error, bool wake = false);
    bool Broken(std::string &error) const;
    void Wake() const;
    void WaitFor(std::uint32_t done) const;
    void Run();
    bool Execute(Command &c, std::string &error);
    ImageId Inside(ImageId id) const { return id < 0 ? kNoImage : inside_[static_cast<std::size_t>(id)]; }

    GsDevice &inner_;
    const bool ready_;
    const std::uint32_t maxNativeSide_, submitEvery_, submitAfterWait_;
    std::vector<Command> commands_{kCommands};
    std::vector<ImageId> free_;       // identificadores libres; solo el que llama
    ImageId nextImage_ = 0;
    std::vector<ImageId> inside_;     // del hilo, o del que llama con la cola vacia
    std::vector<std::uint8_t> glm_;   // del hilo: copia de los bytes de memoria GS que cada orden sube
    std::string error_;               // la escribe el hilo antes de `failed_`

    alignas(64) std::atomic<std::uint32_t> pushed_{0};
    alignas(64) std::atomic<std::uint32_t> done_{0};
    mutable std::atomic<bool> asleep_{false};    // el hilo espera ordenes
    mutable std::atomic<bool> waiting_{false};   // el que llama espera a que se ejecuten
    std::atomic<bool> failed_{false}, stop_{false};
    std::thread thread_;
};

}  // namespace coregs::core2
