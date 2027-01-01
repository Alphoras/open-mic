// The radio's songs, played straight out of the player's own audio.rpf. Nothing is copied or unlocked: the songs lie
// there as plain Opus sound, and Windows has a decoder for that.
//
// The mod comes with a list of where each song starts (festival/radio_places.txt) and two numbers that tell the song
// apart. Both are checked before a song is used. Where they do not fit, the game has another version: then the file is
// searched once, in the background, and what was found is remembered. A song that is not there is left out.
//
// The file is only read, and opened so that the game can do with it what it likes. All of it happens on our own threads.
#pragma once

#include "audio_engine.h"

#include <mferror.h>
#include <mftransform.h>

#include <filesystem>
#include <fstream>
#include <functional>
#include <sstream>
#include <unordered_map>

namespace festival {

// What one sound in audio.rpf says about itself. It starts with ADAT and a table of its parts; the format part has the
// number of blocks, the block size, the channels, the sound's own number and its length.
struct RadioHead {
    uint32_t mark = 0, length = 0, blocks = 0;
    size_t data = 0, size = 0; // where its blocks start, and how big all of it is
};
constexpr size_t kRadioHead = 4096; // the table and the format are always within this
constexpr uint32_t kRadioBlock = 0x80000, kRadioPacket = 0x800;
constexpr size_t kRadioBiggest = size_t{64} << 20;

inline bool read_radio_head(const uint8_t* a, size_t n, RadioHead& out)
{
    const auto u32 = [&](size_t o) {
        uint32_t x = 0;
        if (o + 4 <= n)
            std::memcpy(&x, a + o, 4);
        return x;
    };
    if (n < 0x30 || std::memcmp(a, "ADAT", 4) != 0)
        return false;
    const size_t end = u32(12);
    if (end < 0x30 || end > 0x800 || end > n)
        return false;
    size_t format = 0, data = 0, size = 0;
    for (size_t o = 0x28; o + 8 <= end; o += 8) {
        const uint32_t where = u32(o) & 0x1fffffff, what = u32(o + 4);
        if (what >> 24 == 0x48 && !format)
            format = where;
        else if (what >> 24 == 0x55 && !data) {
            data = where;
            size = size_t{what & 0xffffff} * 16; // counted in 16 bytes
        }
    }
    if (!format || !data || format + 20 > n || u32(format + 4) != kRadioBlock)
        return false;
    out.blocks = u32(format);
    out.mark = u32(format + 12);
    out.length = u32(format + 16);
    out.data = data;
    out.size = data + size;
    return out.blocks > 0 && out.blocks <= 128 && size > kRadioPacket && out.size <= kRadioBiggest;
}

struct FileHandle {
    HANDLE h = INVALID_HANDLE_VALUE;
    FileHandle(const std::wstring& path, DWORD flags)
        : h(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, flags, nullptr))
    {
    }
    ~FileHandle()
    {
        if (ok())
            CloseHandle(h);
    }
    FileHandle(const FileHandle&) = delete;
    FileHandle& operator=(const FileHandle&) = delete;
    bool ok() const { return h != INVALID_HANDLE_VALUE; }
    uint64_t size() const
    {
        LARGE_INTEGER s{};
        return GetFileSizeEx(h, &s) ? static_cast<uint64_t>(s.QuadPart) : 0;
    }
    uint64_t changed() const
    {
        FILETIME t{};
        GetFileTime(h, nullptr, nullptr, &t);
        return uint64_t{t.dwHighDateTime} << 32 | t.dwLowDateTime;
    }
    size_t read(uint64_t at, void* to, size_t n) const // how much of it there was
    {
        size_t got = 0;
        while (got < n) {
            OVERLAPPED o{};
            o.Offset = static_cast<DWORD>(at + got);
            o.OffsetHigh = static_cast<DWORD>((at + got) >> 32);
            DWORD part = 0;
            if (!ReadFile(h, static_cast<uint8_t*>(to) + got, static_cast<DWORD>(std::min<size_t>(n - got, 1u << 30)), &part, &o) || part == 0)
                break;
            got += part;
        }
        return got;
    }
};

