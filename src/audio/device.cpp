// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
#include "audio/device.hpp"

#include "audio/wav.hpp"
#include "util/sleep.hpp"

#include <atomic>
#include <mutex>
#include <thread>
#include <vector>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <audioclient.h>
#include <avrt.h>
#include <mmdeviceapi.h>
#include <propsys.h>
#include <wrl/client.h>
#endif

namespace alchemy::audio {
namespace {
#ifdef _WIN32
using Microsoft::WRL::ComPtr;
constexpr PROPERTYKEY kFriendlyName{{0xa45c254e, 0xdf1c, 0x4efd, {0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0}}, 14};

std::string utf8(const wchar_t *w) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    std::string s(n > 0 ? n - 1 : 0, '\0');
    if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
    return s;
}
#endif
}

struct Device::Impl {
    EchoStream &source;
    float volume;
    WavWriter<float> recorder;
    std::atomic<bool> stop{false};
    mutable std::mutex mutex;
    DeviceStats stats;
    std::vector<float> scratch;
    std::thread thread;

    Impl(EchoStream &s, float v, const std::filesystem::path &r) : source(s), volume(v), recorder(r) { thread = std::thread([this] { run(); }); }
    ~Impl() {
        stop = true;
        thread.join();
    }

    void produce(float *out, std::size_t frames) {
        source.pull(out, frames);
        recorder.add(out, frames);
        for (std::size_t i = 0; i < frames * 2; ++i) out[i] *= volume;
    }

    // Sin tarjeta: se tira lo que habría sonado, para que al volver una no suene lo atrasado.
    void discard_for(std::uint64_t ns) {
        const auto until = util::now_ns() + ns;
        for (auto next = util::now_ns(); !stop && next < until;) {
            next += 10'000'000;
            util::sleep_until_ns(next);
            scratch.resize(kRate / 100 * 2);
            source.pull(scratch.data(), kRate / 100);
        }
    }

#ifdef _WIN32
    void run() {
        const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
        DWORD task = 0;
        const HANDLE boost = AvSetMmThreadCharacteristicsW(L"Pro Audio", &task);
        while (!stop) {
            if (!play()) discard_for(500'000'000);
            std::lock_guard lock(mutex);
            stats.device.clear();
        }
        if (boost) AvRevertMmThreadCharacteristics(boost);
        if (com) CoUninitialize();
    }

