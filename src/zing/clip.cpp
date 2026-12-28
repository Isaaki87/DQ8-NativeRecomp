// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
#include "zing/clip.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <stdexcept>
#include <string>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <codecapi.h>
#include <d3d11.h>
#include <d3d10.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <strmif.h>
#include <wrl/client.h>
#endif

#include <emmintrin.h>

namespace alchemy::zing {

#ifdef _WIN32
namespace {
using Microsoft::WRL::ComPtr;
void check(HRESULT r, const char *what) {
    if (SUCCEEDED(r)) return;
    char code[16];
    std::snprintf(code, sizeof code, " (0x%08lX)", static_cast<unsigned long>(r));
    throw std::runtime_error(std::string("video restaurado: ") + what + code);
}
struct Library {  // una vez por proceso y sin cerrar: hay hilos del sistema que la usan hasta el final
    Library() {
        // Con carga diferida, llamar sin la biblioteca cerraría el programa.
        for (const wchar_t *dll : {L"mfplat.dll", L"mfreadwrite.dll"}) if (!LoadLibraryExW(dll, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)) throw std::runtime_error("video restaurado: este Windows no trae Media Foundation (Media Feature Pack)");
        check(MFStartup(MF_VERSION, MFSTARTUP_LITE), "Media Foundation no arranca");
    }
};
void library() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    static const Library once;
}
// Un dispositivo aparte, solo para que la tarjeta descodifique: cuesta mucha menos CPU y menos vatios. Nada si no puede.
IMFDXGIDeviceManager *decoder() {
    static const ComPtr<IMFDXGIDeviceManager> manager = [] {
        ComPtr<IMFDXGIDeviceManager> m;
        if (std::getenv("ZING_VIDEO_CPU")) return m;
        ComPtr<ID3D11Device> device;
        if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_VIDEO_SUPPORT | D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, nullptr))) return m;
        ComPtr<ID3D10Multithread> shared;
        if (SUCCEEDED(device.As(&shared))) shared->SetMultithreadProtected(TRUE);
        UINT token = 0;
        if (FAILED(MFCreateDXGIDeviceManager(&token, &m)) || FAILED(m->ResetDevice(device.Get(), token))) m.Reset();
        return m;
    }();
    return manager.Get();
}
constexpr LONGLONG kTick = 400000;  // 25 imágenes por segundo
void describe(IMFMediaType *t, const GUID &format, int w, int h) {
    t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video), t->SetGUID(MF_MT_SUBTYPE, format);
    MFSetAttributeSize(t, MF_MT_FRAME_SIZE, static_cast<UINT32>(w), static_cast<UINT32>(h));
    MFSetAttributeRatio(t, MF_MT_FRAME_RATE, 25, 1), MFSetAttributeRatio(t, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    t->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    t->SetUINT32(MF_MT_VIDEO_PRIMARIES, MFVideoPrimaries_BT709), t->SetUINT32(MF_MT_TRANSFER_FUNCTION, MFVideoTransFunc_709);
    t->SetUINT32(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT709), t->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235);
}
}

struct ClipWriter::Impl {
    ComPtr<IMFSinkWriter> writer;
    DWORD stream = 0;
    int width, height;
    LONGLONG at = 0;
};