// Opus packets of 20 ms to 48 kHz stereo, with the decoder that comes with Windows
inline std::shared_ptr<Song> decode_opus(const std::vector<uint8_t>& a, const std::vector<std::pair<size_t, size_t>>& packets, std::string& error)
{
    HRESULT hr = MFStartup(MF_VERSION, MFSTARTUP_LITE);
    if (FAILED(hr)) {
        error = hr_text("MFStartup", hr);
        return nullptr;
    }
    struct Shutdown {
        ~Shutdown() { MFShutdown(); }
    } shutdown;

    static const HMODULE dll = LoadLibraryExW(L"MSOpusDecoder.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32); // stays loaded
    using GetClass = HRESULT(WINAPI*)(REFCLSID, REFIID, void**);
    const auto get_class = dll ? reinterpret_cast<GetClass>(reinterpret_cast<void*>(GetProcAddress(dll, "DllGetClassObject"))) : nullptr;
    constexpr GUID decoder_id = {0x63e17c10, 0x2d43, 0x4c42, {0x8f, 0xe3, 0x8d, 0x8b, 0x63, 0xe4, 0x6a, 0x6a}};
    ComPtr<IClassFactory> factory;
    ComPtr<IMFTransform> d;
    if (!get_class || FAILED(get_class(decoder_id, IID_PPV_ARGS(&factory))) || FAILED(factory->CreateInstance(nullptr, IID_PPV_ARGS(&d)))) {
        error = "Windows has no Opus decoder here";
        return nullptr;
    }
    // OpusHead: stereo, 48 kHz, and the first 312 samples are not part of the song (without that it is 6.5 ms late)
    const uint8_t head[19] = {'O', 'p', 'u', 's', 'H', 'e', 'a', 'd', 1, 2, 0x38, 1, 0x80, 0xbb, 0, 0, 0, 0, 0};
    GUID opus = MFAudioFormat_Base;
    opus.Data1 = 0x704f;
    ComPtr<IMFMediaType> in, out;
    hr = MFCreateMediaType(&in);
    if (SUCCEEDED(hr)) {
        in->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
        in->SetGUID(MF_MT_SUBTYPE, opus);
        in->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2);
        in->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, kRate);
        in->SetBlob(MF_MT_USER_DATA, head, sizeof(head));
        hr = d->SetInputType(0, in.Get(), 0);
    }
    for (DWORD i = 0; SUCCEEDED(hr); ++i) { // float is what we play
        out.Reset();
        hr = d->GetOutputAvailableType(0, i, &out);
        GUID kind{};
        UINT32 channels = 0, rate = 0;
        if (SUCCEEDED(hr) && SUCCEEDED(out->GetGUID(MF_MT_SUBTYPE, &kind)) && kind == MFAudioFormat_Float &&
            SUCCEEDED(out->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &channels)) && channels == 2 &&
            SUCCEEDED(out->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &rate)) && rate == kRate)
            break;
    }
    if (SUCCEEDED(hr))
        hr = d->SetOutputType(0, out.Get(), 0);
    ComPtr<IMFSample> got;
    ComPtr<IMFMediaBuffer> room;
    if (SUCCEEDED(hr))
        hr = MFCreateSample(&got);
    if (SUCCEEDED(hr))
        hr = MFCreateMemoryBuffer(1 << 20, &room);
    if (SUCCEEDED(hr))
        hr = got->AddBuffer(room.Get());
    if (FAILED(hr)) {
        error = hr_text("setting up the Opus decoder", hr);
        return nullptr;
    }

    auto song = std::make_shared<Song>();
    song->pcm.reserve(packets.size() * 960 * 2);
    const auto pull = [&]() -> HRESULT {
        for (;;) {
            room->SetCurrentLength(0);
            MFT_OUTPUT_DATA_BUFFER x{};
            x.pSample = got.Get();
            DWORD status = 0;
            const HRESULT r = d->ProcessOutput(0, 1, &x, &status);
            if (x.pEvents)
                x.pEvents->Release();
            if (r == MF_E_TRANSFORM_NEED_MORE_INPUT)
                return S_OK;
            if (FAILED(r))
                return r;
            BYTE* y = nullptr;
            DWORD len = 0;
            if (const HRESULT l = room->Lock(&y, nullptr, &len); FAILED(l))
                return l;
            const size_t old = song->pcm.size(), n = len / sizeof(float);
            song->pcm.resize(old + n);
            std::memcpy(song->pcm.data() + old, y, n * sizeof(float));
            room->Unlock();
            if (n == 0)
                return S_OK;
        }
    };
    LONGLONG at = 0;
    for (const auto& [from, size] : packets) {
        ComPtr<IMFSample> s;
        ComPtr<IMFMediaBuffer> b;
        BYTE* y = nullptr;
        hr = MFCreateSample(&s);
        if (SUCCEEDED(hr))
            hr = MFCreateMemoryBuffer(static_cast<DWORD>(size), &b);
        if (SUCCEEDED(hr))
            hr = b->Lock(&y, nullptr, nullptr);
        if (SUCCEEDED(hr)) {
            std::memcpy(y, a.data() + from, size);
            b->Unlock();
            b->SetCurrentLength(static_cast<DWORD>(size));
            s->AddBuffer(b.Get());
            s->SetSampleTime(at);
            s->SetSampleDuration(200000);
            at += 200000;
            hr = d->ProcessInput(0, s.Get(), 0);
        }
        if (SUCCEEDED(hr))
            hr = pull();
        if (FAILED(hr)) { // a part that is left out would shift everything after it
            error = hr_text("decoding the song", hr);
            return nullptr;
        }
    }
    d->ProcessMessage(MFT_MESSAGE_COMMAND_DRAIN, 0);
    pull();
    song->pcm.resize(song->pcm.size() / 2 * 2);
    if (song->pcm.empty()) {
        error = "the song has no audio";
        return nullptr;
    }
    even_out(*song);
    return song;
}

