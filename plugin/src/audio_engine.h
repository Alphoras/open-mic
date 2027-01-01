// Festival audio engine: plays one song and knows, for any moment, exactly which
// part of the song is coming out of the speakers.
//
// Why not vise.audio: it has no playback position. Why not XAudio2: its position counts
// samples handed to the mixer, in 10 ms steps, not samples heard. WASAPI's IAudioClock
// gives the sample at the end of the buffer together with the QPC time it was read.
#pragma once

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include "duck.h"

#include <windows.h>
#include <audioclient.h>
#include <avrt.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <complex>
#include <cstdint>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace festival {

using Microsoft::WRL::ComPtr;

inline double qpc_seconds()
{
    static const double inv = [] {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        return 1.0 / static_cast<double>(f.QuadPart);
    }();
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return static_cast<double>(c.QuadPart) * inv;
}

inline std::string hr_text(const char* what, HRESULT hr)
{
    char b[96];
    std::snprintf(b, sizeof(b), "%s failed (0x%08lX)", what, static_cast<unsigned long>(hr));
    return b;
}

constexpr int kRate = 48000;

struct Song {
    std::vector<float> pcm; // interleaved stereo, 48 kHz
    float level = 1.0f;     // makes all songs about equally loud
    int64_t frames() const { return static_cast<int64_t>(pcm.size() / 2); }
};

// Makes all songs about equally loud
inline void even_out(Song& song)
{
    // How loud it is: the mean over the parts that are not quiet, brought to -14 dB
    double sum = 0.0;
    size_t used = 0;
    constexpr size_t part = static_cast<size_t>(kRate) * 2 * 4 / 10;
    for (size_t i = 0; i + part <= song.pcm.size(); i += part) {
        double e = 0.0;
        for (size_t k = i; k < i + part; k += 2)
            e += song.pcm[k] * song.pcm[k] + song.pcm[k + 1] * song.pcm[k + 1];
        e /= static_cast<double>(part);
        if (e > 0.0016) { // -28 dB
            sum += e;
            ++used;
        }
    }
    if (used > 0)
        song.level = static_cast<float>(std::clamp(0.1995 / std::sqrt(sum / static_cast<double>(used)), 0.5, 2.0));
}

// Decodes anything Windows can (WAV, MP3, M4A, FLAC...) to 48 kHz stereo float.
inline std::shared_ptr<Song> decode_song(const std::wstring& path, std::string& error)
{
    HRESULT hr = MFStartup(MF_VERSION, MFSTARTUP_LITE);
    if (FAILED(hr)) {
        error = hr_text("MFStartup", hr);
        return nullptr;
    }
    struct Shutdown {
        ~Shutdown() { MFShutdown(); }
    } shutdown;

    ComPtr<IMFSourceReader> reader;
    hr = MFCreateSourceReaderFromURL(path.c_str(), nullptr, &reader);
    if (FAILED(hr)) {
        error = hr_text("opening the song", hr);
        return nullptr;
    }
    constexpr DWORD stream = static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM);
    reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS), FALSE);
    reader->SetStreamSelection(stream, TRUE);

    ComPtr<IMFMediaType> want;
    MFCreateMediaType(&want);
    want->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
    want->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_Float);
    want->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2);
    want->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, kRate);
    want->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 32);
    want->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, 8);
    want->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, kRate * 8);
    hr = reader->SetCurrentMediaType(stream, nullptr, want.Get());
    if (FAILED(hr)) {
        error = hr_text("converting the song to 48 kHz stereo", hr);
        return nullptr;
    }

    auto song = std::make_shared<Song>();
    constexpr size_t max_floats = static_cast<size_t>(kRate) * 2 * 60 * 15; // 15 minutes
    for (;;) {
        DWORD flags = 0;
        ComPtr<IMFSample> sample;
        hr = reader->ReadSample(stream, 0, nullptr, &flags, nullptr, &sample);
        if (FAILED(hr)) {
            error = hr_text("reading the song", hr);
            return nullptr;
        }
        if (sample) {
            ComPtr<IMFMediaBuffer> buf;
            BYTE* data = nullptr;
            DWORD len = 0;
            if (SUCCEEDED(sample->ConvertToContiguousBuffer(&buf)) &&
                SUCCEEDED(buf->Lock(&data, nullptr, &len))) {
                const size_t n = len / sizeof(float);
                const size_t old = song->pcm.size();
                song->pcm.resize(old + n);
                std::memcpy(song->pcm.data() + old, data, n * sizeof(float));
                buf->Unlock();
            }
        }
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM)
            break;
        if (song->pcm.size() > max_floats) {
            error = "the song is longer than 15 minutes";
            return nullptr;
        }
    }
    song->pcm.resize(song->pcm.size() / 2 * 2);
    if (song->pcm.empty()) {
        error = "the song has no audio";
        return nullptr;
    }
    even_out(*song);
    return song;
}

