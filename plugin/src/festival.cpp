// festival.asi: the VISE plugin behind the Festival mod. It plays the song, knows exactly
// where in it we are, and stamps button presses with song time. Luau runs the show and scores it.
// On Kerosene the scrolling notes can follow the audio independently of script ticks.
// The plugin also assembles the band's movements for each song (moves.h).
//
// Scripts talk to it over VISE's event bus:
//   emit "festival:cmd" { cmd = ... }     hello | load path | play from | pause on | stop |
//                                         duck v (the game's own sound) | volume v | blip hz v | bind lane vk pad | listen on |
//                                         press lane down | radio again | moves who bpm first from to notes seed | poll
//   on   "festival:state"                 the answer, delivered before emit returns
//   on   "festival:radio"                 the answer to radio: whether the radio's songs are there, and which are not
// A path is a file in the scripts folder, or radio:<id> for a song in the game's own audio.rpf (radio_songs.h).
// If the script stops polling in mid-song (the game is paused, loading or frozen), the song is
// held: the state then says held and held_pos until the next play or stop.
// It touches no game memory and calls no natives.

#include <vise.h>

#include "audio_engine.h"
#include "input_poller.h"
#include "moves.h"
#include "radio_songs.h"
#ifdef OPENMIC_KEROSENE
#include "note_layer.h"
#endif

#include <atomic>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>