// One sound of audio.rpf as a song. Says no unless it is the one meant.
inline std::shared_ptr<Song> decode_radio(const std::wstring& file, uint64_t at, uint32_t mark, uint32_t length, std::string& error)
{
    std::vector<uint8_t> a(kRadioHead);
    RadioHead head;
    {
        const FileHandle f(file, 0);
        if (!f.ok()) {
            error = "the game's audio file cannot be opened (error " + std::to_string(GetLastError()) + ")";
            return nullptr;
        }
        a.resize(f.read(at, a.data(), a.size()));
        if (!read_radio_head(a.data(), a.size(), head) || head.mark != mark || head.length != length) {
            error = "the song is not where it was in the game's audio file";
            return nullptr;
        }
        a.resize(head.size);
        if (f.read(at, a.data(), a.size()) != a.size()) {
            error = "the game's audio file could not be read";
            return nullptr;
        }
    }
    const auto u32 = [&](size_t o) {
        uint32_t x = 0;
        std::memcpy(&x, a.data() + o, 4);
        return x;
    };
    std::vector<std::pair<size_t, size_t>> packets;
    for (uint32_t b = 0; b < head.blocks; ++b) {
        const size_t o = head.data + size_t{b} * kRadioBlock;
        if (o + kRadioPacket > a.size() || u32(o) != 0xffffffff || u32(o + 4) > kRadioBlock / kRadioPacket - 1) {
            error = "the song is stored in a way this version does not know";
            return nullptr;
        }
        for (uint32_t k = 0, n = u32(o + 4); k < n; ++k) {
            size_t q = o + kRadioPacket * (size_t{k} + 1);
            const size_t e = std::min(q + kRadioPacket, a.size());
            while (q + 2 < e) {
                const size_t s = a[q] | a[q + 1] << 8;
                if (s == 0 || q + 2 + s > e)
                    break;
                packets.emplace_back(q + 2, s);
                q += 2 + s;
            }
        }
    }
    if (packets.empty()) {
        error = "the song has no audio";
        return nullptr;
    }
    return decode_opus(a, packets, error);
}

