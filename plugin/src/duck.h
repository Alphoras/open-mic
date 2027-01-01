// Turns the game's own sound down while a song plays: whatever music a place has, wherever it comes from.
// Only this program's sound sessions are touched, never our own stream and never another program's.
// Windows remembers a program's volume, so the old one is written to a file first: after a crash it is put back next time.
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
#include <mutex>
#include <string>
#include <thread>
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
        float v = 0, low = 0;
        if (f >> v >> low && v > 0.0f && v <= 1.0f) { // the game ended in the middle of a song
            old_ = v;
            low_ = low;
            put_back_ = true;
            start();
        }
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
    // 0..1 of what it was; 1 puts it back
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
        Microsoft::WRL::ComPtr<ISimpleAudioVolume> v;
        Microsoft::WRL::ComPtr<IAudioMeterInformation> meter;
        bool playing = false;
    };
    using Sounds = std::vector<Sound>;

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
            for (int k = 0; k < n; ++k) {
                ComPtr<IAudioSessionControl> c;
                ComPtr<IAudioSessionControl2> c2;
                ComPtr<ISimpleAudioVolume> v;
                DWORD pid = 0;
                if (FAILED(list->GetSession(k, &c)) || FAILED(c.As(&c2)) || FAILED(c2->GetProcessId(&pid)) ||
                    pid != GetCurrentProcessId() || FAILED(c.As(&v)) || is_ours(c2.Get()))
                    continue;
                Sound s;
                AudioSessionState state = AudioSessionStateInactive;
                s.playing = SUCCEEDED(c->GetState(&state)) && state == AudioSessionStateActive;
                s.v = std::move(v);
                c.As(&s.meter);
                out.push_back(std::move(s));
            }
        }
        return out;
    }
    static void put(const Sounds& to, float v)
    {
        for (const auto& s : to) {
            float is = -1;
            if (FAILED(s.v->GetMasterVolume(&is)) || std::abs(is - v) > 0.004f)
                s.v->SetMasterVolume(v, nullptr);
        }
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
            float v = -1, peak = -1;
            q.v->GetMasterVolume(&v);
            if (q.meter)
                q.meter->GetPeakValue(&peak);
            char b[80];
            std::snprintf(b, sizeof(b), " %.2f (%s, peak %.3f)", v, q.playing ? "playing" : "silent", peak);
            s += b;
        }
        say(s);
    }
    void run()
    {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        std::unique_lock lock(m_);
        int done = 0;
        for (int tries = 0; put_back_ && !quit_ && tries < 90 && asked_ == 0; ++tries) { // the game's sound comes later than we do
            lock.unlock();
            const auto all = find();
            for (const auto& s : all) { // only one that is still as low as we left it
                float is = 0;
                if (SUCCEEDED(s.v->GetMasterVolume(&is)) && std::abs(is - low_) < 0.02f)
                    s.v->SetMasterVolume(old_, nullptr);
            }
            lock.lock();
            if (!all.empty()) {
                put_back_ = false;
                forget();
                break;
            }
            cv_.wait_for(lock, std::chrono::seconds(2));
        }
        int looks = 0;
        while (true) {
            const auto news = [&] { return quit_ || asked_ != done; };
            if (!down_)
                cv_.wait(lock, news);
            else if (!cv_.wait_for(lock, std::chrono::milliseconds(400), news)) {
                // While it is down it is kept down: the game may open a new stream or set its own level again
                lock.unlock();
                const auto all = find();
                put(all, now_);
                sessions_ = static_cast<int>(all.size());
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
                sessions_ = static_cast<int>(all.size());
                looks = 0;
                if (part < 1.0f && !down_ && !all.empty()) {
                    if (!put_back_) { // the level of what is playing
                        old_ = 0;
                        for (const bool playing : {true, false})
                            for (const auto& s : all) {
                                float v = 0;
                                if (old_ <= 0 && s.playing == playing && SUCCEEDED(s.v->GetMasterVolume(&v)))
                                    old_ = v;
                            }
                        if (old_ <= 0) // turned off by the user: stays off, nothing to do
                            old_ = 1.0f, all_off_ = true;
                        else
                            all_off_ = false;
                    }
                    std::error_code ec;
                    std::filesystem::create_directories(note_.parent_path(), ec);
                    std::ofstream f(note_, std::ios::trunc);
                    f << old_ << " " << old_ * part << "\n";
                    f.close();
                    if (f && !all_off_) { // without the note nothing is turned down
                        down_ = true;
                        put_back_ = false;
                        glide(all, old_, old_ * part);
                    } else {
                        forget();
                    }
                } else if (part < 1.0f && down_) {
                    std::ofstream(note_, std::ios::trunc) << old_ << " " << old_ * part << "\n";
                    glide(all, now_, old_ * part);
                } else if (down_) {
                    glide(all, now_, old_);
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
    bool quit_ = false, put_back_ = false, down_ = false, all_off_ = false;
    int asked_ = 0;
    float part_ = 1.0f, old_ = 1.0f, low_ = 0.0f;
    std::atomic<float> now_ = 1.0f;
    std::atomic<int> sessions_ = 0;
};

} // namespace festival