ClipWriter::ClipWriter(const std::filesystem::path &path, int width, int height, int quality) : impl_(std::make_unique<Impl>()) {
    library();
    impl_->width = width, impl_->height = height;
    ComPtr<IMFAttributes> options;
    check(MFCreateAttributes(&options, 3), "memoria");
    options->SetGUID(MF_TRANSCODE_CONTAINERTYPE, MFTranscodeContainerType_MPEG4);
    options->SetUINT32(MF_SINK_WRITER_DISABLE_THROTTLING, TRUE);
    check(MFCreateSinkWriterFromURL(path.c_str(), nullptr, options.Get(), &impl_->writer), "no se puede crear el archivo");
    ComPtr<IMFMediaType> out, in;
    check(MFCreateMediaType(&out), "memoria"), check(MFCreateMediaType(&in), "memoria");
    describe(out.Get(), MFVideoFormat_H264, width, height), describe(in.Get(), MFVideoFormat_NV12, width, height);
    out->SetUINT32(MF_MT_AVG_BITRATE, static_cast<UINT32>(width) * height * 8), out->SetUINT32(MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_High);
    check(impl_->writer->AddStream(out.Get(), &impl_->stream), "no hay codificador H.264");
    ComPtr<IMFAttributes> tune;
    check(MFCreateAttributes(&tune, 4), "memoria");
    tune->SetUINT32(CODECAPI_AVEncCommonRateControlMode, eAVEncCommonRateControlMode_Quality);
    tune->SetUINT32(CODECAPI_AVEncCommonQuality, static_cast<UINT32>(std::clamp(quality, 1, 100)));
    tune->SetUINT32(CODECAPI_AVEncMPVGOPSize, 48), tune->SetUINT32(CODECAPI_AVEncMPVDefaultBPictureCount, 2);
    check(impl_->writer->SetInputMediaType(impl_->stream, in.Get(), tune.Get()), "el codificador no admite este tamano");
    check(impl_->writer->BeginWriting(), "no se puede escribir");
}
ClipWriter::~ClipWriter() = default;

void ClipWriter::add(const std::uint8_t *nv12) {
    const DWORD size = static_cast<DWORD>(impl_->width * impl_->height * 3 / 2);
    ComPtr<IMFMediaBuffer> buffer;
    ComPtr<IMFSample> sample;
    check(MFCreateMemoryBuffer(size, &buffer), "memoria"), check(MFCreateSample(&sample), "memoria");
    BYTE *to = nullptr;
    check(buffer->Lock(&to, nullptr, nullptr), "memoria");
    std::memcpy(to, nv12, size);
    buffer->Unlock(), buffer->SetCurrentLength(size);
    sample->AddBuffer(buffer.Get()), sample->SetSampleTime(impl_->at), sample->SetSampleDuration(kTick);
    impl_->at += kTick;
    check(impl_->writer->WriteSample(impl_->stream, sample.Get()), "falla la codificacion");
}
void ClipWriter::finish() { check(impl_->writer->Finalize(), "no se puede terminar el archivo"), impl_->writer.Reset(); }

struct ClipReader::Impl {
    ComPtr<IMFSourceReader> reader;
    int width = 0, height = 0, stride = 0, rows = 0;
    // Con la GPU: copias pedidas y aún sin recoger. Varias a la vez, para no esperar una por una detrás del dibujo del juego.
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    std::deque<ComPtr<ID3D11Texture2D>> pending, spare;
    bool ended = false;
    std::uint32_t leave = 0;  // las que no hay que copiar
    bool ask(IMFSample *sample) {
        ComPtr<IMFMediaBuffer> buffer;
        ComPtr<IMFDXGIBuffer> dxgi;
        ComPtr<ID3D11Texture2D> from, to;
        UINT slice = 0;
        if (FAILED(sample->GetBufferByIndex(0, &buffer)) || FAILED(buffer.As(&dxgi)) || FAILED(dxgi->GetResource(IID_PPV_ARGS(&from))) || FAILED(dxgi->GetSubresourceIndex(&slice))) return false;
        if (!device) from->GetDevice(&device), device->GetImmediateContext(&context);
        D3D11_TEXTURE2D_DESC d;
        from->GetDesc(&d);
        if (d.Format != DXGI_FORMAT_NV12) return false;
        rows = static_cast<int>(d.Height);
        if (!spare.empty()) to = spare.front(), spare.pop_front();
        else {
            d.ArraySize = 1, d.MipLevels = 1, d.Usage = D3D11_USAGE_STAGING, d.BindFlags = 0, d.MiscFlags = 0, d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            check(device->CreateTexture2D(&d, nullptr, &to), "memoria");
        }
        context->CopySubresourceRegion(to.Get(), 0, 0, 0, 0, from.Get(), slice, nullptr), context->Flush();
        pending.push_back(to);
        return true;
    }
    void collect(std::vector<std::uint8_t> &nv12) {
        const auto t = pending.front();
        pending.pop_front();
        D3D11_MAPPED_SUBRESOURCE m;
        check(context->Map(t.Get(), 0, D3D11_MAP_READ, 0, &m), "la GPU no devuelve la imagen");
        const std::size_t w = static_cast<std::size_t>(width), h = static_cast<std::size_t>(height);
        const auto *from = static_cast<const std::uint8_t *>(m.pData);
        nv12.resize(w * h * 3 / 2);
        for (std::size_t y = 0; y < h; ++y) std::memcpy(&nv12[y * w], from + y * m.RowPitch, w);
        for (std::size_t y = 0; y < h / 2; ++y) std::memcpy(&nv12[(h + y) * w], from + (static_cast<std::size_t>(rows) + y) * m.RowPitch, w);
        context->Unmap(t.Get(), 0), spare.push_back(t);
    }
    void format() {
        ComPtr<IMFMediaType> now;
        check(reader->GetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), &now), "sin formato");
        UINT32 w = 0, h = 0;
        check(MFGetAttributeSize(now.Get(), MF_MT_FRAME_SIZE, &w, &h), "sin tamano");
        stride = static_cast<int>(MFGetAttributeUINT32(now.Get(), MF_MT_DEFAULT_STRIDE, w)), rows = static_cast<int>(h);
        MFVideoArea area{};
        if (SUCCEEDED(now->GetBlob(MF_MT_MINIMUM_DISPLAY_APERTURE, reinterpret_cast<UINT8 *>(&area), sizeof area, nullptr))) w = static_cast<UINT32>(area.Area.cx), h = static_cast<UINT32>(area.Area.cy);
        width = static_cast<int>(w), height = static_cast<int>(h);
    }
};