struct ClockInfo {
    bool device_ok = false;
    bool playing = false;
    double position = 0.0; // song seconds being heard now
    double length = 0.0;
    double buffer_ms = 0.0;     // written but not heard yet
    double clock_noise_ms = 0.0; // how far the last raw reading was from the smoothed clock
    uint32_t underruns = 0;
    uint32_t reopens = 0;
};

class AudioEngine {
public:
    ~AudioEngine() { shutdown(); }

    void start()
    {
        if (thread_.joinable())
            return;
        quit_ = false;
        wake_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        thread_ = guarded("the sound", [this] { run(); });
    }

    void shutdown()
    {
        quit_ = true;
        if (wake_)
            SetEvent(wake_);
        if (thread_.joinable())
            thread_.join();
        if (wake_)
            CloseHandle(wake_);
        wake_ = nullptr;
    }

    void set_song(std::shared_ptr<Song> song)
    {
        std::lock_guard lock(m_);
        song_ = std::move(song);
        playing_ = false;
        cursor_ = 0;
    }

    // from may be negative: a silent lead-in during which the clock already runs.
    bool play(double from)
    {
        std::lock_guard lock(m_);
        if (!song_)
            return false;
        cursor_ = std::llround(from * kRate);
        playing_ = true;
        return true;
    }
    void pause(bool on)
    {
        std::lock_guard lock(m_);
        if (song_)
            playing_ = !on;
    }
    void stop()
    {
        std::lock_guard lock(m_);
        playing_ = false;
        cursor_ = 0;
    }
    void set_volume(float v)
    {
        std::lock_guard lock(m_);
        volume_ = std::clamp(v, 0.0f, 1.5f);
    }
    // The crowd: a sound that goes round and round at a level of its own, and single cheers over it.
    void set_crowd(std::shared_ptr<Song> loop, std::vector<std::shared_ptr<Song>> cheers)
    {
        std::lock_guard lock(m_);
        crowd_ = std::move(loop);
        cheers_ = std::move(cheers);
        crowd_at_ = 0;
        shouts_.clear();
    }
    // What sounds at this moment of the song, as 32 bars from low to high notes, each 0 to 1. False: nothing sounds.
    bool bars(double at, std::array<float, 32>& out) const
    {
        std::shared_ptr<Song> song;
        {
            std::lock_guard lock(m_);
            if (!playing_ || !song_)
                return false;
            song = song_; // kept alive while it is read; its samples never change
        }
        constexpr int N = 4096;
        static thread_local std::vector<std::complex<float>> x(N);
        const int64_t from = std::llround(at * kRate) - N / 2;
        for (int i = 0; i < N; ++i) {
            const int64_t f = from + i;
            const float s = f >= 0 && f < song->frames() ? song->pcm[static_cast<size_t>(f) * 2] + song->pcm[static_cast<size_t>(f) * 2 + 1] : 0.0f;
            x[i] = s * 0.5f * song->level * (0.5f - 0.5f * std::cos(6.2831853f * static_cast<float>(i) / N));
        }
        for (int i = 1, j = 0; i < N; ++i) { // the usual fast Fourier transform, in place
            int bit = N >> 1;
            for (; j & bit; bit >>= 1)
                j ^= bit;
            j ^= bit;
            if (i < j)
                std::swap(x[i], x[j]);
        }
        for (int len = 2; len <= N; len <<= 1) {
            const std::complex<float> step = std::polar(1.0f, -6.2831853f / static_cast<float>(len));
            for (int i = 0; i < N; i += len) {
                std::complex<float> w = 1.0f;
                for (int k = 0; k < len / 2; ++k, w *= step) {
                    const auto a = x[i + k], b = x[i + k + len / 2] * w;
                    x[i + k] = a + b;
                    x[i + k + len / 2] = a - b;
                }
            }
        }
        constexpr float bin = static_cast<float>(kRate) / N;
        for (int b = 0; b < 32; ++b) {
            const float lo = 45.0f * std::pow(280.0f, static_cast<float>(b) / 32), hi = 45.0f * std::pow(280.0f, static_cast<float>(b + 1) / 32);
            float most = 0.0f;
            for (int k = static_cast<int>(lo / bin + 0.5f); k <= std::max(static_cast<int>(lo / bin + 0.5f), static_cast<int>(hi / bin)); ++k)
                most = std::max(most, std::abs(x[k]) * 4.0f / N);
            // High notes are always weaker: 3 dB an octave evens that out, as on most displays of this kind
            const float db = 20.0f * std::log10(most + 1e-6f) + 3.0f * std::log2(std::sqrt(lo * hi) / 200.0f);
            out[b] = std::clamp((db + 50.0f) / 42.0f, 0.0f, 1.0f);
        }
        return true;
    }
    void set_crowd_level(float v)
    {
        std::lock_guard lock(m_);
        crowd_level_ = std::clamp(v, 0.0f, 1.0f);
    }
    void cheer(size_t which, float v)
    {
        std::lock_guard lock(m_);
        if (which < cheers_.size() && cheers_[which] && shouts_.size() < 4)
            shouts_.push_back({cheers_[which], 0, std::clamp(v, 0.0f, 1.0f)});
    }
    void hush_crowd(bool on) // while nobody runs the show: the game's own pause menu
    {
        std::lock_guard lock(m_);
        crowd_hushed_ = on;
    }
    float crowd_now() const
    {
        std::lock_guard lock(m_);
        return crowd_gain_ * crowd_open_;
    }
    // How often somebody else turned our stream down, and how far the last time
    int repairs() const { return repairs_; }
    float turned_down() const { return turned_down_; }
    void mute() // for good: the tests run silently
    {
        std::lock_guard lock(m_);
        muted_ = true;
    }
    // A short tick, mixed in with the next buffer (hit and miss feedback).
    void blip(float hz, float volume)
    {
        std::lock_guard lock(m_);
        blip_hz_ = hz;
        blip_vol_ = std::clamp(volume, 0.0f, 1.0f);
        blip_left_ = kRate * 35 / 1000;
    }