// Every open file of this process with that name. The game has its audio.rpf open, wherever it is installed.
namespace open_files {

struct Entry {
    HANDLE handle;
    ULONG_PTR handles, pointers;
    ULONG access, type, attributes, reserved;
};
struct Snapshot {
    ULONG_PTR count, reserved;
    Entry entry[1];
};
inline DWORD path_of(HANDLE h, wchar_t* to, DWORD n) noexcept // a handle may be gone by now; some programs are strict about that
{
    __try {
        return GetFileType(h) == FILE_TYPE_DISK ? GetFinalPathNameByHandleW(h, to, n, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS) : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}
inline std::wstring name_of(const std::wstring& path) { return path.substr(path.find_last_of(L"\\/") + 1); }

inline std::vector<std::wstring> named(const wchar_t* name)
{
    std::vector<HANDLE> all;
    using Query = LONG(NTAPI*)(HANDLE, int, void*, ULONG, ULONG*);
    const HMODULE nt = GetModuleHandleW(L"ntdll.dll");
    const auto query = nt ? reinterpret_cast<Query>(reinterpret_cast<void*>(GetProcAddress(nt, "NtQueryInformationProcess"))) : nullptr;
    std::vector<ULONG_PTR> raw(1 << 16);
    for (int go = 0; query && go < 8; ++go) {
        ULONG need = 0;
        const auto bytes = static_cast<ULONG>(raw.size() * sizeof(ULONG_PTR));
        const LONG r = query(GetCurrentProcess(), 51 /* ProcessHandleInformation */, raw.data(), bytes, &need);
        if (r == static_cast<LONG>(0xC0000004)) { // more handles than there was room for
            raw.resize(std::max(raw.size() * 2, need / sizeof(ULONG_PTR) + 4096));
            continue;
        }
        if (r >= 0) {
            const auto* s = reinterpret_cast<const Snapshot*>(raw.data());
            const size_t most = (bytes - offsetof(Snapshot, entry)) / sizeof(Entry);
            for (size_t i = 0; i < std::min<size_t>(s->count, most); ++i)
                if (s->entry[i].access & FILE_READ_DATA)
                    all.push_back(s->entry[i].handle);
        }
        break;
    }
    // Asking a pipe that somebody waits on can take forever, so a helper asks, and is left behind where it gets stuck
    struct Work {
        std::vector<HANDLE> all;
        std::wstring name;
        std::atomic<size_t> at{0};
        std::atomic<bool> done{false};
        std::mutex m;
        std::vector<std::wstring> found;
    };
    std::vector<std::wstring> out;
    size_t from = 0;
    for (int helpers = 0; from < all.size() && helpers < 20; ++helpers) {
        auto w = std::make_shared<Work>();
        w->all = all;
        w->name = name;
        w->at = from;
        std::thread t([w] {
            std::wstring path(2048, L'\0');
            for (size_t i = w->at; i < w->all.size(); w->at = ++i) {
                const DWORD n = path_of(w->all[i], path.data(), static_cast<DWORD>(path.size()));
                if (n == 0 || n >= path.size())
                    continue;
                const std::wstring p = path.substr(0, n);
                if (_wcsicmp(name_of(p).c_str(), w->name.c_str()) == 0) {
                    std::lock_guard lock(w->m);
                    w->found.push_back(p);
                }
            }
            w->done = true;
        });
        size_t seen = w->at;
        double since = qpc_seconds();
        bool stuck = false;
        while (!w->done && !stuck) {
            Sleep(2);
            if (const size_t now = w->at; now != seen)
                seen = now, since = qpc_seconds();
            stuck = !w->done && qpc_seconds() - since > 0.5;
        }
        if (stuck) {
            HMODULE self = nullptr; // it still runs our code
            GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, reinterpret_cast<LPCWSTR>(&path_of), &self);
            t.detach();
            from = seen + 1;
        } else {
            t.join();
            from = all.size();
        }
        std::lock_guard lock(w->m);
        for (const auto& p : w->found)
            if (std::find(out.begin(), out.end(), p) == out.end())
                out.push_back(p);
    }
    return out;
}

} // namespace open_files

class RadioSongs {
public:
    enum class State { idle, looking, searching, ready, missing };
    struct Place {
        uint64_t at = 0;
        uint32_t mark = 0, length = 0;
        bool ok = false;
    };
    std::function<void(bool warn, const std::string&)> say = [](bool, const std::string&) {};
    double patience = 8.0; // the game may open its file after the scripts start; the scripts ask again later