ClipReader::ClipReader(const std::filesystem::path &path) : impl_(std::make_unique<Impl>()) {
    library();
    ComPtr<IMFMediaType> want;
    if (IMFDXGIDeviceManager *gpu = decoder()) {
        ComPtr<IMFAttributes> options;
        check(MFCreateAttributes(&options, 2), "memoria");
        options->SetUnknown(MF_SOURCE_READER_D3D_MANAGER, gpu), options->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
        if (FAILED(MFCreateSourceReaderFromURL(path.c_str(), options.Get(), &impl_->reader))) impl_->reader.Reset();
    }
    if (!impl_->reader) check(MFCreateSourceReaderFromURL(path.c_str(), nullptr, &impl_->reader), "no se puede abrir");
    check(MFCreateMediaType(&want), "memoria");
    want->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video), want->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
    check(impl_->reader->SetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), nullptr, want.Get()), "no hay descodificador H.264");
    // Con un hilo sobra para el tiempo real, y no le quita núcleos al juego.
    ComPtr<ICodecAPI> codec;
    VARIANT one{};
    one.vt = VT_UI4, one.ulVal = 1;
    if (SUCCEEDED(impl_->reader->GetServiceForStream(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), GUID_NULL, IID_PPV_ARGS(&codec)))) codec->SetValue(&CODECAPI_AVDecNumWorkerThreads, &one);
    impl_->format();
}
ClipReader::~ClipReader() = default;
int ClipReader::width() const { return impl_->width; }
int ClipReader::height() const { return impl_->height; }