namespace {

constexpr const char* kVersion = "1.1.1";

using festival::AudioEngine;
using festival::InputPoller;

const vise_host_api_v1* g_host = nullptr;
vise_handle_t g_sub{};
AudioEngine* g_audio = nullptr;
#ifdef OPENMIC_KEROSENE
festival::NoteLayer g_notes;
#endif
InputPoller* g_input = nullptr;
festival::RadioSongs* g_radio = nullptr;
std::filesystem::path g_scripts;

// Seconds without a poll. In the pause menu the scripts get no turns, and the song has to stop. But the game also stands
// still for a moment now and then: the song plays on over that, unless a button that opens a menu was just pressed.
constexpr double kHoldInMenu = 0.2, kHoldAfter = 0.7;
std::atomic<double> g_last_poll{0.0}, g_held_pos{0.0};
std::atomic<bool> g_held{false};

std::mutex g_load_m;
festival::Duck* g_duck = nullptr;
std::thread g_crowd_loader;
std::atomic<bool> g_crowd_asked{false};
std::thread g_loader;
std::string g_load_state = "none"; // none | loading | ready | error
std::string g_load_error;
std::string g_load_path;

festival::moves::Maker* g_moves = nullptr;
std::thread g_mover;
std::string g_moves_state = "none", g_moves_name, g_moves_error; // none | making | ready | error; under g_load_m

vise_str_view_t view(std::string_view s) { return {s.data(), s.size()}; }

void log(vise_log_level_t level, const std::string& text)
{
    if (g_host)
        g_host->log(g_host->ctx, level, view("festival: " + text));
}

// The fields of one flat JSON object as text: strings unescaped, numbers and booleans as written.
std::map<std::string, std::string> parse_flat(std::string_view j)
{
    std::map<std::string, std::string> out;
    size_t i = 0;
    const auto space = [&] {
        while (i < j.size() && (j[i] == ' ' || j[i] == '\n' || j[i] == '\r' || j[i] == '\t'))
            ++i;
    };
    const auto text = [&]() -> std::string {
        std::string s;
        ++i;
        while (i < j.size() && j[i] != '"') {
            char c = j[i++];
            if (c == '\\' && i < j.size()) {
                c = j[i++];
                if (c == 'n')
                    c = '\n';
                else if (c == 't')
                    c = '\t';
                else if (c == 'u' && i + 4 <= j.size()) {
                    const auto code = std::strtoul(std::string(j.substr(i, 4)).c_str(), nullptr, 16);
                    i += 4;
                    if (code < 0x80) {
                        s += static_cast<char>(code);
                    } else if (code < 0x800) {
                        s += static_cast<char>(0xC0 | (code >> 6));
                        s += static_cast<char>(0x80 | (code & 0x3F));
                    } else {
                        s += static_cast<char>(0xE0 | (code >> 12));
                        s += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
                        s += static_cast<char>(0x80 | (code & 0x3F));
                    }
                    continue;
                }
            }
            s += c;
        }
        ++i;
        return s;
    };
    space();
    if (i >= j.size() || j[i] != '{')
        return out;
    ++i;
    while (i < j.size()) {
        space();
        if (i < j.size() && j[i] == ',') {
            ++i;
            continue;
        }
        if (i >= j.size() || j[i] != '"')
            break;
        const std::string key = text();
        space();
        if (i >= j.size() || j[i] != ':')
            break;
        ++i;
        space();
        if (i < j.size() && j[i] == '"') {
            out[key] = text();
        } else {
            const size_t a = i;
            while (i < j.size() && j[i] != ',' && j[i] != '}')
                ++i;
            size_t b = i;
            while (b > a && (j[b - 1] == ' ' || j[b - 1] == '\n' || j[b - 1] == '\r'))
                --b;
            out[key] = std::string(j.substr(a, b - a));
        }
    }
    return out;
}

double number(const std::map<std::string, std::string>& m, const char* key, double fallback)
{
    const auto it = m.find(key);
    if (it == m.end())
        return fallback;
    char* end = nullptr;
    const double v = std::strtod(it->second.c_str(), &end);
    return end != it->second.c_str() && std::isfinite(v) ? v : fallback;
}
bool truthy(const std::map<std::string, std::string>& m, const char* key)
{
    const auto it = m.find(key);
    return it != m.end() && (it->second == "true" || it->second == "1");
}
std::string word(const std::map<std::string, std::string>& m, const char* key)
{
    const auto it = m.find(key);
    return it != m.end() ? it->second : std::string();
}

std::string escape(std::string_view s)
{
    std::string out;
    for (const char c : s) {
        if (c == '"' || c == '\\')
            out += '\\';
        if (static_cast<unsigned char>(c) >= 0x20)
            out += c;
    }
    return out;
}

void load(const std::string& rel)
{
    if (g_loader.joinable())
        g_loader.join(); // a second load waits for the first; scripts ask one at a time
    const std::string song_id = rel.starts_with("radio:") ? rel.substr(6) : std::string();
    const std::filesystem::path sub = std::filesystem::path(std::u8string(rel.begin(), rel.end()));
    bool safe = !rel.empty() && sub.is_relative() && !sub.has_root_name();
    for (const auto& part : sub)
        safe = safe && part != "..";
    std::lock_guard lock(g_load_m);
    g_load_path = rel;
    g_load_error.clear();
    if (!safe && song_id.empty()) {
        g_load_state = "error";
        g_load_error = "the path must be inside the scripts folder";
        return;
    }
    g_load_state = "loading";
    g_audio->set_song(nullptr);
    g_loader = festival::guarded("loading", [full = song_id.empty() ? g_scripts / sub : std::filesystem::path(), rel, song_id] {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        std::string error;
        std::shared_ptr<festival::Song> song;
        try {
            song = song_id.empty() ? festival::decode_song(full.wstring(), error) : g_radio->decode(song_id, error);
        } catch (const std::exception& e) {
            error = e.what();
        }
        CoUninitialize();
        const bool ok = song != nullptr;
        const double seconds = ok ? static_cast<double>(song->frames()) / festival::kRate : 0.0;
        if (ok)
            g_audio->set_song(std::move(song));
        {
            std::lock_guard inner(g_load_m);
            g_load_state = ok ? "ready" : "error";
            g_load_error = error;
        }
        char line[64];
        std::snprintf(line, sizeof(line), " (%.1f s)", seconds);
        log(ok ? VISE_LOG_INFO : VISE_LOG_WARN, ok ? "loaded " + rel + line : "could not load " + rel + ": " + error);
    });
}

// The band's movements for this song: "who" is who plays, "notes" what the guitar plays: sixteenths from the first beat, with /beats for a held one
void make_moves(const std::map<std::string, std::string>& m)
{
    if (g_mover.joinable())
        g_mover.join();
    festival::moves::Request r;
    const auto each = [](const std::string& s, const auto& f) {
        for (size_t a = 0; a < s.size();) {
            const size_t b = std::min(s.find(',', a), s.size());
            if (b > a)
                f(s.substr(a, b - a));
            a = b + 1;
        }
    };
    each(word(m, "who"), [&](const std::string& w) { r.who.push_back(w); });
    each(word(m, "notes"), [&](const std::string& w) {
        const size_t slash = w.find('/');
        r.notes.push_back({std::atoi(w.c_str()), slash == std::string::npos ? 0.0 : std::atof(w.c_str() + slash + 1)});
    });
    r.bpm = number(m, "bpm", 0);
    r.first_beat = number(m, "first", 0);
    r.from = number(m, "from", 0);
    r.to = number(m, "to", 0);
    r.seed = word(m, "seed");
    static unsigned count = 0;
    char name[40];
    std::snprintf(name, sizeof(name), "%llx%u", static_cast<unsigned long long>(GetTickCount64()), ++count);
    {
        std::lock_guard lock(g_load_m);
        g_moves_name = name;
        g_moves_error.clear();
        g_moves_state = "making";
    }
    g_mover = festival::guarded("the movements", [r, name = std::string(name), song = g_audio->song()] {
        std::string error;
        const double began = festival::qpc_seconds();
        try {
            if (r.who.empty() || !(r.bpm >= 40 && r.bpm <= 300) || !(r.to > r.from && r.to - r.from < 1200) || std::abs(r.first_beat) > 600)
                throw std::runtime_error("that is no song");
            g_moves->make(r, name, song.get());
        } catch (const std::exception& e) {
            error = e.what();
        }
        {
            std::lock_guard lock(g_load_m);
            g_moves_state = error.empty() ? "ready" : "error";
            g_moves_error = error;
        }
        char line[120];
        std::snprintf(line, sizeof(line), "movements for %zu people, %.0f s long, made in %.2f s", r.who.size(), r.to - r.from, festival::qpc_seconds() - began);
        log(error.empty() ? VISE_LOG_INFO : VISE_LOG_WARN, error.empty() ? std::string(line) : "no movements for this song: " + error);
    });
}

void send_state(const char* kind, bool bands = false)
{
    const double sampled = festival::qpc_seconds();
    const auto i = g_audio->info();
    std::string load_state, load_error, load_path, moves;
    {
        std::lock_guard lock(g_load_m);
        load_state = g_load_state;
        load_error = g_load_error;
        load_path = g_load_path;
        moves = "\"moves\":\"" + g_moves_state + "\",\"moves_name\":\"" + g_moves_name + "\",\"moves_error\":\"" + escape(g_moves_error) + "\",";
    }
    char head[640];
    std::snprintf(head, sizeof(head),
                  "{\"kind\":\"%s\",\"version\":\"%s\",\"device\":%s,\"playing\":%s,\"pos\":%.6f,\"length\":%.3f,"
                  "\"buffer_ms\":%.2f,\"noise_ms\":%.3f,\"underruns\":%u,\"reopens\":%u,\"poll_gap_ms\":%.2f,"
                  "\"pad\":\"%s\",\"load\":\"%s\",\"held\":%s,\"held_pos\":%.6f,\"sampled\":%.6f,",
                  kind, kVersion, i.device_ok ? "true" : "false", i.playing ? "true" : "false", i.position, i.length,
                  i.buffer_ms, i.clock_noise_ms, i.underruns, i.reopens, g_input->poll_gap_ms(), g_input->pad_kind(),
                  load_state.c_str(), g_held ? "true" : "false", g_held_pos.load(), sampled);
    std::string out = head;
#ifdef OPENMIC_KEROSENE
    out += g_notes.status(sampled);
#endif
    out += moves;
    out += "\"path\":\"" + escape(load_path) + "\",\"error\":\"" + escape(load_error) + "\",";
    if (std::array<float, 32> bars; bands && i.playing && g_audio->bars(i.position, bars)) {
        out += "\"bands\":\""; // one letter a bar, ] is nothing and ~ the most
        for (const float v : bars)
            out += static_cast<char>(93 + std::lround(v * 33));
        out += "\",";
    }
    out += "\"events\":[";
    bool first = true;
    const double now = festival::qpc_seconds();
    for (const auto& e : g_input->take()) {
        double pos = 0.0;
        const bool in_song = g_audio->song_time_at(e.t, pos);
        char b[160];
        std::snprintf(b, sizeof(b), "%s{\"lane\":%d,\"down\":%s,\"frets\":%d,\"src\":\"%c\",\"age_ms\":%.2f", first ? "" : ",", e.lane,
                      e.down ? "true" : "false", e.frets, e.source, (now - e.t) * 1000.0);
        out += b;
        if (in_song) {
            std::snprintf(b, sizeof(b), ",\"t\":%.6f", pos);
            out += b;
        }
        out += "}";
        first = false;
    }
    out += "]}";
    g_host->emit_event(g_host->ctx, view("festival:state"), view(out), VISE_EVENT_EMIT_EXCLUDE_SELF);
}

void send_radio()
{
    using State = festival::RadioSongs::State;
    const auto r = g_radio->report();
    const char* state = r.state == State::ready ? "ready" : r.state == State::missing ? "missing" : r.state == State::searching ? "searching" : "looking";
    char head[200];
    std::snprintf(head, sizeof(head), "{\"state\":\"%s\",\"why\":\"%s\",\"found\":%d,\"all\":%d,\"done\":%.3f,\"gone\":[", state, r.why.c_str(), r.found, r.all, r.done);
    std::string out = head;
    if (r.state == State::ready || r.state == State::searching)
        for (size_t i = 0; i < r.gone.size(); ++i)
            out += (i ? ",\"" : "\"") + escape(r.gone[i]) + "\"";
    out += "]}";
    g_host->emit_event(g_host->ctx, view("festival:radio"), view(out), VISE_EVENT_EMIT_EXCLUDE_SELF);
}

void VISE_CALL on_cmd(void*, vise_str_view_t, vise_str_view_t payload)
{
    try {
        const auto m = parse_flat({payload.data, payload.len});
        const std::string cmd = word(m, "cmd");
#ifdef OPENMIC_KEROSENE
        if (cmd == "highway") {
            g_notes.publish(word(m, "data"), truthy(m, "active"), [](double t, double& pos) {
                return !g_held && g_audio->song_time_at(t, pos);
            });
            return;
        }
        if (cmd == "play" || cmd == "pause" || cmd == "stop" || cmd == "load" || cmd == "hello" || cmd == "hideNotes")
            g_notes.clear();
        if (cmd == "hideNotes") return;
#endif
        if (cmd == "poll") {
            g_last_poll = festival::qpc_seconds();
            send_state("poll", truthy(m, "bands"));
        } else if (cmd == "hello") {
            // Nothing runs until a Festival script says hello: the sound device stays closed
            // and no thread polls anything in ordinary play.
            g_audio->start();
            g_input->start();
            send_state("hello");
        } else if (cmd == "radio") { // looks for the radio's songs the first time; after that it only says how it stands
            g_radio->start(g_scripts / "festival" / "radio_places.txt", g_scripts / ".data" / "festival_radio.txt", truthy(m, "again"));
            send_radio();
        } else if (cmd == "load") {
            load(word(m, "path"));
        } else if (cmd == "moves") {
            make_moves(m);
        } else if (cmd == "play") {
            g_held = false;
            g_last_poll = festival::qpc_seconds();
            g_audio->play(number(m, "from", 0.0));
        } else if (cmd == "pause") {
            g_audio->pause(truthy(m, "on"));
        } else if (cmd == "stop") {
            g_held = false;
            g_audio->stop();
        } else if (cmd == "volume") {
            g_audio->set_volume(static_cast<float>(number(m, "v", 0.8)));
        } else if (cmd == "crowd") { // how loud the crowd is; its sounds are read the first time
            if (!g_crowd_asked.exchange(true))
                g_crowd_loader = festival::guarded("the crowd's sounds", [] {
                    const auto folder = g_scripts / "festival" / "crowd";
                    std::string error;
                    auto loop = festival::decode_song((folder / "loop.m4a").wstring(), error);
                    if (loop) // it is a whole number of seconds long; what the decoder adds at the end would be a gap
                        loop->pcm.resize(loop->pcm.size() / (festival::kRate * 2) * (festival::kRate * 2));
                    std::vector<std::shared_ptr<festival::Song>> cheers;
                    for (const char* n : {"cheer1.m4a", "cheer2.m4a", "cheer3.m4a"})
                        cheers.push_back(festival::decode_song((folder / n).wstring(), error));
                    if (g_audio)
                        g_audio->set_crowd(std::move(loop), std::move(cheers));
                    if (!error.empty())
                        log(VISE_LOG_WARN, "the crowd's sounds: " + error);
                });
            g_audio->set_crowd_level(static_cast<float>(number(m, "v", 0.0)));
        } else if (cmd == "cheer") {
            g_audio->cheer(static_cast<size_t>(std::max(0.0, number(m, "n", 1.0) - 1.0)), static_cast<float>(number(m, "v", 0.5)));
        } else if (cmd == "duck") { // the game's own sound: 0..1 of what it was, 1 puts it back
            if (g_duck)
                g_duck->set(static_cast<float>(number(m, "v", 1.0)));
        } else if (cmd == "blip") {
            g_audio->blip(static_cast<float>(number(m, "hz", 880.0)), static_cast<float>(number(m, "v", 0.2)));
        } else if (cmd == "bind") {
            uint32_t pad = 0;
            std::string names = word(m, "pad"); // "DPAD_LEFT|SQUARE"
            for (size_t a = 0; a <= names.size() && !names.empty();) {
                const size_t b = std::min(names.find('|', a), names.size());
                pad |= festival::pad_bit(std::string_view(names).substr(a, b - a));
                a = b + 1;
            }
            g_input->bind(static_cast<int>(number(m, "lane", 0)), static_cast<int>(number(m, "vk", 0)), pad);
        } else if (cmd == "listen") {
            g_input->listen(truthy(m, "on"));
        } else if (cmd == "press") {
            g_input->inject(static_cast<int>(number(m, "lane", 0)), truthy(m, "down"));
        } else {
            log(VISE_LOG_WARN, "unknown command '" + cmd + "'");
        }
    } catch (const std::exception& e) {
        log(VISE_LOG_ERROR, std::string("command failed: ") + e.what());
    }
}

std::filesystem::path scripts_folder()
{
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&scripts_folder), &self);
    std::wstring buf(1024, L'\0');
    buf.resize(GetModuleFileNameW(self, buf.data(), static_cast<DWORD>(buf.size())));
    const auto folder = std::filesystem::path(buf).parent_path();
