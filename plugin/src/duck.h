// Turns the game's own sound down while a song plays: whatever music a place has, wherever it comes from.
// The sliders of Windows' volume mixer belong to the player. The game is turned down by the volume of its channels, which
// no slider shows, and our song takes over the level and the mute of the game's slider, also when it is moved in a song.
// Only this program's sound sessions are touched, never another program's.
// Windows may remember the channels too, so a note is left in a file while they are down: after a crash they are put back next time.
#pragma once
#include <audioclient.h>
#include <audiopolicy.h>
#include <endpointvolume.h>
#include <mmdeviceapi.h>
#include <windows.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <exception>
#include <cstdio>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace festival {

// A thread of ours. An error that got out of one would close the game without a word; here it ends that thread only.
inline std::function<void(const std::string&)> g_thread_trouble;
template <class F>
std::thread guarded(const char* what, F work)
{
    return std::thread([what, work = std::move(work)]() mutable {
        std::string why = "unknown error";
        try {
            work();
            return;
        } catch (const std::exception& e) {
            why = e.what();
        } catch (...) {
        }
        if (g_thread_trouble)
            g_thread_trouble(std::string(what) + " stopped: " + why);
    });
}

// {5B2C4C0E-6B0B-4D0E-9B7C-0F3B7A6E51D1}: our own stream's session
inline constexpr GUID kOurSession = {0x5b2c4c0e, 0x6b0b, 0x4d0e, {0x9b, 0x7c, 0x0f, 0x3b, 0x7a, 0x6e, 0x51, 0xd1}};

// Our own stream: by the name Windows gives its session, which holds the number above. (Its group alone was not
// enough: in the game our song went down together with everything else, 2026-12-31.)
inline bool is_ours(IAudioSessionControl2* c)
{
    LPWSTR id = nullptr;
    bool ours = false;
    if (SUCCEEDED(c->GetSessionInstanceIdentifier(&id)) && id) {
        std::wstring s(id);
        for (auto& ch : s)
            ch = static_cast<wchar_t>(towupper(ch));
        ours = s.find(L"5B2C4C0E-6B0B-4D0E-9B7C-0F3B7A6E51D1") != std::wstring::npos;
    }
    CoTaskMemFree(id);
    GUID group{};
    return ours || (SUCCEEDED(c->GetGroupingParam(&group)) && IsEqualGUID(group, kOurSession));
}

class Duck {
public:
    std::function<void(const std::string&)> say; // set before the first call of set()
    explicit Duck(std::filesystem::path note) : note_(std::move(note))
    {
        std::ifstream f(note_);
        if (!f)
            return;
        // The game ended in the middle of a song. Version 1.0.0 moved the slider itself and wrote down "old low".
        float v = 0, low = 0;
        if (f >> v >> low && v > 0.0f && v <= 1.0f) {
            old_ = v;
            low_ = low;
        }
        put_back_ = true;
        start();
    }
    ~Duck()
    {
        {
            std::lock_guard lock(m_);
            quit_ = true;
        }
        cv_.notify_all();
        if (thread_.joinable())
            thread_.join();
    }
    // 0..1 of what the player's slider gives; 1 puts it back
    void set(float part)
    {
        {
            std::lock_guard lock(m_);
            part_ = std::clamp(part, 0.0f, 1.0f);
            ++asked_;
        }
        start();
        cv_.notify_all();
    }
    int sessions() const { return sessions_; }
    float now() const { return now_; }

private:
    struct Sound {
        Microsoft::WRL::ComPtr<ISimpleAudioVolume> v; // the slider: only read, but for our own
        Microsoft::WRL::ComPtr<IChannelAudioVolume> channels;
        Microsoft::WRL::ComPtr<IAudioMeterInformation> meter;
        std::wstring device, id;
        bool playing = false, ours = false;
    };
    using Sounds = std::vector<Sound>;
    struct Slider {
        float level = 1.0f;
        BOOL mute = FALSE;
        bool operator==(const Slider& o) const { return std::abs(level - o.level) < 0.002f && !mute == !o.mute; }
    };
    struct Followed {
        std::wstring id; // the game's session whose slider our song follows on this device
        Slider last;
    };