void ClipReader::skip(std::uint32_t pictures) {
    Impl &s = *impl_;
    for (; pictures && !s.pending.empty(); --pictures) s.spare.push_back(s.pending.front()), s.pending.pop_front();
    s.leave += pictures;
}
bool ClipReader::next(std::vector<std::uint8_t> &nv12) {
    Impl &s = *impl_;
    for (;;) {
        if (!s.pending.empty() && (s.ended || s.pending.size() >= 4)) return s.collect(nv12), true;
        if (s.ended) return false;
        DWORD flags = 0;
        ComPtr<IMFSample> sample;
        check(s.reader->ReadSample(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), 0, nullptr, &flags, nullptr, &sample), "archivo danado");
        if (flags & MF_SOURCE_READERF_ERROR) throw std::runtime_error("video restaurado: archivo danado");
        if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) s.format();
        if (!sample) {
            s.ended = (flags & MF_SOURCE_READERF_ENDOFSTREAM) != 0;
            continue;
        }
        if (s.leave) { --s.leave; continue; }
        if (s.ask(sample.Get())) continue;
        ComPtr<IMFMediaBuffer> buffer;
        check(sample->ConvertToContiguousBuffer(&buffer), "memoria");
        BYTE *from = nullptr;
        DWORD size = 0;
        const std::size_t w = static_cast<std::size_t>(s.width), h = static_cast<std::size_t>(s.height);
        nv12.resize(w * h * 3 / 2);
        ComPtr<IMF2DBuffer> flat;
        LONG pitch = 0;
        if (SUCCEEDED(buffer.As(&flat)) && SUCCEEDED(flat->Lock2D(&from, &pitch))) {
            for (std::size_t y = 0; y < h; ++y) std::memcpy(&nv12[y * w], from + static_cast<LONG>(y) * pitch, w);
            for (std::size_t y = 0; y < h / 2; ++y) std::memcpy(&nv12[(h + y) * w], from + (s.rows + static_cast<LONG>(y)) * pitch, w);
            flat->Unlock2D();
            return true;
        }
        check(buffer->Lock(&from, nullptr, &size), "memoria");
        const std::size_t stride = static_cast<std::size_t>(s.stride), rows = static_cast<std::size_t>(s.rows);
        const bool whole = size >= stride * rows * 3 / 2;
        if (whole) {
            for (std::size_t y = 0; y < h; ++y) std::memcpy(&nv12[y * w], from + y * stride, w);
            for (std::size_t y = 0; y < h / 2; ++y) std::memcpy(&nv12[(h + y) * w], from + (rows + y) * stride, w);
        }
        buffer->Unlock();
        if (!whole) throw std::runtime_error("video restaurado: imagen cortada");
        return true;
    }
}
#else
struct ClipWriter::Impl {};
struct ClipReader::Impl {};
ClipWriter::ClipWriter(const std::filesystem::path &, int, int, int) { throw std::runtime_error("ZING solo codifica en Windows"); }
ClipWriter::~ClipWriter() = default;
void ClipWriter::add(const std::uint8_t *) {}
void ClipWriter::finish() {}
ClipReader::ClipReader(const std::filesystem::path &) { throw std::runtime_error("ZING solo reproduce en Windows"); }
ClipReader::~ClipReader() = default;
int ClipReader::width() const { return 0; }
int ClipReader::height() const { return 0; }
bool ClipReader::next(std::vector<std::uint8_t> &) { return false; }
void ClipReader::skip(std::uint32_t) {}
#endif

void rgb_to_nv12(const std::uint8_t *rgb, int width, int height, std::vector<std::uint8_t> &nv12) {
    const std::size_t w = static_cast<std::size_t>(width), h = static_cast<std::size_t>(height);
    nv12.resize(w * h * 3 / 2);
    for (std::size_t i = 0; i < w * h; ++i, rgb += 3) nv12[i] = static_cast<std::uint8_t>((11966 * rgb[0] + 40254 * rgb[1] + 4064 * rgb[2] + (16 << 16) + 32768) >> 16);
    rgb -= w * h * 3;
    for (std::size_t y = 0; y < h; y += 2)
        for (std::size_t x = 0; x < w; x += 2) {
            // El color de H.264 cae sobre la columna par: 1-2-1 en horizontal y media de las dos filas.
            int c[3];
            for (std::size_t k = 0; k < 3; ++k) {
                const auto at = [&](std::size_t dy, std::size_t column) { return static_cast<int>(rgb[((y + dy) * w + column) * 3 + k]); };
                const std::size_t left = x ? x - 1 : 0, right = std::min(x + 1, w - 1);
                c[k] = at(0, left) + 2 * at(0, x) + at(0, right) + at(1, left) + 2 * at(1, x) + at(1, right);
            }
            std::uint8_t *o = &nv12[(h + y / 2) * w + x];
            o[0] = static_cast<std::uint8_t>(((-6596 * c[0] - 22189 * c[1] + 28785 * c[2] + (1 << 18)) >> 19) + 128);
            o[1] = static_cast<std::uint8_t>(((28785 * c[0] - 26145 * c[1] - 2640 * c[2] + (1 << 18)) >> 19) + 128);
        }
}