    ~RadioSongs()
    {
        stop_ = true;
        if (thread_.joinable())
            thread_.join();
    }
    // Looks for the songs, unless that is done or under way. `again`: also if it went wrong last time.
    void start(const std::filesystem::path& list, const std::filesystem::path& memory, bool again)
    {
        {
            std::lock_guard lock(m_);
            if (state_ != State::idle && !(again && state_ == State::missing))
                return;
            if (state_ == State::missing)
                patience = 0.0; // a second look is a short one
            state_ = State::looking;
            why_.clear();
        }
        if (thread_.joinable())
            thread_.join();
        thread_ = std::thread([this, list, memory] {
            try {
                run(list, memory);
            } catch (const std::exception& e) {
                finish(State::missing, "error", e.what());
            }
        });
    }
    struct Report {
        State state;
        std::string why;               // one word for the page
        std::vector<std::string> gone; // the songs that are not there, a few hundred to a text: VISE allows 4096 letters
        int found = 0, all = 0;
        double done = 0.0;
    };
    Report report()
    {
        std::lock_guard lock(m_);
        Report r{state_, why_, {}, 0, static_cast<int>(places_.size()), done_};
        for (const auto& [id, p] : places_) {
            r.found += p.ok;
            if (!p.ok)
                (r.gone.empty() || r.gone.back().size() > 3000 ? r.gone.emplace_back() : r.gone.back()) += id + " ";
        }
        return r;
    }
    std::shared_ptr<Song> decode(const std::string& id, std::string& error)
    {
        Place p;
        std::wstring file;
        {
            std::lock_guard lock(m_);
            if (const auto it = places_.find(id); it != places_.end())
                p = it->second;
            file = file_;
        }
        if (!p.ok || file.empty()) {
            error = "this song was not found in the game";
            return nullptr;
        }
        return decode_radio(file, p.at, p.mark, p.length, error);
    }

private:
    using Places = std::unordered_map<std::string, Place>;

    void finish(State s, const char* why, const std::string& words)
    {
        {
            std::lock_guard lock(m_);
            state_ = s;
            why_ = why;
        }
        if (words != told_) // not the same again every time it is asked
            say(s == State::missing, "radio songs: " + words);
        told_ = words;
    }
    static int check(const FileHandle& f, Places& places) // how many are where the list says
    {
        int good = 0;
        std::vector<uint8_t> a(kRadioHead);
        for (auto& [id, p] : places) {
            RadioHead h;
            p.ok = p.at != 0 && read_radio_head(a.data(), f.read(p.at, a.data(), a.size()), h) && h.mark == p.mark && h.length == p.length;
            good += p.ok;
        }
        return good;
    }
    static std::string stamp(const FileHandle& f) { return std::to_string(f.size()) + " " + std::to_string(f.changed()); }

    void run(const std::filesystem::path& list, const std::filesystem::path& memory)
    {
        Places listed;
        {
            std::ifstream in(list);
            std::string line;
            while (std::getline(in, line)) { // id, start, size, the song's number, its length
                std::istringstream s(line);
                std::string id;
                uint64_t size = 0;
                Place p;
                if (s >> id >> p.at >> size >> std::hex >> p.mark >> std::dec >> p.length)
                    listed[id] = p;
            }
        }
        {
            std::lock_guard lock(m_);
            places_ = listed; // all unknown so far
        }
        if (listed.empty())
            return finish(State::missing, "list", "festival/radio_places.txt is missing or empty");

        // The file: the game's own open one. If that cannot be seen, the folders a game starts in.
        std::wstring file;
        Places places;
        int good = -1;
        bool seen = false;
        for (const double t0 = qpc_seconds(); !stop_;) {
            auto files = open_files::named(L"audio.rpf");
            if (files.empty() && qpc_seconds() - t0 >= patience * 0.5) {
                std::error_code e;
                std::wstring exe(2048, L'\0');
                exe.resize(GetModuleFileNameW(nullptr, exe.data(), static_cast<DWORD>(exe.size())));
                const auto folder = std::filesystem::path(exe).parent_path();
                for (const auto& d : {std::filesystem::current_path(e), folder, folder.parent_path()})
                    if (std::filesystem::is_regular_file(d / "audio.rpf", e))
                        files.push_back((d / "audio.rpf").wstring());
            }
            for (const auto& p : files) { // the one with most of our songs
                seen = true;
                const FileHandle f(p, 0);
                Places mine = listed;
                if (!f.ok())
                    continue;
                if (const int n = check(f, mine); n > good)
                    good = n, file = p, places = std::move(mine);
            }
            if (good >= 0 || qpc_seconds() - t0 >= patience)
                break;
            for (int i = 0; i < 100 && !stop_; ++i)
                Sleep(20);
        }
        if (stop_)
            return;
        if (good < 0)
            return finish(State::missing, seen ? "read" : "file", seen ? "the game's audio file cannot be opened" : "the game's audio file was not found");
        const int all = static_cast<int>(listed.size());
        {
            std::lock_guard lock(m_);
            file_ = file;
            places_ = places;
        }
        if (good == all)
            return finish(State::ready, "", "all " + std::to_string(all) + " are where the list says");

        // Another version of the game. Searched already?
        const FileHandle f(file, 0);
        const std::string now = stamp(f);
        {
            std::ifstream in(memory);
            std::string line;
            if (std::getline(in, line) && line == now) {
                std::string id;
                uint64_t at = 0;
                while (in >> id >> at)
                    if (const auto it = places.find(id); it != places.end() && !it->second.ok)
                        it->second.at = at;
                good = check(f, places);
                {
                    std::lock_guard lock(m_);
                    places_ = places;
                }
                return done(good, all, "remembered from an earlier search");
            }
        }
        {
            std::lock_guard lock(m_);
            state_ = State::searching;
        }
        say(false, "radio songs: " + std::to_string(all - good) + " of " + std::to_string(all) + " are somewhere else in this version of the game; searching for them");
        const double t0 = qpc_seconds();
        const bool whole = search(file, places);
        if (stop_)
            return;
        good = check(f, places);
        {
            std::lock_guard lock(m_);
            places_ = places;
        }
        if (whole) { // kept only if all of the file was read
            std::error_code e;
            std::filesystem::create_directories(memory.parent_path(), e);
            std::ofstream out(memory, std::ios::trunc);
            out << now << "\n";
            for (const auto& [id, p] : places)
                out << id << " " << (p.ok ? p.at : 0) << "\n";
        }
        char took[48];
        std::snprintf(took, sizeof(took), "searched in %.0f s%s", qpc_seconds() - t0, whole ? "" : ", not to the end");
        done(good, all, took);
    }
    void done(int good, int all, const std::string& how)
    {
        finish(good ? State::ready : State::missing, good ? "" : "version", std::to_string(good) + " of " + std::to_string(all) + " found, " + how);
    }