#ifdef OPENMIC_KEROSENE
    return folder / "scripts"; // ViceHook loads festival.asi beside Kerosene.asi
#else
    return folder.parent_path() / "scripts"; // <bin>\plugins\festival.asi
#endif
}

} // namespace

VISE_PLUGIN_ENTRY(const vise_host_api_v1* host, vise_plugin_info_v1* info)
{
    // Needs the event bus (ABI 1.3) and nothing newer, so it loads on every VISE since.
    if (!host || !info || host->abi_major != VISE_ABI_MAJOR || host->abi_minor < 3 ||
        host->size < offsetof(vise_host_api_v1, emit_event) + sizeof(void*))
        return VISE_ERR_ABI_MISMATCH;
    info->size = sizeof(*info);
    info->abi_major = VISE_ABI_MAJOR;
    info->abi_minor = 3;
    info->name = view("Open Mic");
    info->version = view(kVersion);
    info->author = view("Open Mic");
    g_host = host;
    g_scripts = scripts_folder();
    festival::g_thread_trouble = [](const std::string& s) { log(VISE_LOG_ERROR, s); };
    g_audio = new AudioEngine();
    g_input = new InputPoller();
    g_duck = new festival::Duck(g_scripts / ".data" / "festival_volume.txt");
    g_radio = new festival::RadioSongs();
    g_moves = new festival::moves::Maker(g_scripts / "festival" / "moves", g_scripts / "vi_emotes" / "poses");
    g_radio->say = [](bool warn, const std::string& s) { log(warn ? VISE_LOG_WARN : VISE_LOG_INFO, s); };
    g_duck->say = [](const std::string& s) { log(VISE_LOG_INFO, s); };
    g_input->say = [](const std::string& s) { log(VISE_LOG_INFO, s); };
    g_input->each_ms = [](double t) {
        double pos = 0.0;
        const double after = t - g_input->menu_at() < 1.5 ? kHoldInMenu : kHoldAfter;
        g_audio->hush_crowd(t - g_last_poll > after);
        if (g_held || t - g_last_poll < after || !g_audio->song_time_at(t, pos))
            return;
        g_audio->pause(true);
        g_held_pos = pos - (t - g_last_poll); // where the song was when the game stopped
        g_held = true;
    };
    const auto st = host->subscribe_event(host->ctx, view("festival:cmd"), on_cmd, nullptr, &g_sub);
    if (st != VISE_OK) {
        log(VISE_LOG_ERROR, "could not subscribe to the event bus");
        delete g_moves;
        g_moves = nullptr;
        delete g_duck;
        g_duck = nullptr;
        delete g_radio;
        g_radio = nullptr;
        delete g_audio;
        delete g_input;
        g_audio = nullptr;
        g_input = nullptr;
        return st;
    }
    log(VISE_LOG_INFO, std::string("plugin ") + kVersion + " ready (idle until a Festival script starts)");
    return VISE_OK;
}