namespace {
// Qué orígenes caen en cada destino y con cuánto peso, de 256 en total.
struct Share { int first = 0; std::vector<int> weight; };
std::vector<Share> shares(int from, int to) {
    std::vector<Share> all(static_cast<std::size_t>(to));
    const double size = static_cast<double>(from) / to;
    for (int i = 0; i < to; ++i) {
        const double a = i * size, b = std::min<double>(from, a + size);
        Share &s = all[static_cast<std::size_t>(i)];
        s.first = static_cast<int>(a);
        int left = 256;
        for (int k = s.first; k < from && k < b - 1e-6; ++k) s.weight.push_back(static_cast<int>(std::lround((std::min<double>(k + 1, b) - std::max<double>(k, a)) / size * 256))), left -= s.weight.back();
        *std::max_element(s.weight.begin(), s.weight.end()) += left;
    }
    return all;
}
// Un plano de `step` componentes entrelazadas.
void reduce(const std::uint8_t *in, int w, int h, int step, std::uint8_t *out, int nw, int nh) {
    const auto across = shares(w, nw), along = shares(h, nh);
    const std::size_t n = static_cast<std::size_t>(w * step);
    std::vector<std::uint16_t> sum(n);
    const __m128i zero = _mm_setzero_si128();
    for (const Share &rows : along) {
        std::fill(sum.begin(), sum.end(), std::uint16_t{0});
        for (std::size_t k = 0; k < rows.weight.size(); ++k) {
            const std::uint8_t *line = in + (static_cast<std::size_t>(rows.first) + k) * n;
            const __m128i weight = _mm_set1_epi16(static_cast<short>(rows.weight[k]));
            std::size_t x = 0;
            for (; x + 16 <= n; x += 16) {
                const __m128i p = _mm_loadu_si128(reinterpret_cast<const __m128i *>(line + x));
                auto *a = reinterpret_cast<__m128i *>(&sum[x]);
                _mm_storeu_si128(a, _mm_add_epi16(_mm_loadu_si128(a), _mm_mullo_epi16(_mm_unpacklo_epi8(p, zero), weight))), _mm_storeu_si128(a + 1, _mm_add_epi16(_mm_loadu_si128(a + 1), _mm_mullo_epi16(_mm_unpackhi_epi8(p, zero), weight)));
            }
            for (; x < n; ++x) sum[x] = static_cast<std::uint16_t>(sum[x] + line[x] * rows.weight[k]);
        }
        for (const Share &s : across)
            for (int c = 0; c < step; ++c) {
                const std::uint16_t *p = &sum[static_cast<std::size_t>(s.first * step + c)];
                std::uint32_t v = 32768;
                for (const int weight : s.weight) v += *p * static_cast<std::uint32_t>(weight), p += step;
                *out++ = static_cast<std::uint8_t>(v >> 16);
            }
    }
}
}

void reduce_nv12(std::vector<std::uint8_t> &nv12, int &width, int &height, int to_width, int to_height) {
    const int w = to_width & ~1, h = to_height & ~1;
    if (w < 2 || h < 2 || w >= width || h >= height) return;
    std::vector<std::uint8_t> out(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 3 / 2);
    reduce(nv12.data(), width, height, 1, out.data(), w, h);
    reduce(nv12.data() + static_cast<std::size_t>(width) * static_cast<std::size_t>(height), width / 2, height / 2, 2, out.data() + static_cast<std::size_t>(w) * static_cast<std::size_t>(h), w / 2, h / 2);
    nv12.swap(out), width = w, height = h;
}