    // Vuelve cuando la tarjeta falla o deja de ser la predeterminada. false: no se pudo abrir ninguna.
    bool play() {
        ComPtr<IMMDeviceEnumerator> all;
        ComPtr<IMMDevice> card;
        ComPtr<IAudioClient> client;
        ComPtr<IAudioRenderClient> render;
        ComPtr<IAudioClock> clock;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&all))) || FAILED(all->GetDefaultAudioEndpoint(eRender, eConsole, &card)) ||
            FAILED(card->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, &client)))
            return false;
        // 48 kHz estéreo siempre: si la tarjeta va a otra frecuencia, convierte Windows.
        WAVEFORMATEX f{WAVE_FORMAT_IEEE_FLOAT, 2, kRate, kRate * 8, 8, 32, 0};
        constexpr DWORD kFlags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
        struct Event {
            HANDLE h = CreateEventW(nullptr, FALSE, FALSE, nullptr);
            ~Event() { CloseHandle(h); }
        } ready;
        UINT32 size = 0;
        REFERENCE_TIME period = 0, latency = 0;
        UINT64 clock_rate = 1;
        if (FAILED(client->Initialize(AUDCLNT_SHAREMODE_SHARED, kFlags, 0, 0, &f, nullptr)) || FAILED(client->SetEventHandle(ready.h)) || FAILED(client->GetBufferSize(&size)) ||
            FAILED(client->GetService(IID_PPV_ARGS(&render))) || FAILED(client->GetService(IID_PPV_ARGS(&clock))))
            return false;
        (void)client->GetDevicePeriod(&period, nullptr), (void)client->GetStreamLatency(&latency), (void)clock->GetFrequency(&clock_rate);
        const std::wstring id = identify(card.Get());
        {
            std::lock_guard lock(mutex);
            stats.device = name(card.Get()), ++stats.opened, stats.period_ms = static_cast<double>(period) / 1e4, stats.latency_ms = static_cast<double>(latency) / 1e4;
        }
        if (FAILED(client->Start())) return false;
        double padding_mean = -1;
        UINT64 first_position = 0, first_time = 0;
        bool running = false;
        auto check = util::now_ns();
        while (!stop) {
            if (WaitForSingleObject(ready.h, 200) != WAIT_OBJECT_0 && !alive(client.Get())) break;
            UINT32 padding = 0;
            BYTE *data = nullptr;
            if (FAILED(client->GetCurrentPadding(&padding))) break;
            const UINT32 frames = size - padding;
            if (frames) {
                if (FAILED(render->GetBuffer(frames, &data))) break;
                produce(reinterpret_cast<float *>(data), frames);
                if (FAILED(render->ReleaseBuffer(frames, 0))) break;
            }
            padding_mean = padding_mean < 0 ? size : padding_mean + (size - padding_mean) * 0.01;
            const auto now = util::now_ns();
            if (now - check < 1'000'000'000) {
                if (running && !padding) ++late_;
                running = true;
                continue;
            }
            check = now;
            UINT64 position = 0, time = 0;
            double ppm = 0;
            if (clock->GetPosition(&position, &time) == S_OK && position) {
                if (!first_time) first_position = position, first_time = time;
                else ppm = (static_cast<double>(position - first_position) / static_cast<double>(clock_rate) / (static_cast<double>(time - first_time) / 1e7) - 1) * 1e6;
            }
            FILETIME a, b, k, u;
            GetThreadTimes(GetCurrentThread(), &a, &b, &k, &u);
            const auto ms = [](FILETIME t) { return static_cast<double>(static_cast<std::uint64_t>(t.dwHighDateTime) << 32 | t.dwLowDateTime) / 1e4; };
            {
                std::lock_guard lock(mutex);
                stats.buffered_ms = padding_mean * 1000 / kRate, stats.clock_ppm = ppm, stats.cpu_ms = ms(k) + ms(u), stats.late = late_;
            }
            ComPtr<IMMDevice> current;
            if (FAILED(all->GetDefaultAudioEndpoint(eRender, eConsole, &current)) || identify(current.Get()) != id) break;
        }
        (void)client->Stop();
        return true;
    }

    static bool alive(IAudioClient *c) {
        UINT32 n = 0;
        return SUCCEEDED(c->GetCurrentPadding(&n));
    }
    static std::wstring identify(IMMDevice *d) {
        LPWSTR id = nullptr;
        std::wstring s;
        if (SUCCEEDED(d->GetId(&id))) s = id;
        CoTaskMemFree(id);
        return s;
    }
    static std::string name(IMMDevice *d) {
        ComPtr<IPropertyStore> props;
        PROPVARIANT v{};
        std::string s = "sin nombre";
        if (SUCCEEDED(d->OpenPropertyStore(STGM_READ, &props)) && SUCCEEDED(props->GetValue(kFriendlyName, &v)) && v.vt == VT_LPWSTR) s = utf8(v.pwszVal);
        PropVariantClear(&v);
        return s;
    }
    std::uint64_t late_ = 0;
#else
    void run() {
        while (!stop) discard_for(500'000'000);
    }
#endif
};

Device::Device(EchoStream &source, float volume, const std::filesystem::path &record) : impl_(std::make_unique<Impl>(source, volume, record)) {}
Device::~Device() = default;
DeviceStats Device::stats() const {
    std::lock_guard lock(impl_->mutex);
    return impl_->stats;
}

}