// For tests/offline_rig.cpp only. The game and the scripts never call these.
extern "C" __declspec(dllexport) void festival_test_press(int lane, int down)
{
    if (g_input)
        g_input->inject(lane, down != 0);
}
extern "C" __declspec(dllexport) void festival_test_pad(unsigned buttons)
{
    if (g_input)
        g_input->inject_pad(buttons);
}
extern "C" __declspec(dllexport) double festival_test_song_time()
{
    double pos = 0.0;
    return g_audio && g_audio->song_time_at(festival::qpc_seconds(), pos) ? pos : -1000.0;
}
extern "C" __declspec(dllexport) double festival_test_crowd()
{
    return g_audio ? g_audio->crowd_now() : 0.0;
}
extern "C" __declspec(dllexport) void festival_test_mute()
{
    if (g_audio)
        g_audio->mute();
}

VISE_PLUGIN_SHUTDOWN(const vise_host_api_v1* host)
{
    if (host && vise_handle_valid(g_sub))
        host->unsubscribe_event(host->ctx, g_sub);
    g_sub = {};
#ifdef OPENMIC_KEROSENE
    g_notes.shutdown();
#endif
    if (g_loader.joinable())
        g_loader.join();
    if (g_crowd_loader.joinable())
        g_crowd_loader.join();
    if (g_mover.joinable())
        g_mover.join();
    delete g_moves;
    g_moves = nullptr;
    delete g_radio; // waits for its search to stop
    g_radio = nullptr;
    delete g_duck; // puts the game's sound back
    g_duck = nullptr;
    delete g_input;
    delete g_audio;
    g_input = nullptr;
    g_audio = nullptr;
    g_host = nullptr;
}