    // Song seconds heard at QPC time t. False while nothing plays there.
    bool song_time_at(double t, double& out) const
    {
        std::lock_guard lock(m_);
        return song_time_locked(t, out);
    }

    ClockInfo info() const
    {
        std::lock_guard lock(m_);
        ClockInfo i;
        i.device_ok = device_ok_;
        i.length = song_ ? static_cast<double>(song_->frames()) / kRate : 0.0;
        double pos = 0.0;
        i.playing = song_time_locked(qpc_seconds(), pos);
        i.position = i.playing ? pos : static_cast<double>(cursor_) / kRate;
        if (have_clock_)
            i.buffer_ms = (static_cast<double>(written_) / kRate - (qpc_seconds() + offset_)) * 1000.0;
        i.clock_noise_ms = noise_ms_;
        i.underruns = underruns_;
        i.reopens = reopens_;
        return i;
    }

private:
    struct Block {
        int64_t dev;    // first device frame of the block
        int64_t frames;
        int64_t song;   // song frame at dev
        bool playing;
    };

    bool song_time_locked(double t, double& out) const
    {
        if (!have_clock_ || blocks_.empty())
            return false;
        const double dev = (t + offset_) * kRate;
        const Block* hit = nullptr;
        for (auto it = blocks_.rbegin(); it != blocks_.rend(); ++it) {
            if (dev >= static_cast<double>(it->dev)) {
                hit = &*it;
                break;
            }
        }
        if (!hit || !hit->playing)
            return false;
        out = (static_cast<double>(hit->song) + (dev - static_cast<double>(hit->dev))) / kRate;
        return true;
    }

    void run()
    {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        DWORD task = 0;
        HANDLE mm = AvSetMmThreadCharacteristicsW(L"Pro Audio", &task);
        bool first = true;
        while (!quit_) {
            if (!first) {
                std::lock_guard lock(m_);
                ++reopens_;
            }
            first = false;
            render_until_lost();
            {
                std::lock_guard lock(m_);
                device_ok_ = false;
                have_clock_ = false;
                blocks_.clear();
            }
            if (!quit_)
                WaitForSingleObject(wake_, 500); // the device went away: try the new default one
        }
        if (mm)
            AvRevertMmThreadCharacteristics(mm);
        CoUninitialize();
    }