    void start()
    {
        if (!thread_.joinable())
            thread_ = guarded("the game's volume", [this] { run(); });
    }
    static Sounds find()
    {
        using Microsoft::WRL::ComPtr;
        Sounds out;
        ComPtr<IMMDeviceEnumerator> all;
        ComPtr<IMMDeviceCollection> devices;
        UINT count = 0;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&all))) ||
            FAILED(all->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &devices)) || FAILED(devices->GetCount(&count)))
            return out;
        for (UINT i = 0; i < count; ++i) {
            ComPtr<IMMDevice> device;
            ComPtr<IAudioSessionManager2> manager;
            ComPtr<IAudioSessionEnumerator> list;
            int n = 0;
            if (FAILED(devices->Item(i, &device)) ||
                FAILED(device->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr,
                                        reinterpret_cast<void**>(manager.GetAddressOf()))) ||
                FAILED(manager->GetSessionEnumerator(&list)) || FAILED(list->GetCount(&n)))
                continue;
            LPWSTR name = nullptr;
            const std::wstring where = SUCCEEDED(device->GetId(&name)) && name ? name : L"";
            CoTaskMemFree(name);
            for (int k = 0; k < n; ++k) {
                ComPtr<IAudioSessionControl> c;
                ComPtr<IAudioSessionControl2> c2;
                ComPtr<ISimpleAudioVolume> v;
                DWORD pid = 0;
                if (FAILED(list->GetSession(k, &c)) || FAILED(c.As(&c2)) || FAILED(c2->GetProcessId(&pid)) ||
                    pid != GetCurrentProcessId() || FAILED(c.As(&v)))
                    continue;
                Sound s;
                AudioSessionState state = AudioSessionStateInactive;
                s.playing = SUCCEEDED(c->GetState(&state)) && state == AudioSessionStateActive;
                s.v = std::move(v);
                s.ours = is_ours(c2.Get());
                s.device = where;
                LPWSTR id = nullptr;
                if (SUCCEEDED(c2->GetSessionInstanceIdentifier(&id)) && id)
                    s.id = id;
                CoTaskMemFree(id);
                c.As(&s.channels);
                c.As(&s.meter);
                out.push_back(std::move(s));
            }
        }
        return out;
    }
    static void put(const Sounds& to, float part)
    {
        for (const auto& s : to) {
            UINT32 n = 0;
            if (s.ours || !s.channels || FAILED(s.channels->GetChannelCount(&n)))
                continue;
            for (UINT32 i = 0; i < n; ++i) {
                float is = -1;
                if (FAILED(s.channels->GetChannelVolume(i, &is)) || std::abs(is - part) > 0.004f)
                    s.channels->SetChannelVolume(i, part, nullptr);
            }
        }
    }
    // Our song gets the game's slider when it is first heard on a device and whenever that slider moves. In between ours is
    // left alone: some mixers show a second slider for it, and that one is the player's as well.
    void follow(const Sounds& all)
    {
        for (const auto& us : all) {
            if (!us.ours)
                continue;
            auto& f = followed_[us.device];
            const Sound* game = nullptr;
            int best = -1;
            for (const auto& s : all) {
                if (s.ours)
                    continue;
                const int fits = (s.device == us.device ? 4 : 0) + (s.id == f.id ? 2 : 0) + (s.playing ? 1 : 0);
                if (fits > best) {
                    best = fits;
                    game = &s;
                }
            }
            Slider is;
            if (!game || FAILED(game->v->GetMasterVolume(&is.level)) || FAILED(game->v->GetMute(&is.mute)))
                continue;
            if (!f.id.empty() && is == f.last) {
                f.id = game->id;
                continue;
            }
            if (SUCCEEDED(us.v->SetMasterVolume(is.level, nullptr)) && SUCCEEDED(us.v->SetMute(is.mute, nullptr)))
                f = {game->id, is};
        }
    }
    // A slider only if it is still as low as version 1.0.0 left it, and each only once: after that it is the player's again
    void mend(const Sounds& all)
    {
        for (const auto& s : all) {
            float is = 0;
            if (!s.ours && old_ > 0 && mended_.insert(s.id).second && SUCCEEDED(s.v->GetMasterVolume(&is)) && std::abs(is - low_) < 0.02f)
                s.v->SetMasterVolume(old_, nullptr);
        }
    }
    static int games(const Sounds& all)
    {
        return static_cast<int>(std::count_if(all.begin(), all.end(), [](const Sound& s) { return !s.ours; }));
    }
    void glide(const Sounds& to, float from, float target)
    {
        for (int i = 1; i <= 10; ++i) {
            now_ = from + (target - from) * static_cast<float>(i) / 10.0f;
            put(to, now_);
            Sleep(30);
        }
    }
    void report(const Sounds& all) // what is really heard of the game now
    {
        if (!say)
            return;
        std::string s = "the game's sound is at";
        for (const auto& q : all) {
            float v = -1, part = -1, peak = -1;
            BOOL mute = FALSE;
            q.v->GetMasterVolume(&v);
            q.v->GetMute(&mute);
            if (q.channels)
                q.channels->GetChannelVolume(0, &part);
            if (q.meter)
                q.meter->GetPeakValue(&peak);
            char b[120];
            std::snprintf(b, sizeof(b), "%s %.2f (slider %.2f%s, %s, peak %.3f)", q.ours ? "; our song" : "", part, v,
                          mute ? " muted" : "", q.playing ? "playing" : "silent", peak);
            s += b;
        }
        say(s);
    }
    void run()
    {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        std::unique_lock lock(m_);
        int done = 0;
        // The game's sound comes later than we do, and not all at once: a controller's own sound can be the last.
        bool found = false;
        for (int tries = 0; put_back_ && !quit_ && tries < 90 && asked_ == 0; ++tries) {
            lock.unlock();
            const auto all = find();
            mend(all);
            put(all, 1.0f);
            found = found || games(all) > 0;
            lock.lock();
            cv_.wait_for(lock, std::chrono::seconds(2), [&] { return quit_ || asked_ != 0; });
        }
        if (found && asked_ == 0) {
            put_back_ = false;
            forget();
        }
        int looks = 0;
        while (true) {
            const auto news = [&] { return quit_ || asked_ != done; };
            if (!down_)
                cv_.wait(lock, news);
            else if (!cv_.wait_for(lock, std::chrono::milliseconds(400), news)) {
                // While it is down it is kept down: the game may open a new stream
                lock.unlock();
                const auto all = find();
                put(all, now_);
                follow(all);
                sessions_ = games(all);
                if (++looks == 5)
                    report(all);
                lock.lock();
                continue;
            }
            const bool ending = quit_;
            done = asked_;
            const float part = ending ? 1.0f : part_;
            lock.unlock();
            if (part < 1.0f || down_) {
                const auto all = find();
                sessions_ = games(all);
                looks = 0;
                if (put_back_) // a song before that was done
                    mend(all);
                if (part < 1.0f)
                    follow(all);
                if (part < 1.0f && !down_ && sessions_ > 0) {
                    std::error_code ec;
                    std::filesystem::create_directories(note_.parent_path(), ec);
                    std::ofstream f(note_, std::ios::trunc);
                    f << "channels\n";
                    f.close();
                    if (f) { // without the note nothing is turned down
                        down_ = true;
                        put_back_ = false;
                        glide(all, 1.0f, part);
                    } else {
                        forget();
                    }
                } else if (part < 1.0f && down_) {
                    glide(all, now_, part);
                } else if (down_) {
                    glide(all, now_, 1.0f);
                    down_ = false;
                    forget();
                }
            }
            lock.lock();
            if (ending)
                break;
        }
        lock.unlock();
        CoUninitialize();
    }
    void forget()
    {
        std::error_code ec;
        std::filesystem::remove(note_, ec);
    }

    std::filesystem::path note_;
    std::mutex m_;
    std::condition_variable cv_;
    std::thread thread_;
    bool quit_ = false, put_back_ = false, down_ = false;
    int asked_ = 0;
    float part_ = 1.0f, old_ = 0.0f, low_ = 0.0f; // the last two: from a note of version 1.0.0
    std::set<std::wstring> mended_;
    std::map<std::wstring, Followed> followed_;   // by device
    std::atomic<float> now_ = 1.0f;
    std::atomic<int> sessions_ = 0;
};

} // namespace festival