    // Goes through the file once for the songs that are not in their place. Songs lie on multiples of 16 bytes.
    bool search(const std::wstring& file, Places& places)
    {
        std::unordered_map<uint64_t, std::vector<Place*>> want;
        for (auto& [id, p] : places)
            if (!p.ok)
                want[uint64_t{p.mark} << 32 | p.length].push_back(&p);
        // Past the file cache, which the game needs more, and with the lowest priority for the disk
        const FileHandle f(file, FILE_FLAG_NO_BUFFERING | FILE_FLAG_SEQUENTIAL_SCAN), beside(file, 0);
        constexpr size_t part = size_t{4} << 20;
        const std::unique_ptr<void, void (*)(void*)> room(VirtualAlloc(nullptr, part, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE), [](void* p) {
            if (p)
                VirtualFree(p, 0, MEM_RELEASE);
        });
        if (!f.ok() || !beside.ok() || !room)
            return false;
        SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN);
        const auto* c = static_cast<const uint8_t*>(room.get());
        const uint64_t size = f.size();
        std::vector<uint8_t> own(kRadioHead);
        uint64_t at = 0;
        while (at < size && !want.empty() && !stop_) {
            const size_t n = f.read(at, room.get(), part);
            if (n == 0)
                break;
            for (size_t i = 0; i + 16 <= n; i += 16) {
                uint32_t word;
                std::memcpy(&word, c + i, 4);
                if (word != 0x54414441) // ADAT
                    continue;
                const uint8_t* a = c + i;
                size_t have = n - i;
                if (have < kRadioHead) { // the rest of it is in the next part
                    have = beside.read(at + i, own.data(), own.size());
                    a = own.data();
                }
                RadioHead h;
                if (!read_radio_head(a, std::min(have, kRadioHead), h) || at + i + h.size > size)
                    continue;
                if (const auto it = want.find(uint64_t{h.mark} << 32 | h.length); it != want.end()) {
                    for (Place* p : it->second)
                        p->at = at + i;
                    want.erase(it);
                }
            }
            at += n;
            std::lock_guard lock(m_);
            done_ = static_cast<double>(at) / static_cast<double>(size);
        }
        SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_END);
        return at >= size || want.empty();
    }

    std::mutex m_;
    State state_ = State::idle;
    std::string why_, told_;
    double done_ = 0.0;
    std::wstring file_;
    Places places_;
    std::atomic<bool> stop_{false};
    std::thread thread_;
};

} // namespace festival