void nv12_to_rgba(const std::uint8_t *nv12, int width, int height, std::uint32_t *rgba) {
    const int w = width, h = height;
    const std::size_t half_w = static_cast<std::size_t>(w / 2);
    std::vector<std::int16_t> cb(half_w + 9), cr(cb);  // a media anchura, y uno más igual que el último
    for (int y = 0; y < h; ++y) {
        const std::uint8_t *row = nv12 + (h + y / 2) * w, *other = nv12 + (h + std::clamp(y / 2 + (y & 1 ? 1 : -1), 0, h / 2 - 1)) * w, *luma = nv12 + y * w;
        std::size_t c = 0;
        for (const __m128i low = _mm_set1_epi16(255), less = _mm_set1_epi16(512); c + 8 <= half_w; c += 8) {
            const __m128i p = _mm_loadu_si128(reinterpret_cast<const __m128i *>(row + c * 2)), q = _mm_loadu_si128(reinterpret_cast<const __m128i *>(other + c * 2));
            const auto mix = [&](__m128i m, __m128i n) { return _mm_sub_epi16(_mm_add_epi16(_mm_add_epi16(m, _mm_add_epi16(m, m)), n), less); };
            _mm_storeu_si128(reinterpret_cast<__m128i *>(&cb[c]), mix(_mm_and_si128(p, low), _mm_and_si128(q, low))), _mm_storeu_si128(reinterpret_cast<__m128i *>(&cr[c]), mix(_mm_srli_epi16(p, 8), _mm_srli_epi16(q, 8)));
        }
        for (; c < half_w; ++c) cb[c] = static_cast<std::int16_t>(3 * row[c * 2] + other[c * 2] - 512), cr[c] = static_cast<std::int16_t>(3 * row[c * 2 + 1] + other[c * 2 + 1] - 512);
        cb[half_w] = cb[half_w - 1], cr[half_w] = cr[half_w - 1];
        std::uint32_t *o = rgba + static_cast<std::size_t>(y) * w;
        const std::int16_t *b = cb.data(), *r = cr.data();
        const auto wide = [](const std::int16_t *p) {  // las columnas impares, la media de sus vecinas
            const __m128i even = _mm_loadl_epi64(reinterpret_cast<const __m128i *>(p)), next = _mm_loadl_epi64(reinterpret_cast<const __m128i *>(p + 1));
            return _mm_unpacklo_epi16(even, _mm_srai_epi16(_mm_add_epi16(even, next), 1));
        };
        int first = 0;
        // Lo mismo que abajo con 5 bits de fracción: como mucho un nivel de diferencia.
        const __m128i zero = _mm_setzero_si128(), half = _mm_set1_epi16(16), solid = _mm_set1_epi8(-1);
        for (; first + 8 <= w; first += 8) {
            const __m128i l = _mm_add_epi16(half, _mm_mulhi_epi16(_mm_slli_epi16(_mm_sub_epi16(_mm_unpacklo_epi8(_mm_loadl_epi64(reinterpret_cast<const __m128i *>(luma + first)), zero), _mm_set1_epi16(16)), 7), _mm_set1_epi16(19077)));
            const __m128i u = wide(b + first / 2), v = _mm_slli_epi16(wide(r + first / 2), 5);
            const __m128i red = _mm_srai_epi16(_mm_add_epi16(l, _mm_mulhi_epi16(v, _mm_set1_epi16(29372))), 5), blue = _mm_srai_epi16(_mm_add_epi16(l, _mm_mulhi_epi16(_mm_slli_epi16(u, 6), _mm_set1_epi16(17305))), 5);
            const __m128i green = _mm_srai_epi16(_mm_sub_epi16(_mm_sub_epi16(l, _mm_mulhi_epi16(_mm_slli_epi16(u, 5), _mm_set1_epi16(3494))), _mm_mulhi_epi16(v, _mm_set1_epi16(8732))), 5);
            const __m128i rg = _mm_unpacklo_epi8(_mm_packus_epi16(red, red), _mm_packus_epi16(green, green)), ba = _mm_unpacklo_epi8(_mm_packus_epi16(blue, blue), solid);
            _mm_storeu_si128(reinterpret_cast<__m128i *>(o + first), _mm_unpacklo_epi16(rg, ba)), _mm_storeu_si128(reinterpret_cast<__m128i *>(o + first + 4), _mm_unpackhi_epi16(rg, ba));
        }
        for (int x = first; x < w; ++x) {
            const int l = (luma[x] - 16) * 38155 + 16384, u = x & 1 ? (b[x / 2] + b[x / 2 + 1]) >> 1 : b[x / 2], v = x & 1 ? (r[x / 2] + r[x / 2 + 1]) >> 1 : r[x / 2];
            const int red = std::clamp((l + v * 14686) >> 15, 0, 255), green = std::clamp((l - u * 1747 - v * 4366) >> 15, 0, 255), blue = std::clamp((l + u * 17305) >> 15, 0, 255);
            o[x] = static_cast<std::uint32_t>(red | green << 8 | blue << 16) | 0xFF000000u;
        }
    }
}

}
