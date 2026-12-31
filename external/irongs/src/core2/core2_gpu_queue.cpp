// SPDX-License-Identifier: Apache-2.0
// Anadido por DQ8 Native Recomp (2026-12-27). No procede de IronGS. Vease core2_gpu_queue.hpp.
#include "core2_gpu_queue.hpp"

#include <algorithm>
#include <cstring>

#if defined(_M_X64) || defined(__x86_64__) || defined(_M_IX86) || defined(__i386__)
#include <emmintrin.h>
#endif

namespace coregs::core2 {
namespace {

void Pause() {
#if defined(_M_X64) || defined(__x86_64__) || defined(_M_IX86) || defined(__i386__)
    _mm_pause();
#elif defined(__aarch64__)
    __asm__ __volatile__("yield");
#endif
}

constexpr int kSpins = 400;                         // unos microsegundos antes de dormir
constexpr std::size_t kKeptWords = std::size_t{1} << 18;  // lo que una orden conserva para la siguiente: 1 MiB

template <typename T>
void Copy(std::vector<T> &to, const std::vector<T> *from) {
    if (from) to.assign(from->begin(), from->end());
    else to.clear();
}

}  // namespace

QueuedDevice::QueuedDevice(GsDevice &inner)
    : inner_(inner), ready_(inner.Ready()), maxNativeSide_(inner.MaxNativeSide()), submitEvery_(inner.SubmitEvery()), submitAfterWait_(inner.SubmitAfterWait()),
      glm_(kGlmBytes) {
    thread_ = std::thread([this] { Run(); });
}

QueuedDevice::~QueuedDevice() {
    Drain();
    stop_.store(true);
    pushed_.fetch_add(1);  // cambia el valor que mira el hilo dormido
    pushed_.notify_one();
    thread_.join();
}

// ---- La cola ------------------------------------------------------------------------------------------------------------------

bool QueuedDevice::Broken(std::string &error) const {
    if (!failed_.load(std::memory_order_acquire)) return false;
    error = error_;
    return true;
}

// El hueco de la siguiente orden. Espera si la cola esta llena.
QueuedDevice::Command &QueuedDevice::Next(Op op) {
    const std::uint32_t at = pushed_.load(std::memory_order_relaxed);
    if (at - done_.load(std::memory_order_acquire) >= kCommands) WaitFor(at - kCommands / 2);  // deja sitio para varias
    Command &c = commands_[at % kCommands];
    c.op = op;
    return c;
}

bool QueuedDevice::Push(std::string &error, bool wake) {
    const std::uint32_t at = pushed_.load(std::memory_order_relaxed) + 1;
    pushed_.store(at);  // con orden total respecto a `asleep_`: o el hilo ve la orden o aqui se ve que duerme
    if (asleep_.load() && (wake || at - done_.load(std::memory_order_relaxed) >= kWake)) Wake();
    return !Broken(error);
}

void QueuedDevice::Wake() const {
    // Solo el hilo quita `asleep_`: hacerlo aqui podia borrar un segundo sueno ya anunciado, y entonces nadie volvia a avisarle.
    const_cast<std::atomic<std::uint32_t> &>(pushed_).notify_one();
}

void QueuedDevice::WaitFor(std::uint32_t target) const {
    const auto reached = [&](std::uint32_t done) { return static_cast<std::int32_t>(done - target) >= 0; };
    std::uint32_t done = done_.load(std::memory_order_acquire);
    if (reached(done)) return;
    if (asleep_.load()) Wake();
    for (int i = 0; i < kSpins; ++i) {
        Pause();
        if (reached(done = done_.load(std::memory_order_acquire))) return;
    }
    waiting_.store(true);
    while (!reached(done = done_.load())) done_.wait(done);
    waiting_.store(false);
}

void QueuedDevice::Drain() const { WaitFor(pushed_.load(std::memory_order_relaxed)); }

void QueuedDevice::Run() {
    std::uint32_t at = 0;
    std::string error;
    for (;;) {
        std::uint32_t pushed = pushed_.load(std::memory_order_acquire);
        for (int i = 0; i < kSpins && pushed == at; ++i) {
            Pause();
            pushed = pushed_.load(std::memory_order_acquire);
        }
        if (pushed == at) {
            asleep_.store(true);
            while (pushed_.load() == at) pushed_.wait(at);
            // Con pocas ordenes nadie avisa y el hilo sigue dormido hasta que hay varias o alguien las necesita.
            asleep_.store(false);
            continue;
        }
        if (stop_.load()) return;  // el destructor ha vaciado antes la cola
        Command &c = commands_[at % kCommands];
        if (!failed_.load(std::memory_order_relaxed) && !Execute(c, error)) {
            error_ = error.empty() ? "a queued GPU command failed" : error;
            failed_.store(true, std::memory_order_release);
        }
        if (c.words.capacity() > kKeptWords) std::vector<std::uint32_t>().swap(c.words);
        done_.store(++at);
        if (waiting_.load()) done_.notify_one();
    }
}

bool QueuedDevice::Execute(Command &c, std::string &error) {
    const auto &u = c.u;
    const auto i = [&](std::size_t n) { return static_cast<std::int32_t>(u[n]); };
    switch (c.op) {
        case Op::CreateImage: {
            const auto at = static_cast<std::size_t>(c.image);
            if (at >= inside_.size()) inside_.resize(at + 1, kNoImage);
            inside_[at] = inner_.CreateImage(u[0], u[1], c.flag, error);
            return inside_[at] != kNoImage;
        }
        case Op::GrowImage: return inner_.GrowImage(Inside(c.image), u[0], u[1], error);
        case Op::DestroyImage:
            inner_.DestroyImage(Inside(c.image));
            inside_[static_cast<std::size_t>(c.image)] = kNoImage;
            return true;
        case Op::CopyShifted: return inner_.CopyShifted(Inside(c.image), Inside(c.other), i(0), i(1), error);
        case Op::CopyImage: return inner_.CopyImage(Inside(c.image), Inside(c.other), i(0), i(1), i(2), i(3), error);
        case Op::UploadImage: return inner_.UploadImage(Inside(c.image), u[0], u[1], c.words.data(), error);
        case Op::Draw:
            for (ImageId *id : {&c.batch->frame, &c.batch->depth, &c.batch->texture, &c.batch->memoryTexture, &c.batch->palettes}) *id = Inside(*id);
            return inner_.Draw(*c.batch, error);
        case Op::UploadGlm:
        case Op::SetDecodeWindow: {
            const std::uint8_t *from = reinterpret_cast<const std::uint8_t *>(c.words.data());
            for (const auto &[offset, size] : c.ranges) std::memcpy(glm_.data() + offset, from, size), from += (size + 3u) & ~3u;
            if (c.op == Op::UploadGlm) return inner_.UploadGlm(glm_.data(), c.ranges, error);
            inner_.SetDecodeWindow(c.flag ? glm_.data() : nullptr, u[0], u[1]);
            return true;
        }
        case Op::DecodeTexture:
            return inner_.DecodeTexture(Inside(c.image), u[0], u[1], u[2], u[3], u[4], c.flag ? c.words.data() : nullptr, error, u[5], u[6]);
        case Op::DecodeTextureGpuClut:
            return inner_.DecodeTextureGpuClut(Inside(c.image), u[0], u[1], u[2], u[3], u[4], c.palette, error, u[5], u[6]);
        case Op::ClutFromTarget: return inner_.ClutFromTarget(Inside(c.image), c.load, error);
        case Op::PaletteRowFromGpuClut: return inner_.PaletteRowFromGpuClut(Inside(c.image), u[0], u[1], c.palette, error);
        case Op::WriteClut: return inner_.WriteClut(u[0], u[1], reinterpret_cast<const std::uint16_t *>(c.words.data()), error);
        case Op::MaterializeTarget: return inner_.MaterializeTarget(Inside(c.image), u[0], u[1], u[2], i(3), i(4), i(5), i(6), c.flag, error);
        case Op::Patch: return inner_.Patch(Inside(c.image), i(0), i(1), i(2), i(3), c.words, u[4], error);
        case Op::PatchFromGlm: return inner_.PatchFromGlm(Inside(c.image), u[0], u[1], u[2], i(3), i(4), i(5), i(6), u[7], error);
        case Op::StoreLater: return inner_.StoreLater(u[0], Inside(c.image), i(1), i(2), i(3), i(4), error);
        case Op::Tone: return inner_.Tone(Inside(c.image), u[0], u[1], c.words.data(), error);
        case Op::Submit: return inner_.Submit(false, error);
    }
    return true;
}

// ---- Lo que se anota ----------------------------------------------------------------------------------------------------------

ImageId QueuedDevice::CreateImage(std::uint32_t nativeWidth, std::uint32_t nativeHeight, bool scaled, std::string &error) {
    ImageId id = nextImage_;
    if (free_.empty()) ++nextImage_;
    else id = free_.back(), free_.pop_back();
    Command &c = Next(Op::CreateImage);
    c.image = id, c.flag = scaled, c.u[0] = nativeWidth, c.u[1] = nativeHeight;
    return Push(error) ? id : kNoImage;
}

bool QueuedDevice::GrowImage(ImageId id, std::uint32_t nativeWidth, std::uint32_t nativeHeight, std::string &error) {
    Command &c = Next(Op::GrowImage);
    c.image = id, c.u[0] = nativeWidth, c.u[1] = nativeHeight;
    return Push(error);
}

void QueuedDevice::DestroyImage(ImageId id) {
    if (id < 0) return;
    Command &c = Next(Op::DestroyImage);
    c.image = id;
    std::string error;
    (void)Push(error);
    free_.push_back(id);  // quien lo reutilice lo hara despues, en la misma cola
}

bool QueuedDevice::CopyShifted(ImageId from, ImageId to, std::int32_t dx, std::int32_t dy, std::string &error) {
    Command &c = Next(Op::CopyShifted);
    c.image = from, c.other = to, c.u[0] = static_cast<std::uint32_t>(dx), c.u[1] = static_cast<std::uint32_t>(dy);
    return Push(error);
}

bool QueuedDevice::CopyImage(ImageId from, ImageId to, std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1, std::string &error) {
    Command &c = Next(Op::CopyImage);
    c.image = from, c.other = to;
    c.u = {static_cast<std::uint32_t>(x0), static_cast<std::uint32_t>(y0), static_cast<std::uint32_t>(x1), static_cast<std::uint32_t>(y1)};
    return Push(error);
}

bool QueuedDevice::UploadImage(ImageId id, std::uint32_t width, std::uint32_t height, const std::uint32_t *texels, std::string &error) {
    Command &c = Next(Op::UploadImage);
    c.image = id, c.u[0] = width, c.u[1] = height;
    c.words.assign(texels, texels + std::size_t{width} * height);
    return Push(error);
}

bool QueuedDevice::Draw(const DrawBatch &batch, std::string &error) {
    Command &c = Next(Op::Draw);
    if (!c.batch) c.batch = std::make_unique<DrawBatch>();
    DrawBatch &b = *c.batch;
    b = batch;
    Copy(c.vertices, batch.vertices);
    Copy(c.draws, batch.draws);
    Copy(c.setups, batch.setups);
    Copy(c.rows, batch.segmentPaletteRows);
    if (b.vertices) b.vertices = &c.vertices;
    if (b.draws) b.draws = &c.draws;
    if (b.setups) b.setups = &c.setups;
    if (b.segmentPaletteRows) b.segmentPaletteRows = &c.rows;
    return Push(error);
}

bool QueuedDevice::UploadGlm(const std::uint8_t *memory, const std::vector<std::pair<std::uint32_t, std::uint32_t>> &ranges, std::string &error) {
    if (ranges.empty()) return !Broken(error);
    Command &c = Next(Op::UploadGlm);
    c.ranges.clear();
    std::size_t words = 0;
    for (const auto &[offset, size] : ranges) {
        if (size == 0 || std::uint64_t{offset} + size > kGlmBytes) continue;
        c.ranges.push_back({offset, size});
        words += (size + 3u) / 4u;
    }
    c.words.resize(words);
    std::uint8_t *to = reinterpret_cast<std::uint8_t *>(c.words.data());
    for (const auto &[offset, size] : c.ranges) std::memcpy(to, memory + offset, size), to += (size + 3u) & ~3u;
    return Push(error);
}

void QueuedDevice::SetDecodeWindow(const std::uint8_t *memory, std::uint32_t firstPage, std::uint32_t pageCount) {
    Command &c = Next(Op::SetDecodeWindow);
    c.flag = memory != nullptr, c.u[0] = firstPage, c.u[1] = pageCount;
    c.ranges.clear();
    c.words.clear();
    if (memory) {  // las paginas dan la vuelta al final de la memoria
        constexpr std::uint32_t kPages = kGlmBytes / kPageBytes;
        const std::uint32_t first = firstPage % kPages, count = std::min(pageCount, kPages), head = std::min(count, kPages - first);
        if (head) c.ranges.push_back({first * kPageBytes, head * kPageBytes});
        if (count > head) c.ranges.push_back({0, (count - head) * kPageBytes});
        c.words.resize(std::size_t{count} * kPageBytes / 4);
        std::uint8_t *to = reinterpret_cast<std::uint8_t *>(c.words.data());
        for (const auto &[offset, size] : c.ranges) std::memcpy(to, memory + offset, size), to += size;
    }
    std::string error;
    (void)Push(error);
}

bool QueuedDevice::DecodeTexture(ImageId id, std::uint32_t bp, std::uint32_t bw, std::uint32_t psm, std::uint32_t width, std::uint32_t height,
                                 const std::uint32_t *palette, std::string &error, std::uint32_t originX, std::uint32_t originY) {
    Command &c = Next(Op::DecodeTexture);
    c.image = id, c.flag = palette != nullptr, c.u = {bp, bw, psm, width, height, originX, originY};
    if (palette) c.words.assign(palette, palette + 256);
    return Push(error);
}

bool QueuedDevice::DecodeTextureGpuClut(ImageId id, std::uint32_t bp, std::uint32_t bw, std::uint32_t psm, std::uint32_t width, std::uint32_t height,
                                        const GpuPalette &palette, std::string &error, std::uint32_t originX, std::uint32_t originY) {
    Command &c = Next(Op::DecodeTextureGpuClut);
    c.image = id, c.palette = palette, c.u = {bp, bw, psm, width, height, originX, originY};
    return Push(error);
}

bool QueuedDevice::ClutFromTarget(ImageId target, const ClutTargetLoad &load, std::string &error) {
    Command &c = Next(Op::ClutFromTarget);
    c.image = target, c.load = load;
    return Push(error);
}

bool QueuedDevice::PaletteRowFromGpuClut(ImageId palettes, std::uint32_t row, std::uint32_t psm, const GpuPalette &palette, std::string &error) {
    Command &c = Next(Op::PaletteRowFromGpuClut);
    c.image = palettes, c.palette = palette, c.u[0] = row, c.u[1] = psm;
    return Push(error);
}

bool QueuedDevice::WriteClut(std::uint32_t first, std::uint32_t count, const std::uint16_t *halfwords, std::string &error) {
    Command &c = Next(Op::WriteClut);
    c.u[0] = first, c.u[1] = count;
    c.words.resize(256);  // la tabla entera: `halfwords` es su principio y `first`, el primero que cambia
    if (first + count <= 512) std::memcpy(reinterpret_cast<std::uint16_t *>(c.words.data()) + first, halfwords + first, std::size_t{count} * 2);
    return Push(error);
}

bool QueuedDevice::MaterializeTarget(ImageId id, std::uint32_t psm, std::uint32_t tbp, std::uint32_t tbw, std::int32_t x0, std::int32_t y0, std::int32_t x1,
                                     std::int32_t y1, bool fullWord, std::string &error) {
    Command &c = Next(Op::MaterializeTarget);
    c.image = id, c.flag = fullWord;
    c.u = {psm, tbp, tbw, static_cast<std::uint32_t>(x0), static_cast<std::uint32_t>(y0), static_cast<std::uint32_t>(x1), static_cast<std::uint32_t>(y1)};
    return Push(error);
}

bool QueuedDevice::Patch(ImageId id, std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1, const std::vector<std::uint32_t> &words, std::uint32_t mask,
                         std::string &error) {
    Command &c = Next(Op::Patch);
    c.image = id, c.u = {static_cast<std::uint32_t>(x0), static_cast<std::uint32_t>(y0), static_cast<std::uint32_t>(x1), static_cast<std::uint32_t>(y1), mask};
    Copy(c.words, &words);
    return Push(error);
}

bool QueuedDevice::PatchFromGlm(ImageId id, std::uint32_t bp, std::uint32_t bw, std::uint32_t psm, std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1,
                                std::uint32_t mask, std::string &error) {
    Command &c = Next(Op::PatchFromGlm);
    c.image = id;
    c.u = {bp, bw, psm, static_cast<std::uint32_t>(x0), static_cast<std::uint32_t>(y0), static_cast<std::uint32_t>(x1), static_cast<std::uint32_t>(y1), mask};
    return Push(error);
}

bool QueuedDevice::StoreLater(std::uint32_t slot, ImageId id, std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1, std::string &error) {
    Command &c = Next(Op::StoreLater);
    c.image = id, c.u = {slot, static_cast<std::uint32_t>(x0), static_cast<std::uint32_t>(y0), static_cast<std::uint32_t>(x1), static_cast<std::uint32_t>(y1)};
    return Push(error);
}

bool QueuedDevice::Tone(ImageId id, std::uint32_t nativeWidth, std::uint32_t nativeHeight, const std::uint32_t palette[256], std::string &error) {
    Command &c = Next(Op::Tone);
    c.image = id, c.u[0] = nativeWidth, c.u[1] = nativeHeight;
    c.words.assign(palette, palette + 256);
    return Push(error);
}

bool QueuedDevice::Submit(bool wait, std::string &error) {
    if (!wait) {
        Next(Op::Submit);
        return Push(error, true);
    }
    Drain();
    return !Broken(error) && inner_.Submit(true, error);
}

// ---- Lo que espera ------------------------------------------------------------------------------------------------------------

bool QueuedDevice::PrepareShaders(const ShaderProgress &progress, std::string &error) {
    Drain();
    return !Broken(error) && inner_.PrepareShaders(progress, error);
}
bool QueuedDevice::ReadyShaders(const ShaderProgress &progress, const std::atomic<bool> &stop, std::string &error) {
    Drain();
    return !Broken(error) && inner_.ReadyShaders(progress, stop, error);
}
ShaderGuardState QueuedDevice::ShaderGuard() const {
    Drain();
    return inner_.ShaderGuard();
}
std::uint64_t QueuedDevice::LocalBudget() const {
    Drain();
    return inner_.LocalBudget();
}
void QueuedDevice::ImageSize(ImageId id, std::uint32_t &nativeWidth, std::uint32_t &nativeHeight) const {
    Drain();
    inner_.ImageSize(Inside(id), nativeWidth, nativeHeight);
}
bool QueuedDevice::AllocateAtlas(std::uint32_t width, std::uint32_t height, std::uint32_t &x, std::uint32_t &y) {
    Drain();
    return inner_.AllocateAtlas(width, height, x, y);
}
void QueuedDevice::ResetAtlas() {
    Drain();
    inner_.ResetAtlas();
}
bool QueuedDevice::UploadAtlas(std::uint32_t x, std::uint32_t y, std::uint32_t width, std::uint32_t height, const std::uint32_t *texels, std::string &error) {
    Drain();
    return !Broken(error) && inner_.UploadAtlas(x, y, width, height, texels, error);
}
bool QueuedDevice::ProfileStart(std::string &error) {
    Drain();
    return !Broken(error) && inner_.ProfileStart(error);
}
bool QueuedDevice::ProfileReport(std::string &error) {
    Drain();
    return !Broken(error) && inner_.ProfileReport(error);
}
bool QueuedDevice::ReadClut(std::uint16_t halfwords[512], std::string &error) {
    Drain();
    return !Broken(error) && inner_.ReadClut(halfwords, error);
}
bool QueuedDevice::Reduce(ImageId id, std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1, std::vector<std::uint32_t> &words, std::string &error) {
    Drain();
    return !Broken(error) && inner_.Reduce(Inside(id), x0, y0, x1, y1, words, error);
}
bool QueuedDevice::ReduceMany(const std::vector<ReduceRequest> &requests, std::vector<std::vector<std::uint32_t>> &words, std::string &error) {
    Drain();
    if (Broken(error)) return false;
    std::vector<ReduceRequest> inside = requests;
    for (ReduceRequest &r : inside) r.id = Inside(r.id);
    return inner_.ReduceMany(inside, words, error);
}
bool QueuedDevice::ReduceLater(ImageId id, std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1, std::uint32_t &ticket, std::string &error) {
    Drain();
    return !Broken(error) && inner_.ReduceLater(Inside(id), x0, y0, x1, y1, ticket, error);
}
bool QueuedDevice::TakeStore(std::uint32_t slot, std::vector<std::uint32_t> &words, std::string &error) {
    Drain();
    return !Broken(error) && inner_.TakeStore(slot, words, error);
}
bool QueuedDevice::TakeReduced(std::uint32_t ticket, std::vector<std::uint32_t> &words, std::string &error) {
    Drain();
    return !Broken(error) && inner_.TakeReduced(ticket, words, error);
}
bool QueuedDevice::Compose(const std::uint32_t words[28], ImageId sourceA, ImageId sourceB, std::uint32_t outWidth, std::uint32_t outHeight, std::string &error) {
    Drain();
    return !Broken(error) && inner_.Compose(words, Inside(sourceA), Inside(sourceB), outWidth, outHeight, error);
}
std::uint64_t QueuedDevice::DisplayImage() const {
    Drain();
    return inner_.DisplayImage();
}
bool QueuedDevice::Deinterlace(const gpu::GpuDrawer::DeinterlaceStep &step, std::string &error) {
    Drain();
    return !Broken(error) && inner_.Deinterlace(step, error);
}
bool QueuedDevice::Fxaa(std::uint32_t width, std::uint32_t height, std::string &error) {
    Drain();
    return !Broken(error) && inner_.Fxaa(width, height, error);
}
bool QueuedDevice::PresentScale(bool fromFxaa, std::uint32_t width, std::uint32_t height, std::uint32_t outWidth, std::uint32_t outHeight, float sharpness,
                                std::uint32_t picture, std::string &error) {
    Drain();
    return !Broken(error) && inner_.PresentScale(fromFxaa, width, height, outWidth, outHeight, sharpness, picture, error);
}
bool QueuedDevice::OverlaySprites(ImageId words, std::uint32_t tilesAcross, std::string &error) {
    Drain();
    return !Broken(error) && inner_.OverlaySprites(Inside(words), tilesAcross, error);
}
std::uint64_t QueuedDevice::PresentImage() const {
    Drain();
    return inner_.PresentImage();
}
std::uint64_t QueuedDevice::FxaaImage() const {
    Drain();
    return inner_.FxaaImage();
}
bool QueuedDevice::ReadDisplay(std::uint32_t width, std::uint32_t height, std::vector<std::uint32_t> &pixels, std::string &error, bool presentScaled, bool fxaa) {
    Drain();
    return !Broken(error) && inner_.ReadDisplay(width, height, pixels, error, presentScaled, fxaa);
}
bool QueuedDevice::ReadImage(ImageId id, std::uint32_t width, std::uint32_t height, std::vector<std::uint32_t> &words, std::string &error) {
    Drain();
    return !Broken(error) && inner_.ReadImage(Inside(id), width, height, words, error);
}
const Core2GpuStats &QueuedDevice::Stats() const {
    Drain();
    return inner_.Stats();
}
std::string QueuedDevice::BarrierReport() const {
    Drain();
    return inner_.BarrierReport();
}

}  // namespace coregs::core2