    void render_until_lost()
    {
        ComPtr<IMMDeviceEnumerator> devices;
        ComPtr<IMMDevice> device;
        ComPtr<IAudioClient> client;
        ComPtr<IAudioRenderClient> render;
        ComPtr<IAudioClock> clock;
        ComPtr<IAudioSessionControl> session; // our own, so that the game's can be turned down without it
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&devices))) ||
            FAILED(devices->GetDefaultAudioEndpoint(eRender, eConsole, &device)) ||
            FAILED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                    reinterpret_cast<void**>(client.GetAddressOf()))))
            return;
        WAVEFORMATEX fmt{};
        fmt.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
        fmt.nChannels = 2;
        fmt.nSamplesPerSec = kRate;
        fmt.wBitsPerSample = 32;
        fmt.nBlockAlign = 8;
        fmt.nAvgBytesPerSec = kRate * 8;
        constexpr DWORD flags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
                                AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
        // 40 ms: enough to ride out a busy CPU. It adds no error, the clock counts it.
        if (FAILED(client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, 400000, 0, &fmt, &kOurSession)))
            return;
        HANDLE ready = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        struct Close {
            HANDLE h;
            ~Close() { CloseHandle(h); }
        } close{ready};
        UINT32 size = 0;
        UINT64 clock_hz = 0;
        if (FAILED(client->SetEventHandle(ready)) || FAILED(client->GetBufferSize(&size)) ||
            FAILED(client->GetService(IID_PPV_ARGS(&render))) ||
            FAILED(client->GetService(IID_PPV_ARGS(&session))) || FAILED(session->SetGroupingParam(&kOurSession, nullptr)) ||
            FAILED(client->GetService(IID_PPV_ARGS(&clock))) || FAILED(clock->GetFrequency(&clock_hz)) ||
            clock_hz == 0)
            return;
        {
            std::lock_guard lock(m_);
            blocks_.clear();
            written_ = 0;
            have_clock_ = false;
            device_ok_ = true;
        }
        if (!fill(client.Get(), render.Get(), size) || FAILED(client->Start()))
            return;
        ComPtr<ISimpleAudioVolume> loud;
        client->GetService(IID_PPV_ARGS(&loud));
        double next_default_check = qpc_seconds() + 1.0, next_loud = 0.0;
        while (!quit_) {
            WaitForSingleObject(ready, 100);
            if (!fill(client.Get(), render.Get(), size))
                break;
            UINT64 pos = 0, qpc100 = 0;
            if (FAILED(clock->GetPosition(&pos, &qpc100)))
                break;
            if (pos > 0)
                take_clock(static_cast<double>(pos) / static_cast<double>(clock_hz),
                           static_cast<double>(qpc100) * 1e-7);
            // Nobody turns our stream down: it has a volume of its own on the mod's sound page.
            if (loud && qpc_seconds() >= next_loud) {
                next_loud = qpc_seconds() + 0.25;
                float is = 1.0f;
                BOOL off = FALSE;
                if (SUCCEEDED(loud->GetMasterVolume(&is)) && is < 0.99f) {
                    loud->SetMasterVolume(1.0f, nullptr);
                    turned_down_ = is;
                    ++repairs_;
                }
                if (SUCCEEDED(loud->GetMute(&off)) && off) {
                    loud->SetMute(FALSE, nullptr);
                    turned_down_ = 0.0f;
                    ++repairs_;
                }
            }
            // Follow the default device when the user switches outputs.
            if (qpc_seconds() >= next_default_check) {
                next_default_check = qpc_seconds() + 1.0;
                ComPtr<IMMDevice> now;
                LPWSTR a = nullptr, b = nullptr;
                bool moved = false;
                if (SUCCEEDED(devices->GetDefaultAudioEndpoint(eRender, eConsole, &now)) &&
                    SUCCEEDED(now->GetId(&a)) && SUCCEEDED(device->GetId(&b)))
                    moved = std::wcscmp(a, b) != 0;
                CoTaskMemFree(a);
                CoTaskMemFree(b);
                if (moved)
                    break;
            }
        }
        client->Stop();
    }

    // The device clock against QPC. The two drift by parts per million, single readings
    // jitter by up to a period: a slow average follows the first and drops the second.
    void take_clock(double dev_seconds, double qpc)
    {
        const double raw = dev_seconds - qpc;
        std::lock_guard lock(m_);
        const double off_by = raw - offset_;
        if (!have_clock_ || std::abs(off_by) > 0.030) {
            offset_ = raw;
            have_clock_ = true;
            settle_ = 0;
        } else {
            noise_ms_ = off_by * 1000.0;
            ++settle_;
            const double k = std::max(0.01, 1.0 / (settle_ + 1.0));
            offset_ += off_by * k;
        }
    }

    static float soft(float x) // up to 0.8 as it is, above that rounded off instead of cut
    {
        const float a = std::abs(x);
        return a <= 0.8f ? x : std::copysign(0.8f + 0.2f * std::tanh((a - 0.8f) / 0.2f), x);
    }
    bool fill(IAudioClient* client, IAudioRenderClient* render, UINT32 size)
    {
        UINT32 queued = 0;
        if (FAILED(client->GetCurrentPadding(&queued)))
            return false;
        const UINT32 n = size - queued;
        if (n == 0)
            return true;
        BYTE* raw = nullptr;
        if (FAILED(render->GetBuffer(n, &raw)))
            return false;
        auto* out = reinterpret_cast<float*>(raw);
        {
            std::lock_guard lock(m_);
            if (queued == 0 && written_ > 0)
                ++underruns_;
            const bool on = playing_ && song_;
            const int64_t total = song_ ? song_->frames() : 0;
            blocks_.push_back({written_, n, cursor_, on});
            while (blocks_.size() > 256)
                blocks_.pop_front();
            for (UINT32 i = 0; i < n; ++i) {
                float l = 0.0f, r = 0.0f;
                const int64_t f = cursor_ + i;
                // The volume follows its target over a few ms, so changes do not click.
                gain_ += (volume_ - gain_) * 0.002f;
                if (on && f >= 0 && f < total) {
                    l = song_->pcm[static_cast<size_t>(f) * 2] * gain_ * song_->level;
                    r = song_->pcm[static_cast<size_t>(f) * 2 + 1] * gain_ * song_->level;
                }
                crowd_gain_ += (crowd_level_ - crowd_gain_) * (crowd_level_ > crowd_gain_ ? 0.00008f : 0.00004f);
                crowd_open_ += ((crowd_hushed_ ? 0.0f : 1.0f) - crowd_open_) * 0.0008f;
                if (crowd_ && crowd_->frames() > 0 && crowd_gain_ > 0.0005f) {
                    const float k = crowd_gain_ * crowd_open_;
                    l += crowd_->pcm[static_cast<size_t>(crowd_at_) * 2] * k;
                    r += crowd_->pcm[static_cast<size_t>(crowd_at_) * 2 + 1] * k;
                    if (!crowd_hushed_ && ++crowd_at_ >= crowd_->frames())
                        crowd_at_ = 0;
                }
                for (auto& s : shouts_) {
                    if (crowd_hushed_ && crowd_open_ < 0.001f)
                        break;
                    if (s.at < s.sound->frames()) {
                        l += s.sound->pcm[static_cast<size_t>(s.at) * 2] * s.v * crowd_open_;
                        r += s.sound->pcm[static_cast<size_t>(s.at) * 2 + 1] * s.v * crowd_open_;
                        ++s.at;
                    }
                }
                if (blip_left_ > 0) {
                    const int age = kRate * 35 / 1000 - blip_left_;
                    const float env = static_cast<float>(blip_left_) / (kRate * 35 / 1000.0f);
                    const float s = std::sin(6.2831853f * blip_hz_ * static_cast<float>(age) / kRate) * env * env * blip_vol_;
                    l += s;
                    r += s;
                    --blip_left_;
                }
                if (muted_)
                    l = r = 0.0f;
                out[i * 2] = soft(l);
                out[i * 2 + 1] = soft(r);
            }
            std::erase_if(shouts_, [](const Shout& s) { return s.at >= s.sound->frames(); });
            written_ += n;
            if (on) {
                cursor_ += n;
                if (cursor_ > total + kRate) // a second of silence after the end, then stop
                    playing_ = false;
            }
        }
        return SUCCEEDED(render->ReleaseBuffer(n, 0));
    }

    std::atomic<int> repairs_{0};
    std::atomic<float> turned_down_{1.0f};
    mutable std::mutex m_;
    std::thread thread_;
    std::atomic<bool> quit_{false};
    HANDLE wake_ = nullptr;

    struct Shout {
        std::shared_ptr<Song> sound;
        int64_t at;
        float v;
    };
    std::shared_ptr<Song> crowd_;
    std::vector<std::shared_ptr<Song>> cheers_;
    std::vector<Shout> shouts_;
    int64_t crowd_at_ = 0;
    float crowd_level_ = 0.0f, crowd_gain_ = 0.0f, crowd_open_ = 1.0f;
    bool crowd_hushed_ = false;
    std::shared_ptr<Song> song_;
    std::deque<Block> blocks_;
    int64_t written_ = 0; // device frames written
    int64_t cursor_ = 0;  // next song frame to write
    bool playing_ = false;
    bool muted_ = false;
    bool device_ok_ = false;
    bool have_clock_ = false;
    double offset_ = 0.0; // device seconds minus QPC seconds
    double noise_ms_ = 0.0;
    int settle_ = 0;
    float volume_ = 0.8f;
    float gain_ = 0.8f;
    float blip_hz_ = 0.0f;
    float blip_vol_ = 0.0f;
    int blip_left_ = 0;
    uint32_t underruns_ = 0;
    uint32_t reopens_ = 0;
};

} // namespace festival
