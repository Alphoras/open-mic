// Runs festival_test.luau without the game: LMB's own vise-luau.asi and the real festival.asi,
// around a fake game whose ticks and frames come as unevenly as the real ones do.
//
//   offline_rig.exe <song|clean|alone|fetch|freeze|stop|knocked|timing|radio> <folder with bin files> <natives.json>
//
// It plays the part of the user (keys, lane presses at known moments) and of VI Emotes'
// plugin, and writes what the HUD drew to <mode>.frames for render_frames.py.
#include <vise/native_registry.hpp>
#include <vise/offline_core.hpp>
#include <vise/offline_plugin.hpp>
#include <vise_luau.h>

#include <windows.h>
#include <timeapi.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <regex>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
using vise::core::NativeCallContext;
using clk = std::chrono::steady_clock;

static clk::time_point g_start = clk::now();
static double now_s() { return std::chrono::duration<double>(clk::now() - g_start).count(); }

static std::mutex g_m;
static std::set<uint32_t> g_blocked;
static std::atomic<bool> g_knocked{false};
static std::map<std::string, bool> g_aside; // by kind: is your partner left out of it?
static bool g_aside_ever = false;
static int g_aside_wrong = 0;
// The crowd: 20 to 22 stand around already, 100 and up are ours. One spawn fails, one comes very late.
static int g_asked = 0, g_lines = 0; // people; lines through the world
constexpr uint64_t kSwim = 0x3aadd74d44fc12c0ull; // a_m_x_aa_watersportslocals_swim_mixed_mid_00, too
static std::vector<std::array<float, 2>> g_people_at; // where somebody was asked for
static int g_swim_band = 0, g_swim_crowd = 0;
static bool g_nude = false, g_line_hits = false;
constexpr uint64_t kNude = 0xdd40ef96d60beda7ull; // a_f_o_aa_nudist_nude_mixed_mid_00, who stands near every stage
static std::map<uint64_t, int> g_polls;
static std::set<uint64_t> g_arrived, g_deleted, g_touched;
static std::map<uint64_t, double> g_cams; // camera -> when it was made
static std::set<uint64_t> g_cams_gone, g_cams_on;
static std::vector<std::pair<double, size_t>> g_cuts; // song time, cameras on afterwards
static std::string g_mode;
static float g_cam[8];
static double (*g_song_time)() = nullptr;
static std::vector<double> g_pose_at; // song time of every pose command
static std::vector<std::string> g_logs, g_script_errors;
static std::map<std::string, int> g_calls;
static std::map<uint64_t, bool> g_face; // who wears a mood of ours
static std::vector<std::string> g_last_args; // "name:arg0,arg1"
static bool g_partner = true;

static vise::offline::Core* g_core = nullptr;
static std::vector<std::string> g_pose;
static std::vector<uint64_t> g_pose_cam; // the camera that was on at that moment

static void log_sink(void*, vise_log_level_t level, vise_str_view_t v) noexcept
{
    std::lock_guard lock(g_m);
    std::string s(v.data, v.len);
    std::printf("%7.2f  %s\n", now_s(), s.c_str());
    std::fflush(stdout); // so that a run that hangs shows where
    if (s.find("tick faulted") != std::string::npos) // nothing runs after that: do not wait for it
        std::_Exit(3);
    if (level >= VISE_LOG_WARN || s.find("failed") != std::string::npos || s.find("ERROR") != std::string::npos ||
        s.find("rejected") != std::string::npos)
        g_script_errors.push_back(s);
    g_logs.push_back(std::move(s));
}

struct Native {
    std::string name;
};

// --- where everything is -------------------------------------------------------------------------
using V3 = std::array<double, 3>;
struct Pose3 { // columns are the axes
    V3 o{};
    std::array<V3, 3> ax{V3{1, 0, 0}, V3{0, 1, 0}, V3{0, 0, 1}};
    V3 at(const V3& p) const
    {
        V3 r = o;
        for (int a = 0; a < 3; ++a)
            for (int i = 0; i < 3; ++i)
                r[i] += ax[a][i] * p[a];
        return r;
    }
    V3 local(const V3& w) const
    {
        V3 r{};
        for (int a = 0; a < 3; ++a)
            for (int i = 0; i < 3; ++i)
                r[a] += ax[a][i] * (w[i] - o[i]);
        return r;
    }
    Pose3 then(const Pose3& b) const // b lies in this one's frame
    {
        Pose3 r;
        r.o = at(b.o);
        for (int a = 0; a < 3; ++a) {
            const V3 e = at(b.ax[a]);
            for (int i = 0; i < 3; ++i)
                r.ax[a][i] = e[i] - o[i];
        }
        return r;
    }
};
static Pose3 turned(int axis, double a)
{
    Pose3 p;
    const int j = (axis + 1) % 3, k = (axis + 2) % 3;
    p.ax[j][j] = p.ax[k][k] = std::cos(a);
    p.ax[j][k] = std::sin(a);
    p.ax[k][j] = -std::sin(a);
    return p;
}
struct Thing {
    V3 pos{};
    double heading = 0;
    uint64_t on = 0; // the ped it is attached to
    uint64_t bone = 0;
    Pose3 how;
    uint64_t model = 0;
};
static std::map<uint64_t, Thing> g_things;
static std::map<std::string, std::map<uint32_t, V3>> g_bones; // jason, lucia, male, female
static std::vector<uint32_t> g_bone_ids;
static std::set<uint64_t> g_keys; // who plays the keyboard
static std::set<uint64_t> g_bass; // somebody of the band who took the bass
static V3 g_kit{0, 0, -50};       // the map's own drum kit on this stage
static std::atomic<int> g_music_touched{0}; // the place's own music is left alone: the game's sound is off during a song anyway
static std::map<uint64_t, uint32_t> g_weapon{{1, 0x5875B5DCu}, {2, 0x5875B5DCu}}; // in the hands of the two of you
static std::atomic<int> g_put_away{0}, g_shooting{0};
std::set<int> g_blips;
int g_blip = 320;
size_t g_most_blips = 0;
std::set<int> g_short_blips;
float g_letters[3][95]; // how wide each letter of our three fonts is: tests/data/letter_widths.txt
int g_fonts = 0, g_fonts_late = 0; // letters asked for; while a song plays, which would stop the game for a moment
bool g_allowed = false;
bool g_drink = false, g_solo = false;
std::atomic<double> g_turned{0}; // how far the camera looks past the stage, radians
std::atomic<int> g_turns_asked{0}, g_turns_wrong{0}; // the camera was turned; while it must not be
std::atomic<int> g_look{0}; // looking closely: 1 away from the stage, 2 at it
static std::map<uint64_t, int> g_object_polls;
static std::map<uint64_t, uint64_t> g_object_model; // request -> model
static std::set<uint64_t> g_objects, g_objects_gone, g_scenario;
static int g_objects_asked = 0, g_partner_asks = 0, g_lights = 0;
static std::set<uint64_t> g_fx;
static int g_fx_made = 0;
static int g_files_drawn = 0, g_most_files = 0; // pictures from files in one frame of a song: each costs a look at the disk
static bool g_all_fx = true; // without them the sparks of old have to do
static bool g_forced = false, g_copied = false;
static bool g_alone = false; // "solo", "fetch": your partner is in the world but not with you, and nothing may be done to them
static std::set<std::string> g_done_to_partner;
static double g_slope = 0.01;
static std::atomic<bool> g_previewed{false};
static std::atomic<int> g_paused{0};   // 1: the plugin says so; 2: the game's flag; 3: only the game's timer stands still
static double g_timer = 1000.0;        // the game's own clock, ms
static int g_badly_placed = 0;
static std::vector<V3> g_stops; // everywhere you were put
static std::map<int, uint64_t> g_slots;  // VI Emotes' slots -> who is in it. 0 is the player's: a play without "sync" takes it from whoever has it
static size_t g_most_posed = 0;
static const char* g_pose_version = "rig"; // modes oldpose and newpose: a plugin that cannot read our movements
static std::array<double, 4> g_hiccup{-1, 0, 0, 0}; // a short standstill: how far the song went, pictures, without and with our display
static std::atomic<int> g_ghosts{0};     // things drawn while the game stood still
static std::atomic<bool> g_still{false};
static int g_talks = 0, g_cut_short = 0;

static V3 g_deck{};
static double g_deck_top = -1; // where the boards of the deck are: 2 cm higher than the script thinks
static bool posed(uint64_t ped)
{
    return std::any_of(g_slots.begin(), g_slots.end(), [&](const auto& e) { return e.second == ped; });
}
static double arm_of(uint64_t ped) { return ped == 1 ? 1.06 : 1.0; } // the player's arms are longer than the movements think
static V3 bone_of(uint64_t ped, uint32_t hash)
{
    std::string body = ped == 1 ? "jason" : ped == 2 ? "lucia" : ped % 2 ? "male" : "female";
    if (g_keys.count(ped))
        body += "-keys";
    if (g_bass.count(ped))
        body = ped % 2 ? "jason-bass" : "lucia";
    V3 p = g_bones[body][hash];
    const bool foot = hash == g_bone_ids[g_bone_ids.size() - 2] || hash == g_bone_ids.back();
    if (!posed(ped) && foot)
        return {hash == g_bone_ids.back() ? 0.1 : -0.1, 0, -1.0 + 0.09}; // just standing: soles on the ground
    p[2] -= 0.07; // a pose sinks into the floor, as it did in the game
    if (ped == 1) // longer arms: the hands are further from the chest
        for (uint32_t h : {g_bone_ids[5], g_bone_ids[6], g_bone_ids[7], g_bone_ids[8], g_bone_ids[9], g_bone_ids[10], g_bone_ids[11], g_bone_ids[12], g_bone_ids[13], g_bone_ids[14]})
            if (h == hash)
                p = {p[0] * arm_of(ped), p[1] * arm_of(ped), p[2] - 0.02};
    return p;
}
static Pose3 frame_of(uint64_t h)
{
    const Thing& t = g_things[h];
    if (t.on) { // a bone's own axes point anywhere
        Pose3 bone = turned(2, 0.7).then(turned(0, -1.1)).then(turned(1, 0.4));
        bone.o = bone_of(t.on, static_cast<uint32_t>(t.bone));
        return frame_of(t.on).then(bone).then(t.how);
    }
    Pose3 p = turned(2, t.heading);
    p.o = t.pos;
    return p;
}
static float cell_f(uint64_t c, int half = 0) { return std::bit_cast<float>(static_cast<uint32_t>(c >> (half * 32))); }
// The stages of the map, as the tour measured them: a grid of heights, two metres apart, around where you stood.
struct Kept { int i; double x, y, z, fx, fy; double at[11][9]; };
static std::vector<Kept> g_kept;
static int g_stage = -1; // which of them this run plays on
static std::set<uint64_t> g_unseen, g_ever_unseen;
static uint64_t g_next_thing = 5000;
static bool g_all_objects = false;
static double kept_ground(double x, double y, bool& in)
{
    for (const auto& k : g_kept) {
        const double dx = x - k.x, dy = y - k.y;
        const int f = int(std::lround((dx * k.fx + dy * k.fy + 8) / 2)), c = int(std::lround((dx * k.fy - dy * k.fx + 8) / 2));
        if ((in = f >= 0 && f < 11 && c >= 0 && c < 9)) {
            // One point that sticks up out of level floor is a thing standing there, not two metres of it: beside it is floor.
            double around = -99;
            for (const auto& [df, dc] : {std::pair{-1, 0}, {1, 0}, {0, -1}, {0, 1}})
                if (f + df >= 0 && f + df < 11 && c + dc >= 0 && c + dc < 9)
                    around = std::max(around, k.at[f + df][c + dc]);
            const double off = std::hypot(dx * k.fx + dy * k.fy + 8 - 2 * f, dx * k.fy - dy * k.fx + 8 - 2 * c);
            return k.z + (k.at[f][c] > around + 0.5 && off > 0.7 ? around : k.at[f][c]);
        }
    }
    return 0;
}
static double old_ground(double x, double y);
static double ground_at(double x, double y)
{
    bool in = false;
    const double g = kept_ground(x, y, in);
    if (g_kit[2] > -40 && g_unseen.empty() && std::hypot(x - g_kit[0], y - g_kit[1]) < 0.8) // the kit is felt until it is hidden
        return g_kit[2] + 0.8;
    return in ? g : old_ground(x, y);
}
static double old_ground(double x, double y) { return 29.0 + g_slope * ((x - 100) + (y - 200)); }
static uint64_t f2(float a, float b)
{
    return std::bit_cast<uint32_t>(a) | (static_cast<uint64_t>(std::bit_cast<uint32_t>(b)) << 32);
}
static std::atomic<int> g_stars{0}, g_forgiven{0}; // the wanted level, and how often it was taken away
// Somebody near the stage (22) takes offence in the middle of the song; how often everybody was asked to stay calm
static std::atomic<int> g_angry{0}, g_calmed{0}, g_calm_asked{0}, g_22_held{-1};
static vise_status_t fake(void* user, NativeCallContext& c) noexcept
{
    const auto& n = static_cast<Native*>(user)->name;
    const auto ret = [&](std::initializer_list<uint64_t> v) {
        c.return_count = static_cast<uint32_t>(v.size());
        std::copy(v.begin(), v.end(), std::begin(c.returns));
    };
    {
        std::lock_guard lock(g_m);
        ++g_calls[n];
        const auto verb = n.substr(n.find("::") + 2);
        if (c.arg_count > 1 && c.args[0] == 2 && c.args[1] == 9 && !verb.starts_with("GET_") && !verb.starts_with("IS_") && !verb.starts_with("DOES_") && !verb.starts_with("_GET_") && !verb.starts_with("_IS_"))
            g_done_to_partner.insert(n);
        if (n == "PLAYER::SET_PLAYER_CONTROL" || n == "ENTITY::FREEZE_ENTITY_POSITION" ||
            n == "ENTITY::SET_ENTITY_COORDS_NO_OFFSET" || n == "CAMERA::CREATE_CAMERA_WITH_PARAMS" ||
            n == "CAMERA::DESTROY_CAM" || n == "ENTITY::SET_ENTITY_VISIBLE" || n == "ENTITY::SET_ENTITY_COLLISION" || n == "AUDIO::STOP_PED_SPEAKING") {
            std::string s = n + ":";
            for (uint32_t i = 0; i < c.arg_count; ++i)
                s += std::to_string(c.args[i]) + ",";
            g_last_args.push_back(s);
        }
        if (n == "PED::_SET_PLAYER_FACIAL_MOOD" || n == "PED::_CLEAR_PLAYER_FACIAL_MOOD")
            g_face[c.args[0]] = n == "PED::_SET_PLAYER_FACIAL_MOOD";
        if (n == "PAD::DISABLE_CONTROL_ACTION")
            g_blocked.insert(static_cast<uint32_t>(c.args[1]));
        if (n == "CAMERA::CREATE_CAMERA_WITH_PARAMS" && g_cams.empty())
            for (int i = 0; i < 8; ++i)
                g_cam[i] = std::bit_cast<float>(static_cast<uint32_t>(c.args[1 + i / 2] >> (i % 2 * 32)));
    }
    ret({0, 0});
    if (n.starts_with("ENTITY::ATTACH") || n.starts_with("ENTITY::SET_") || n.starts_with("ENTITY::FREEZE") || n.starts_with("TASK::") || n.starts_with("PED::SET_"))
        g_touched.insert(c.args[0]);
    if (n == "PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS_FOR_AMBIENT_PEDS_THIS_FRAME")
        g_calm_asked += c.args[0] == 1;
    if (n == "PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS" && c.args[0] == 22)
        g_22_held = c.args[2] != 0;
    if (n == "TASK::CLEAR_PED_TASKS" && c.args[0] == 22 && g_angry)
        g_angry = 0, ++g_calmed;
    if (n == "PED::IS_PED_IN_COMBAT") // who, and with whom: both are whole handles
        return ret({c.args[0] == 22 && c.args[2] == 1 && c.args[3] == 7 && g_angry ? 1ull : 0ull}), VISE_OK;
    if (n == "PLAYER::GET_PLAYER_WANTED_LEVEL") // asked with the player's own handle, as this game wants it
        return ret({c.args[0] == 1 && c.args[1] == 7 ? uint64_t(g_stars) : ~0ull}), VISE_OK;
    if (n == "PLAYER::CLEAR_PLAYER_WANTED_LEVEL" && c.args[0] == 1 && c.args[1] == 7) {
        g_forgiven += g_stars > 0;
        g_stars = 0;
        return VISE_OK;
    }
    if (n.starts_with("PLAYER::_SET_BLOCK_ENTITY_FOR_PLAYER_")) { // what the game offers to do with your partner
        g_aside_wrong += c.args[0] != 0 || c.args[1] != 2 || c.args[2] != 9;
        g_aside_ever |= c.args[3] != 0;
        g_aside[n.substr(n.rfind('_') + 1)] = c.args[3] != 0;
        return VISE_OK;
    }
    if (n.starts_with("PLAYER::_GET_IS_BLOCKED_ENTITY_FOR_PLAYER_"))
        return ret({g_aside[n.substr(n.rfind('_') + 1)] ? 1ull : 0ull}), VISE_OK;
    if (n == "MISC::GET_GAME_TIMER")
        return ret({static_cast<uint32_t>(g_timer)}), VISE_OK;
    if (n == "MISC::GET_FRAME_TIME")
        return ret({std::bit_cast<uint32_t>(0.033f)}), VISE_OK;
    if (n == "MISC::_GET_PAUSE_STATE_FLAGS")
        return ret({g_paused == 2 ? 1ull : 0ull}), VISE_OK;
    if (n == "AUDIO::IS_ANY_SPEECH_PLAYING") // your partner starts a line now and then
        return ret({c.args[0] == 2 && ++g_talks % 20 == 0 ? 1ull : 0ull}), VISE_OK;
    if (n == "AUDIO::STOP_CURRENT_PLAYING_SPEECH")
        ++g_cut_short;
    if (n == "VISE::_POOL_SNAPSHOT" && c.args[0] == 2) { // too many for the game: it stops there
        g_all_objects = true;
        return ret({0}), VISE_OK;
    }
    if (n == "ENTITY::CREATE_MODEL_HIDE_EXCLUDING_SCRIPT_OBJECTS" || n == "ENTITY::REMOVE_MODEL_HIDE") { // place, how far around, model
        std::lock_guard lock(g_m);
        const bool on = n.starts_with("ENTITY::CREATE");
        const uint64_t what = c.args[0] ^ (c.args[1] << 1) ^ c.args[3];
        if (on && !(g_mode.ends_with("fixed") && c.args[3] == 0x21d04418acc5300dull)) // one that cannot be had
            g_unseen.insert(what), g_ever_unseen.insert(what);
        else
            g_unseen.erase(what);
        return VISE_OK;
    }
    if (n.starts_with("AUDIO::_TURN_AMBIENT_EMITTER") || n == "AUDIO::SET_AMBIENT_ZONE_STATE")
        return ++g_music_touched, ret({1}), VISE_OK;
    if (n == "WEAPON::GET_SELECTED_PED_WEAPON") {
        std::lock_guard lock(g_m);
        const auto it = g_weapon.find(c.args[0]);
        return ret({it != g_weapon.end() ? it->second : 0xA2719263u}), VISE_OK;
    }
    if (n == "WEAPON::IS_PED_CARRYING_WEAPON")
        return ret({(c.args[0] == 1 || c.args[0] == 2) && static_cast<uint32_t>(c.args[2]) == 0x5875B5DCu ? 1ull : 0ull}), VISE_OK;
    if (n == "WEAPON::SET_CURRENT_PED_WEAPON") {
        std::lock_guard lock(g_m);
        const auto what = static_cast<uint32_t>(c.args[2]);
        g_put_away += c.args[0] == 1 && what == 0xA2719263u;
        g_weapon[c.args[0]] = what;
        return VISE_OK;
    }
    if (n == "PED::IS_PED_SHOOTING")
        return ret({c.args[0] == 1 && g_shooting ? 1ull : 0ull}), VISE_OK;
    if (n == "PAD::IS_CONTROL_PRESSED" && static_cast<uint32_t>(c.args[1]) == 0xF84FA74Fu) // INPUT_AIM: looking closely
        return ret({g_look > 0}), VISE_OK;
    if (n == "HUD::_UI_PROMPT_ALLOW_PROMPT_TYPE")
        g_allowed = true;
    if (n == "HUD::_UI_PROMPT_IS_PROMPT_ENABLED") // "drink": off until its kind is allowed
        return ret({!g_drink || g_allowed}), VISE_OK;
    if (n == "HUD::_UI_PROMPT_IS_PRESSED")
        return ret({!g_drink && now_s() > 4.0 && now_s() < 4.15}), VISE_OK;
    if (n == "MAP::BLIP_ADD_MODIFIER") {
        if (static_cast<uint32_t>(c.args[1]) == 0x52521B55)
            g_short_blips.insert(static_cast<int>(c.args[0]));
        return ret({1}), VISE_OK;
    }
    if (n == "ENTITY::IS_ENTITY_VISIBLE") // "solo": the game keeps your partner in the world but does not show them
        return ret({!(g_solo && c.args[0] == 2)}), VISE_OK;
    if (n == "ENTITY::GET_ENTITY_ALPHA")
        return ret({255}), VISE_OK;
    if (n == "ENTITY::GET_ENTITY_SPEED")
        return ret({0}), VISE_OK;
    if (n == "PED::_IS_PED_USING_HAND_ITEM")
        return ret({g_drink}), VISE_OK;
    if (n == "MAP::DOES_BLIP_EXIST")
        return ret({g_blips.count(static_cast<int>(c.args[0]))}), VISE_OK;
    if (n == "MAP::REMOVE_BLIP") {
        g_blips.erase(static_cast<int>(c.args[0]));
        return VISE_OK;
    }
    if (n == "VISE::_POOL_SNAPSHOT")
        return ret({5}), VISE_OK;
    if (n == "VISE::_POOL_SNAPSHOT_AT")
        return ret({c.args[1] < 2 ? c.args[1] + 1 : c.args[1] + 18, c.args[1] < 2 ? 7 + 2 * c.args[1] : 3}), VISE_OK;
    if (n == "PED::IS_PED_HUMAN")
        return ret({1}), VISE_OK;
    if (n == "ENTITY::GET_ENTITY_MODEL")
        return ret({c.args[0] == 21 ? kNude : c.args[0] == 20 ? kSwim : 0x9000000000000000ull + c.args[0]}), VISE_OK;
    if (n == "MISC::GET_GROUND_Z_AND_NORMAL_FOR_3D_COORD") {
        const double gx = cell_f(c.args[0]), gy = cell_f(c.args[0], 1), gz = cell_f(c.args[1]);
        const bool deck = g_deck_top > 0 && std::hypot(gx - g_deck[0], gy - g_deck[1]) < 3.5 && gz > g_deck_top;
        *reinterpret_cast<float*>(c.args[2]) = static_cast<float>(deck ? g_deck_top : g_mode == "retour" && gx < -4000 ? 109.5 : g_mode == "retour" && (gx < -800 || gy > 2000) ? gz - 1.7 : g_mode == "tour" && gx < -300 ? gz - 1.7 : ground_at(gx, gy));
        return ret({1}), VISE_OK;
    }
    const auto v3 = [&](const V3& p) { ret({f2(float(p[0]), float(p[1])), f2(float(p[2]), 0)}); };
    if (n == "CAMERA::GET_GAMEPLAY_CAM_COORD" || n == "CAMERA::GET_GAMEPLAY_CAM_ROT") { // 3 m behind you, towards the stage or away from it
        const V3 me = g_things[1].pos;
        const double yaw = (g_look == 1 ? -1.5708 : 1.5708) + g_turned;
        if (n.ends_with("ROT"))
            return v3({0, 0, yaw}), VISE_OK;
        return v3({me[0] + 3 * std::sin(yaw), me[1] - 3 * std::cos(yaw), me[2] + 0.6}), VISE_OK;
    }
    if (n == "CAMERA::_CAM_SET_GAMEPLAY_HEADING_AND_PITCH") { // with 0 the game jumps there, a camera cut each time; with 1 it glides there in about 0.8 s (seen in a recording)
        ++g_turns_asked;
        g_turns_wrong += g_look != 2 || std::abs(g_things[20].pos[0] - g_things[1].pos[0] + 0.5) < 0.01;
        g_turns_wrong += cell_f(c.args[2]) < 0.5;
        g_turned = g_turned + (cell_f(c.args[0]) - 1.5708 - g_turned) * 0.15;
        return VISE_OK;
    }
    if (n == "GRAPHICS::GET_SCREEN_COORD_FROM_WORLD_COORD") {
        *reinterpret_cast<float*>(c.args[2]) = 0.56f, *reinterpret_cast<float*>(c.args[3]) = 0.38f; // the point itself fills two
        return ret({1}), VISE_OK;
    }
    if (n == "WEAPON::IS_PED_ARMED" || n == "PLAYER::_IS_PLAYER_INTERACTIVE_FOCUSING")
        return ret({0}), VISE_OK;
    if (n == "VISE::_CREATE_PED_TRACKED" && c.args[0] == kNude)
        g_nude = true;
    // Lines through the world: the ground stops them, and at one stage an awning in front of the high camera
    if (n == "SHAPETEST::START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE") {
        const double x = cell_f(c.args[0]), y = cell_f(c.args[0], 1), z = cell_f(c.args[1]), to = cell_f(c.args[3]);
        const double g = ground_at(x, y);
        ++g_lines;
        g_line_hits = to < g - 0.2 || (g_mode == "stage3" && z - to > 2.0);
        return ret({77}), VISE_OK;
    }
    if (n == "SHAPETEST::GET_SHAPE_TEST_RESULT") {
        *reinterpret_cast<int*>(c.args[1]) = g_line_hits;
        return ret({2}), VISE_OK;
    }
    if (n == "VISE::_CREATE_PED_TRACKED" && c.args[0] == 0x9000000000000002ull)
        g_copied = true;
    if (n == "VISE::_CREATE_PED_TRACKED") { // the band is asked for first
        g_people_at.push_back({cell_f(c.args[1]), cell_f(c.args[1], 1)});
        if (c.args[0] == kSwim)
            ++(g_asked < (g_partner ? 2 : 3) ? g_swim_band : g_swim_crowd);
        return ret({static_cast<uint64_t>(++g_asked)}), VISE_OK;
    }
    if (n == "STREAMING::IS_MODEL_VALID") // one the game does not know: the next name is taken
        return ret({c.args[0] != 0x15667AEF3A1B4DBFull}), VISE_OK;
    if (n == "VISE::_CREATE_OBJECT_TRACKED") {
        g_object_model[1000 + ++g_objects_asked] = c.args[0];
        return ret({static_cast<uint64_t>(1000 + g_objects_asked)}), VISE_OK;
    }
    if (n == "VISE::_CREATE_RESULT" && c.args[0] >= 1000) {
        const uint64_t id = c.args[0];
        if (g_object_model[id] == 0x4ED255F920ED5FD2ull && id % 3 == 0) // some of the screens fail
            return ret({3, 0, 0}), VISE_OK;
        if (++g_object_polls[id] < 6 + int(id % 5))
            return ret({1, 0, 0}), VISE_OK;
        g_objects.insert(id);
        g_things[id].model = g_object_model[id];
        return ret({2, id, 5}), VISE_OK;
    }
    if (n == "OBJECT::DELETE_OBJECT") {
        g_objects_gone.insert(*reinterpret_cast<uint64_t*>(c.args[0]));
        return VISE_OK;
    }
    if (n == "ENTITY::SET_ENTITY_COORDS_NO_OFFSET") {
        g_things[c.args[0]].pos = {cell_f(c.args[2]), cell_f(c.args[2], 1), cell_f(c.args[3])};
        // the deck is asked for last, and one of its two halves says where it is
        if (c.args[0] > 1000 && g_mode != "knocked" && g_object_model[c.args[0]] == g_object_model[1000 + g_objects_asked]) {
            g_deck_top = cell_f(c.args[3]) + 0.518 + 0.02;
            g_deck = g_things[c.args[0]].pos;
        }
        if (c.args[0] == 1)
            g_stops.push_back(g_things[1].pos);
        if (c.args[0] == 1 && g_things[21].pos[1] > 206) // somebody sits where the stage is about to come
            g_things[21].pos = {103, 199, 30};
        return VISE_OK;
    }
    if (n == "ENTITY::SET_ENTITY_HEADING") {
        g_things[c.args[0]].heading = cell_f(c.args[2]);
        return VISE_OK;
    }
    if (n == "ENTITY::GET_ENTITY_HEADING")
        return ret({std::bit_cast<uint32_t>(float(g_things[c.args[0]].heading))}), VISE_OK;
    if (n == "ENTITY::ATTACH_ENTITY_TO_ENTITY") { // obj, ped, bone, offset, turn: first y, then x, then z, as in GTA
        Thing& t = g_things[c.args[0]];
        t.on = c.args[2];
        t.bone = g_bone_ids.at(c.args[4]);
        t.how = turned(2, cell_f(c.args[8])).then(turned(0, cell_f(c.args[7]))).then(turned(1, cell_f(c.args[7], 1)));
        t.how.o = {cell_f(c.args[5]), cell_f(c.args[5], 1), cell_f(c.args[6])};
        return VISE_OK;
    }
    if (n == "ENTITY::GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS")
        return v3(frame_of(c.args[0]).at({cell_f(c.args[2]), cell_f(c.args[2], 1), cell_f(c.args[3])})), VISE_OK;
    if (n == "PED::GET_PED_BONE_INDEX") {
        const auto it = std::find(g_bone_ids.begin(), g_bone_ids.end(), static_cast<uint32_t>(c.args[2]));
        return ret({it == g_bone_ids.end() ? 0xFFFFFFFFull : static_cast<uint64_t>(it - g_bone_ids.begin())}), VISE_OK;
    }
    if (n == "ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE")
        return v3(frame_of(c.args[0]).at(bone_of(c.args[0], g_bone_ids.at(c.args[2])))), VISE_OK;
    if (n == "MAP::BLIP_ADD_FOR_COORDS")
    {
        g_blips.insert(++g_blip);
        g_most_blips = std::max(g_most_blips, g_blips.size());
        return ret({static_cast<uint64_t>(g_blip)}), VISE_OK;
    }
    if (n == "ENTITY::HAS_COLLISION_LOADED_AROUND_ENTITY")
        return ret({1}), VISE_OK;
    if (n == "PED::IS_PED_MALE")
        return ret({c.args[0] % 2}), VISE_OK;
    if (n == "TASK::TASK_START_SCENARIO_IN_PLACE_HASH" && c.args[0] != 107) // one never starts to cheer
        g_scenario.insert(c.args[0]);
    if (n == "PED::IS_PED_USING_ANY_SCENARIO")
        return ret({g_scenario.count(c.args[0])}), VISE_OK;
    if (n == "GRAPHICS::DRAW_LIGHT_WITH_RANGE")
        ++g_lights;
    if (n == "STREAMING::HAS_NAMED_PTFX_ASSET_LOADED")
        return ret({c.args[0] == 0xC27BFEA1u || (g_all_fx && (c.args[0] == 0xF47D1448u))}), VISE_OK; // core, anm_fire
    if (n == "GRAPHICS::_START_PTFX_LOOPED_AT_COORD") {
        g_fx.insert(700 + ++g_fx_made);
        return ret({static_cast<uint64_t>(700 + g_fx_made)}), VISE_OK;
    }
    if (n == "GRAPHICS::REMOVE_PARTICLE_FX")
        g_fx.erase(c.args[0]);
    if (n == "PERSCHAR::_QUERY_PERSCHAR_INDEX_FROM_HASH")
        return ret({77, 1}), VISE_OK;
    if (n == "PERSCHAR::_FORCE_SPAWN_PERSCHAR")
        g_forced = true;
    if (n == "PERSCHAR::_GET_PERSCHAR_INDEX_FROM_PED_INDEX") // only your partner is one of the story's own here
        return ret({c.args[0] == 2 ? 77ull : 0ull, c.args[0] == 2 ? 1ull : 0ull}), VISE_OK;
    if (n == "PERSCHAR::_GET_PERSCHAR_PED_INDEX") {
        return ret({g_partner ? 2ull : 0ull, g_partner ? 9ull : 0ull}), VISE_OK;
    }
    if (n == "VISE::_CREATE_RESULT") {
        const uint64_t id = c.args[0];
        if (id == 3)
            return ret({3, 0, 0}), VISE_OK;
        const int need = id == 5 ? (g_mode == "stop" ? 390 : 120) : 4;
        if (++g_polls[id] < need)
            return ret({1, 0, 0}), VISE_OK;
        g_arrived.insert(100 + id);
        return ret({2, 100 + id, 3}), VISE_OK;
    }
    if (n == "PED::DELETE_PED") {
        g_deleted.insert(*reinterpret_cast<uint64_t*>(c.args[0]));
        return VISE_OK;
    }
    if (n == "CAMERA::DESTROY_CAM")
        g_cams_gone.insert(c.args[0]);
    if (n == "CAMERA::SET_CAM_ACTIVE") {
        const bool was_on = g_cams_on.count(c.args[0]) != 0;
        c.args[1] ? (void)g_cams_on.insert(c.args[0]) : (void)g_cams_on.erase(c.args[0]);
        if (!c.args[1] && was_on && !g_cams_on.empty()) // else it is being put away
            g_cuts.push_back({g_song_time ? g_song_time() : -1000.0, g_cams_on.size()});
    }
    if (n == "PLAYER::PLAYER_PED_ID")
        ret({1, 7});
    else if (n == "PLAYER::_GET_PARTNER_PED")
        ret({g_partner ? 2ull : 0ull, g_partner ? 9ull : 0ull});
    else if (n == "PLAYER::_GET_PLAYER_CHARACTER_HASH")
        ret({0x072B3FF4});
    else if (n == "CAMERA::CREATE_CAMERA_WITH_PARAMS")
        ret({g_cams.emplace(5 + g_cams.size(), 0.0).first->first});
    else if (n == "ENTITY::HAS_ENTITY_CLEAR_LOS_TO_COORD") // at this stage somebody always stands in the way of it, but for the wide view
        ret({g_mode == "stage1" && cell_f(c.args[3]) - g_kept.at(1).z < 2.3 ? 0ull : 1ull});
    else if (n == "PED::IS_PED_RAGDOLL")
        ret({g_knocked && c.args[0] == 1 ? 1ull : 0ull});
    else if (n == "ENTITY::DOES_ENTITY_EXIST")
        ret({g_deleted.count(c.args[0]) || g_objects_gone.count(c.args[0]) ? 0ull : 1ull});
    else if (n == "ENTITY::GET_ENTITY_COORDS")
        v3(g_things[c.args[0]].pos);
    else if (n == "ENTITY::GET_ENTITY_FORWARD_VECTOR")
        ret({f2(0, 1), f2(0, 0)});
    return VISE_OK;
}

static std::filesystem::path g_clips; // where the movements lie
static int g_no_clip = 0;
static void VISE_CALL on_pose(void*, vise_str_view_t, vise_str_view_t p)
{
    const std::string s(p.data, p.len);
    if (const std::string nobody(32, '0'); s.find("\"ped\":\"" + nobody) != std::string::npos) { // the trial before a show, answered as the real one does
        const std::string why = std::string(g_pose_version) == "rig" ? R"("reason":"no_skel",)" : "";
        const std::string answer = R"({"cmd":"prepared","ok":"0",)" + why + R"("ped":")" + nobody + R"(","clip":"fest-lucia-guitar-ready"})";
        g_core->emit_event("vi_emotes:pose_status", answer.c_str());
        return;
    }
    if (const auto at = s.find("\"clip\":\"fest-now-"); at != std::string::npos && !std::filesystem::exists(g_clips / (s.substr(at + 8, s.find('"', at + 8) - at - 8) + ".vian")))
        ++g_no_clip, std::printf("NO SUCH CLIP THEN: %s\n", s.c_str()); // a song's own clips are taken away again later
    {
        std::lock_guard lock(g_m);
        g_pose.push_back(s);
        if (const auto at = s.find("\"ped\":\""); at != std::string::npos && s.find("-keys-") != std::string::npos)
            g_keys.insert(std::strtoull(s.substr(at + 7, 2).c_str(), nullptr, 16));
        if (const auto at = s.find("\"ped\":\""); at != std::string::npos && s.find("-bass-") != std::string::npos)
            if (const uint64_t who = std::strtoull(s.substr(at + 7, 2).c_str(), nullptr, 16); who > 2)
                g_bass.insert(who);
        g_pose_at.push_back(g_song_time ? g_song_time() : -1000.0);
        g_pose_cam.push_back(g_cams_on.size() == 1 ? *g_cams_on.begin() : 0);
        const auto at = s.find("\"ped\":\"");
        const uint64_t ped = at == std::string::npos ? 0 : std::strtoull(s.substr(at + 7, 2).c_str(), nullptr, 16);
        if (s.find("\"cmd\":\"play\"") != std::string::npos) {
            std::erase_if(g_slots, [&](const auto& e) { return e.second == ped; });
            int slot = 0;
            if (s.find("\"sync\":\"1\"") != std::string::npos)
                for (slot = 1; g_slots.count(slot);)
                    ++slot;
            g_slots[slot] = ped;
            g_most_posed = std::max(g_most_posed, g_slots.size());
        } else if (s.find("\"cmd\":\"stop\"") != std::string::npos)
            std::erase_if(g_slots, [&](const auto& e) { return !ped || e.second == ped; });
    }
    if (s.find("\"hello\"") != std::string::npos)
        g_core->emit_event("vi_emotes:pose_status", (R"({"cmd":"ready","version":")" + std::string(g_pose_version) + R"(","music":"1"})").c_str());
}
static vise_status_t VISE_CALL pose_init(const vise_host_api_v1* host, vise_plugin_info_v1* info) noexcept
{
    info->size = sizeof(*info);
    info->abi_major = VISE_ABI_MAJOR;
    info->abi_minor = 3;
    info->name = {"fake vi emotes", 14};
    info->version = {"1", 1};
    info->author = {"rig", 3};
    vise_handle_t h{};
    return host->subscribe_event(host->ctx, {"vi_emotes:pose", 14}, on_pose, nullptr, &h);
}
static void VISE_CALL pose_down(const vise_host_api_v1*) noexcept {}

// --- a newer host for LMB's vise-luau.asi --------------------------------------------------------
// It asks for a newer ABI than this VISE source has. The table only ever grows at its end, so it
// gets ours with the entries we do not know answering "not supported".
static struct {
    vise_host_api_v1 host;
    void* extra[32];
} g_newer;
static vise_plugin_entry_fn g_luau_init = nullptr;
static vise_plugin_shutdown_fn g_luau_down = nullptr;
static vise_status_t VISE_CALL not_supported() { return VISE_ERR_NOT_SUPPORTED; }
static vise_status_t VISE_CALL luau_init(const vise_host_api_v1* host, vise_plugin_info_v1* info)
{
    g_newer.host = *host;
    for (auto& e : g_newer.extra)
        e = reinterpret_cast<void*>(&not_supported);
    g_newer.host.size = sizeof(g_newer);
    vise_status_t st = VISE_ERR_ABI_MISMATCH;
    for (uint16_t minor = host->abi_minor; minor < 40 && st == VISE_ERR_ABI_MISMATCH; ++minor) {
        g_newer.host.abi_minor = minor;
        st = g_luau_init(&g_newer.host, info);
    }
    std::printf("vise-luau.asi started on ABI 1.%u (this source has 1.%u): %s\n", g_newer.host.abi_minor, host->abi_minor,
                vise_status_name(st));
    info->abi_minor = std::min(info->abi_minor, host->abi_minor);
    return st;
}
static void VISE_CALL luau_down(const vise_host_api_v1*) { g_luau_down(&g_newer.host); }

// --- the overlay -----------------------------------------------------------------------------
static std::string g_frame;
static int g_ops = 0;
static void op(const char* fmt, ...)
{
    char b[512];
    va_list a;
    va_start(a, fmt);
    std::vsnprintf(b, sizeof(b), fmt, a);
    va_end(a);
    g_frame += b;
    ++g_ops;
}
// Pictures in which a note waits on its button, and in which it is already past it. On the button (0.88 of 1440 down) a note is
// 167 wide and 42 high; it keeps that shape as it grows.
static std::atomic<int> g_notes_wait{0}, g_notes_past{0};
static void look_at_notes(float y, float w, float h, float a)
{
    if (w < 160 || a < 0.9f || std::abs(h / w - 0.2521f) > 0.003f)
        return;
    const float below = y + h / 0.86f / 2 - 0.88f * 1440;
    if (std::abs(below) < 0.6f)
        ++g_notes_wait;
    else if (below > 1.8f)
        ++g_notes_past;
}
static vise_luau_ui_bridge_v1 bridge()
{
    vise_luau_ui_bridge_v1 b{};
    b.size = sizeof(b);
    b.begin_window = [](void*, const char*, float, float, float, float, uint32_t) { return 0; };
    b.end_window = [](void*) {};
    b.text = [](void*, const char*) {};
    b.button = [](void*, const char*) { return 0; };
    b.push_color = [](void*, uint32_t, float, float, float, float) {};
    b.pop_color = [](void*, int) {};
    b.draw_rect = [](void*, float x, float y, float w, float h, float r, float g, float bl, float a, float rd) {
        look_at_notes(y, w, h, a);
        op("R %.1f %.1f %.1f %.1f %.3f %.3f %.3f %.3f %.1f\n", x, y, w, h, r, g, bl, a, rd);
    };
    b.draw_line = [](void*, float x, float y, float x2, float y2, float r, float g, float bl, float a, float t) {
        op("L %.1f %.1f %.1f %.1f %.3f %.3f %.3f %.3f %.1f\n", x, y, x2, y2, r, g, bl, a, t);
    };
    b.create_canvas = [](void*, uint32_t, uint32_t) -> uint32_t { static uint32_t n = 0; return ++n; };
    b.update_canvas = [](void*, uint32_t, const uint8_t*, std::size_t, uint32_t) -> int { return 1; };
    b.destroy_canvas = [](void*, uint32_t) {};
    b.draw_canvas = [](void*, uint32_t id, float x, float y, float w, float h, float r, float g, float bl, float a) -> int {
        op("I %.1f %.1f %.1f %.1f %.3f %.3f %.3f %.3f canvas%u\n", x, y, w, h, r, g, bl, a, id);
        return 1;
    };
    b.draw_image = [](void*, const char* path, float x, float y, float w, float h, float r, float g, float bl, float a) -> int {
        ++g_files_drawn;
        op("I %.1f %.1f %.1f %.1f %.3f %.3f %.3f %.3f %s\n", x, y, w, h, r, g, bl, a, path);
        return 1;
    };
    b.draw_text = [](void*, float x, float y, const char* s, float r, float g, float bl, float a) {
        op("T %.1f %.1f %.3f %.3f %.3f %.3f %s\n", x, y, r, g, bl, a, s);
    };
    b.load_font = [](void*, const char* path, float px) -> uint32_t { // a font's number is its size here
        ++g_fonts;
        g_fonts_late += g_song_time && g_song_time() > -100;
        const std::string p = path;
        const uint32_t size = static_cast<uint32_t>(px);
        return p.ends_with("Roboto-Medium.ttf") ? size : p.ends_with("BarlowCondensed-SemiBold.ttf") ? 1000 + size : p.ends_with("Lexend.ttf") ? 2000 + size : 0;
    };
    b.push_font = [](void*, uint32_t) { return 1; };
    b.pop_font = [](void*) {};
    b.draw_text_ex = [](void*, float x, float y, const char* s, float r, float g, float bl, float a, uint32_t font) {
        if (font)
            op("T %.1f %.1f %.3f %.3f %.3f %.3f #%u|%s\n", x, y, r, g, bl, a, font, s);
        else
            op("T %.1f %.1f %.3f %.3f %.3f %.3f %s\n", x, y, r, g, bl, a, s);
    };
    b.measure_text = [](void*, const char* s, uint32_t font, float* w, float* h) {
        if (font) {
            static const float tall[3] = {1.172f, 1.2f, 1.25f};
            const uint32_t k = std::min(font / 1000, 2u);
            float sum = 0;
            for (const char* q = s; *q; ++q)
                sum += *q >= 32 && *q < 127 ? g_letters[k][*q - 32] : 500.0f;
            *w = sum / 1000.0f * static_cast<float>(font % 1000) / tall[k];
            *h = static_cast<float>(font % 1000);
            return;
        }
        *w = static_cast<float>(std::strlen(s)) * 6.1f; // as wide as the letters really are, about
        *h = 13.0f;
    };
    b.get_viewport_size = [](void*, float* w, float* h) {
        *w = 2560;
        *h = 1440;
    };
    return b;
}

static void set_last_words() // each thread has its own
{
    std::set_terminate([] { // says what it died of
        try {
            if (const auto e = std::current_exception())
                std::rethrow_exception(e);
            std::printf("FAIL  the rig stopped without an exception\n");
        } catch (const std::exception& e) {
            std::printf("FAIL  the rig stopped: %s\n", e.what());
        } catch (...) {
            std::printf("FAIL  the rig stopped: an unknown exception\n");
        }
        std::fflush(stdout);
        std::_Exit(4);
    });
}

int main(int argc, char** argv)
{
    set_last_words();
    if (argc < 5)
        return 2;
    timeBeginPeriod(1); // sleeps to the millisecond, or the rig itself would be the coarsest clock here
    const std::string asked = argv[1]; // two are other modes with a twist
    g_all_fx = asked != "solo";
    const std::string mode = asked == "drink" || asked == "bare" ? "page" : asked == "break" || asked == "wanted" || asked == "oldpose" || asked == "newpose" ? "stop" : asked == "solo" ? "alone" : asked == "guitar" || asked == "strum" ? "clean" : asked;
    g_drink = asked == "drink";
    g_stars = asked == "wanted" ? 1 : 0;
    g_pose_version = asked == "oldpose" ? "1.0.15" : asked == "newpose" ? "1.2.0" : "rig";
    int stars_sent = 0, stars_later = -1, calm_at_end = -1;
    if (const wchar_t* rpf = _wgetenv(L"OPENMIC_AUDIO"); rpf && *rpf) // as the game has it: open all the time
        CreateFileW(rpf, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
    const fs::path bin = fs::absolute(argv[2]);
    g_clips = bin / "scripts" / "vi_emotes" / "poses";
    g_solo = asked == "solo";
    g_partner = mode != "alone" || g_solo;
    g_alone = g_solo || mode == "fetch";
    g_slope = mode == "knocked" ? 0.06 : 0.01; // once on a hillside, without room for the deck
    g_mode = mode;
    g_things[1].pos = {100, 200, 30};
    g_things[2].pos = mode == "fetch" ? V3{900, -400, 12} : V3{103, 197, 30}; // your partner: far away, or near you
    const V3 partner_was = g_things[2].pos;
    for (int i = 20; i < 23; ++i)
        g_things[i].pos = {104, 207, 30};
    {
        std::ifstream f(std::filesystem::path(argv[4]).parent_path() / "letter_widths.txt");
        std::string name;
        for (auto& font : g_letters) {
            f >> name;
            for (float& one : font)
                f >> one;
        }
        if (!f)
            return 3;
    }
    {
        std::ifstream f(argv[4]);
        std::string who;
        uint32_t id;
        V3 p;
        while (f >> who >> id >> p[0] >> p[1] >> p[2]) {
            g_bones[who][id] = p;
            if (who == "jason")
                g_bone_ids.push_back(id);
        }
    }

    vise::core::NativeRegistry reg;
    std::vector<std::unique_ptr<Native>> natives;
    {
        std::ifstream f(argv[3], std::ios::binary);
        const std::string j((std::istreambuf_iterator<char>(f)), {});
        // hash and name of every entry; the file is ours to read, and flat
        for (size_t p = 0; (p = j.find("\"hash\"", p)) != std::string::npos;) {
            const size_t a = j.find("0x", p), q = j.find("\"name\"", a);
            const size_t s = j.find('"', j.find(':', q)) + 1, e = j.find('"', s);
            natives.push_back(std::make_unique<Native>(Native{j.substr(s, e - s)}));
            reg.register_native(std::strtoull(j.substr(a, 18).c_str(), nullptr, 16), fake, natives.back().get(),
                                natives.back()->name);
            p = e;
        }
        uint64_t own = 0xFE57A00000000001ull; // VISE's own, which the game's list does not have
        for (const char* name : {"VISE::_POOL_SNAPSHOT", "VISE::_POOL_SNAPSHOT_AT", "VISE::_CREATE_PED_TRACKED", "VISE::_CREATE_RESULT",
                                 "VISE::_CREATE_RELEASE", "VISE::_CREATE_OBJECT_TRACKED"}) {
            natives.push_back(std::make_unique<Native>(Native{name}));
            reg.register_native(own++, fake, natives.back().get(), natives.back()->name);
        }
        std::printf("%zu natives faked\n", natives.size());
    }

    vise::offline::Core core(log_sink, nullptr, true);
    g_core = &core;
    core.set_native_registry(&reg);
    OfflineModule fest_mod(bin / "plugins" / "festival.asi"), luau_mod(bin / "plugins" / "vise-luau.asi");
    vise::offline::Core::Plugin pose(core), fest(core), luau(core);
    if (pose.start(pose_init, pose_down) != VISE_OK)
        return 3;
    if (const auto d = vise::offline::start_offline_plugin(fest_mod, fest); d.error != vise::offline::PluginLoadError::none) {
        std::printf("FAIL could not start festival.asi: %s\n", d.message.c_str());
        return 3;
    }
    g_luau_init = luau_mod.symbol<vise_plugin_entry_fn>("vise_plugin_init");
    g_luau_down = luau_mod.symbol<vise_plugin_shutdown_fn>("vise_plugin_shutdown");
    if (!g_luau_init || luau.start(luau_init, luau_down) != VISE_OK) {
        std::printf("FAIL could not start vise-luau.asi\n");
        return 3;
    }
    if (mode.starts_with("stage"))
        if (std::ifstream f("kit.txt"); f)
            f >> g_kit[0] >> g_kit[1] >> g_kit[2];
    if (mode.starts_with("stage") || mode == "page") { // as the tour saved and measured them
        std::ifstream f("kept.txt");
        Kept k;
        while (f >> k.i >> k.x >> k.y >> k.z >> k.fx >> k.fy) {
            for (auto& row : k.at) for (double& v : row) f >> v;
            g_kept.push_back(k);
        }
        if (mode == "page") // you walk up to the first of them
            g_things[1].pos = {g_kept.at(0).x + 1, g_kept.at(0).y, g_kept.at(0).z + 1};
    }
    const auto press_lane = fest_mod.symbol<void (*)(int, int)>("festival_test_press");
    const auto press_pad = fest_mod.symbol<void (*)(unsigned)>("festival_test_pad");
    const bool guitar = asked == "guitar" || asked == "strum";
    auto press = [&, frets = 0u, up = false](int lane, int down) mutable { // on a guitar: A B Y X LB, and the D-pad to strum
        if (!guitar)
            return press_lane(lane, down);
        static const unsigned fret[] = {1u << 4, 1u << 5, 1u << 7, 1u << 6, 1u << 8};
        if (lane == 5 && asked == "strum") // here the overdrive is started by the tilt
            return press_pad(frets | (down ? 1u << 21 : 0));
        if (lane > 0)
            frets = down ? frets | fret[lane - 1] : frets & ~fret[lane - 1];
        press_pad(frets);
        if (lane == 0 || (down && lane <= 4 && asked == "guitar")) { // the bar moves in both modes; only in one of them does it play
            up = !up;
            press_pad(frets | (up ? 1u : 2u));
            press_pad(frets);
        }
    };
    const auto song_time = fest_mod.symbol<double (*)()>("festival_test_song_time");
    g_song_time = song_time;
    fest_mod.symbol<void (*)()>("festival_test_mute")();
    const auto crowd_now = fest_mod.symbol<double (*)()>("festival_test_crowd");
    double loudest = 0, crowd_after = 1;
    bool early_prompt = false;
    const auto key = luau_mod.symbol<vise_luau_set_test_key_fn>("vise_luau_set_test_key");
    const auto draw = luau_mod.symbol<vise_luau_dispatch_ui_fn>("vise_luau_dispatch_ui");
    const auto br = bridge();
    luau_mod.symbol<vise_luau_set_ui_bridge_fn>("vise_luau_set_ui_bridge")(&br);
    key({"", 0}, 0);
    const std::string scripts = (bin / "scripts").string();
    if (luau_mod.symbol<vise_luau_watch_directory_fn>("vise_luau_watch_directory")({scripts.data(), scripts.size()}) != VISE_OK)
        return 3;

    std::atomic<bool> quit{false};
    std::ofstream frames(mode + ".frames", std::ios::binary);
    std::atomic<int> drawn{0};
    int max_ops = 0;
    std::atomic<int> last_ops{0};
    // The render thread: three pictures in a burst for every game frame, as Tequila does with 3x frame generation.
    std::thread hud([&] {
        set_last_words();
        std::mt19937 rng(3);
        std::uniform_int_distribution<int> d(23, 27);
        double next_save = 0.0;
        for (int n = 0; !quit; ++n) {
            std::this_thread::sleep_for(std::chrono::milliseconds(n % 3 ? 1 : d(rng)));
            g_frame.clear();
            g_ops = g_files_drawn = 0;
            draw(0);
            if (g_song_time && g_song_time() > 1)
                g_most_files = std::max(g_most_files, g_files_drawn);
            last_ops = g_ops;
            if (g_still)
                g_ghosts += g_ops;
            ++drawn;
            max_ops = std::max(max_ops, g_ops);
            if (now_s() >= next_save && !g_frame.empty()) {
                next_save = now_s() + 0.5;
                char h[64];
                std::snprintf(h, sizeof(h), "F %.3f\n", now_s());
                frames << h << g_frame;
            }
        }
    });
    // The player. timing: taps 30 ms after each beat. Otherwise the chart, 12 ms late, holding what is held.
    // song: note 45 is missed (a lost multiplier), then 52 to 64 (a bad patch).
    struct Move { double t; int lane; int down; };
    std::vector<Move> plan;
    const bool song = mode != "timing" && mode != "tour" && mode != "retour";
    if (!song)
        for (int b = 0; b < 40; ++b) {
            plan.push_back({1.0 + b * 0.5 + 0.030, 1 + b % 4, 1});
            plan.push_back({1.0 + b * 0.5 + 0.090, 1 + b % 4, 0});
        }
    int chart_notes = 0;
    double bar = 2.0, first_beat = 1.0;
    if (song) {
        std::ifstream f(bin / "scripts" / "lib" / (mode == "radio" ? "festival_radio_83_116.luau" : "festival_test_track.luau"));
        const std::regex note(R"(\{ ([\d.]+), (\d), ([\d.]+) \})");
        bool ours = mode != "radio"; // the menu goes one song down, back up, and one level up: hard
        for (std::string l; std::getline(f, l);)
            if (l.find("= [[") != std::string::npos)
                ours = l.find("hard =") != std::string::npos;
            else if (double v; std::sscanf(l.c_str(), " bpm = %lf", &v) == 1)
                bar = 240.0 / v;
            else if (std::sscanf(l.c_str(), " first_beat = %lf", &v) == 1)
                first_beat = v;
            else if (std::smatch m; ours && std::regex_search(l, m, note)) {
                ++chart_notes;
                if (mode == "song" && (chart_notes == 45 || (chart_notes >= 52 && chart_notes <= 64)))
                    continue;
                const double t = std::stod(m[1]) + 0.012;
                plan.push_back({t, std::stoi(m[2]), 1});
                plan.push_back({t + std::max(0.06, std::stod(m[3])), std::stoi(m[2]), 0});
            }
        std::stable_sort(plan.begin(), plan.end(), [](const Move& x, const Move& y) { return x.t < y.t; });
    }
    std::thread hands([&] {
        set_last_words();
        size_t i = 0;
        double before = -1000, next_over = 5.0;
        while (!quit) {
            std::this_thread::sleep_for(std::chrono::microseconds(500));
            const double t = song_time();
            if (t < before - 1.0 && t > -900) { // the song started again, or went back a little
                i = 0;
                next_over = t + 1.0;
                while (i < plan.size() && plan[i].t < t)
                    ++i;
                if (mode == "timing")
                    i = 0;
            }
            if (t > -900)
                before = t;
            else if (mode == "timing")
                before = 1000;
            if (mode == "watch") // nobody at the keys
                continue;
            if (song && t > next_over) { // the overdrive, tried every second
                next_over = t + 1.0;
                press(5, 1);
                press(5, 0);
            }
            bool strum = false;
            while (t > -900 && i < plan.size() && t >= plan[i].t) {
                press(plan[i].lane, plan[i].down);
                strum |= asked == "strum" && plan[i].down;
                ++i;
            }
            if (strum) // all frets of a chord, then the bar once
                press(0, 1);
        }
    });

    const char* start_key = song ? "9" : "8";
    const bool on_stage = mode.starts_with("stage");
    if (on_stage)
        g_stage = std::atoi(mode.c_str() + 5);
    const double stop_at = asked == "break" ? 1e9 : mode == "stop" ? 17.0 : mode == "radio" ? 56.0 : 1e9, give_up = 72.0;
    bool froze = false;
    int quiet_pauses = 0, rewinds = 0, break_silent = 0, break_right = 0;
    double back_from = -1;
    int ticks = 0;
    std::mt19937 rng(5);
    std::uniform_int_distribution<int> tick(28, 50);
    double last = now_s(), finished = 0.0;
    int stage = 0;
    // Keys one after the other, each when its time has come: two ticks down, three up. By the clock alone a busy computer would
    // lose presses, or repeat them; and nothing is pressed before the script is there to see it.
    const auto press_keys = [&key](const std::vector<std::pair<double, std::string>>& keys, double t) {
        static size_t next = 0;
        static int held = 0;
        static bool ready = false;
        if (!ready) {
            std::lock_guard lock(g_m);
            ready = std::any_of(g_logs.begin(), g_logs.end(), [](const std::string& l) { return l.find("[Festival] ready") != std::string::npos; });
        }
        if (ready && next < keys.size() && (held > 0 || t > keys[next].first)) {
            const auto& k = keys[next].second;
            key({k.data(), k.size()}, held < 2 ? 1 : 0);
            if (++held == 5)
                held = 0, ++next;
        }
    };
    while (now_s() < give_up) {
        std::this_thread::sleep_for(std::chrono::milliseconds(tick(rng)));
        const double t = now_s();
        const auto down = [&](bool on) { key({start_key, std::strlen(start_key)}, on ? 1 : 0); };
        const bool menu = mode == "radio" || mode == "watch" || mode == "tour" || mode == "retour";
        if (on_stage && t < 13.0) { // 7, two stations to the left, down to this stage, Enter
            std::vector<std::pair<double, std::string>> keys = {{1.8, "7"}, {2.4, "Q"}, {2.8, "Q"}};
            for (int i = 0; i < g_stage; ++i)
                keys.push_back({3.2 + 0.3 * i, "DOWN"});
            keys.push_back({3.4 + 0.3 * g_stage, "ENTER"});
            press_keys(keys, t);
        }
        loudest = std::max(loudest, crowd_now());
        crowd_after = crowd_now();
        if (mode == "page") { // near the stage: first just standing there, then looking closely the other way, then at somebody in front of it
            const V3 me = g_things[1].pos;
            static const V3 home = g_things[20].pos;
            const double leaves = g_drink ? 2.7 : 3.5; // with a drink the prompt needs a moment longer
            if (t < leaves)
                early_prompt = early_prompt || [&] { std::lock_guard lock(g_m); return std::any_of(g_logs.begin(), g_logs.end(), [](const std::string& l) { return l.find("own prompt is up") != std::string::npos; }); }();
            g_look = t < 2.2 ? 0 : t < 2.7 ? 1 : !g_drink && t > leaves && t < leaves + 0.25 ? 0 : t < 5.0 ? 2 : 0; // let go once, then hold again
            static bool past = false;
            if (!g_drink && !past && t > leaves)
                past = true, g_turned = 0.40; // 23 degrees past the stage: the camera turns back
            if (t > 2.2 && t < leaves)
                g_things[20].pos = {me[0] - 0.5, me[1] + 0.05, me[2]};
            else if (t >= leaves && t < leaves + 0.2)
                g_things[20].pos = home;
        }
        if (g_drink && t > 4.0 && t < 4.3)
            key({"E", 1}, t < 4.15 ? 1 : 0);
        if (asked == "break") { // resume; start over; look at the buttons, then leave
            static const std::vector<std::vector<std::pair<double, std::string>>> plans = {{{1.2, "ENTER"}}, {{1.0, "DOWN"}, {1.4, "ENTER"}},
                {{1.0, "DOWN"}, {1.3, "DOWN"}, {1.6, "ENTER"}, {2.2, "RIGHT"}, {2.6, "DELETE"}, {3.1, "DOWN"}, {3.4, "DOWN"}, {3.8, "ENTER"}}};
            static size_t part = 0;
            static double from = -1, at = 0, next = 0;
            if (from < 0 && part < plans.size() && t > next && song_time() > 4.0)
                from = t, at = song_time();
            if (from >= 0) {
                const double d = t - from;
                if (d < 0.75)
                    key({"DELETE", 6}, d < 0.6 ? 1 : 0);
                if (d > 0.75 && d < 0.95)
                    break_silent += song_time() < -900;
                for (const auto& [when, k] : plans[part])
                    if (d > when && d < when + 0.28)
                        key({k.data(), k.size()}, d < when + 0.14 ? 1 : 0);
                if (d > plans[part].back().first + 0.3 && (song_time() > -900 || part == 2)) {
                    std::printf("menu %zu at %.1f s, on from %.1f s\n", part, at, song_time());
                    break_right += part == 0 ? std::abs(at - 1.7 - song_time()) < 0.8 : part == 1 ? song_time() < 1.5 : 1;
                    ++part;
                    from = -1;
                    next = t + 1.5;
                }
            }
        }
        if (mode == "page") { // the prompt; a station back, down, harder, a favorite; Practice again and play
            stage = 9;
            static const std::vector<std::pair<double, std::string>> keys = asked == "bare" ? std::vector<std::pair<double, std::string>>{{10.5, "ENTER"}, {13.0, "DELETE"}} // nothing to play: out again
                : std::vector<std::pair<double, std::string>>{{5.5, "Q"}, {6.2, "DOWN"}, {6.7, "DOWN"}, {7.2, "F"}, {7.7, "RIGHT"}, {8.2, "PAGEDOWN"}, {8.6, "E"}, {10.5, "ENTER"}};
            press_keys(keys, t);
        } else if (mode == "retour") { // the three that are left: keep, skip, keep
            static const std::vector<std::pair<double, std::string>> keys = {{0.6, "7"}, {1.2, "E"}, {1.6, "UP"}, {2.0, "ENTER"}, {9.0, "8"}, {16.0, "9"}, {29.0, "8"}};
            press_keys(keys, t);
        } else if (mode == "tour") { // keep the first, skip the second, end it at the third
            static const std::vector<std::pair<double, std::string>> keys = {{0.6, "7"}, {1.2, "E"}, {1.8, "ENTER"}, {9.0, "8"}, {16.0, "9"}, {24.0, "7"}};
            press_keys(keys, t);
        } else if (menu && t < 5.0) { // the menu: the first song one level up, or the show
            static const std::vector<std::pair<double, std::string>> keys =
                mode == "radio" ? std::vector<std::pair<double, std::string>>{{0.8, "7"}, {1.3, "E"}, {1.7, "E"}, {2.1, "DOWN"}, {2.6, "DOWN"}, {2.9, "F"}, {3.2, "RIGHT"}}
                                : std::vector<std::pair<double, std::string>>{{0.4, "7"}, {1.0, "TAB"}, {1.4, "RIGHT"}, {1.8, "RIGHT"}, {2.2, "RIGHT"}};
            press_keys(keys, t);
            if (t > 4.0 && song_time() > 0 && !g_previewed) {
                g_previewed = true;
                std::printf("the menu plays the song from %.1f s\n", song_time());
            }
        }
        if (mode == "tour" || mode == "retour")
            stage = 9;
        if (stage == 0 && t > (on_stage ? 13.0 : menu ? 5.0 : 1.0)) { down(true); stage = 1; }
        else if (stage == 1) { down(false); stage = 2; }
        else if (stage == 2 && t > stop_at) { down(true); stage = 3; }
        else if (stage == 3) { down(false); stage = 4; }
        if (song && song_time() > 3.0 && g_things[21].pos[1] < 206 && g_things[20].pos[1] > 206) // somebody walks onto the stage
            g_things[20].pos = {101, 199.5, 30};
        if (g_paused == 0)
            g_timer += (t - last) * 1000.0;
        if (mode == "pause") { // four pauses, each noticed in another way; in the last the scripts stand still too, as in the game
            static int done = 0;
            static double since = 0, at = 0;
            if (g_paused == 0 && done < 4 && song_time() > 3.5 + 2.0 * done && t > since + 3.0) {
                at = song_time();
                since = t;
                g_paused = done + 1;
                if (done == 3) // in the game it is a button that opens the menu
                    key({"ESC", 3}, 1);
                if (done == 0)
                    core.emit_event("vi_emotes:pose_status", R"({"cmd":"paused","value":"1"})");
            } else if (g_paused != 0 && t > since + 1.6) {
                quiet_pauses += song_time() < 0;
                if (done == 0)
                    core.emit_event("vi_emotes:pose_status", R"({"cmd":"paused","value":"0"})");
                g_paused = 0;
                key({"ESC", 3}, 0);
                since = t;
                back_from = at;
                g_still = false;
                ++done;
            } else if (g_paused == 0 && back_from > 0 && song_time() > 0) {
                rewinds += std::abs(back_from - 2.0 - song_time()) < 0.6;
                std::printf("paused at %.1f s, on from %.1f s\n", back_from, song_time());
                back_from = -1;
            }
        }
        if (mode == "pause" && g_paused == 4) {
            static double begun = t;
            g_still = t > begun + 0.4; // a moment to notice
            last = t;
            continue;
        }
        if (static bool hitched = false; mode == "freeze" && !hitched && song_time() > 3.0) { // a hiccup, as when a song starts
            hitched = true;
            const double at = song_time();
            const int ops_before = drawn;
            int empty = 0, seen = 0;
            for (int i = 0; i < 35; ++i) { // longer than the 0.25 s after which the screen used to go
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
                seen += last_ops > 20, empty += last_ops <= 20;
            }
            g_hiccup = {song_time() - at, double(drawn - ops_before), double(empty), double(seen)};
        }
        if (mode == "freeze" && !froze && song_time() > 6.0) { // the game stands still for a moment
            froze = true;
            std::this_thread::sleep_for(std::chrono::milliseconds(1500));
        }
        if (static bool drawn_up = false; !drawn_up && song && song_time() > 3.0) { // for render_stage.py
            drawn_up = true;
            std::ofstream f("stage.txt");
            std::lock_guard lock(g_m);
            for (const auto& [id, th] : g_things) {
                const Pose3 p = frame_of(id);
                f << "thing " << id << ' ' << std::hex << th.model << std::dec;
                for (double v : p.o) f << ' ' << v;
                for (const auto& x : p.ax) for (double v : x) f << ' ' << v;
                f << '\n';
            }
            for (const auto& l : g_last_args)
                if (l.starts_with("CAMERA::CREATE")) {
                    unsigned long long c[8];
                    std::sscanf(l.c_str() + l.find(':', 10) + 1, "%llu,%llu,%llu,%llu,%llu,%llu", &c[0], &c[1], &c[2], &c[3], &c[4], &c[5]);
                    f << "cam " << cell_f(c[1]) << ' ' << cell_f(c[1], 1) << ' ' << cell_f(c[2]) << ' ' << cell_f(c[3]) << ' ' << cell_f(c[4]) << ' ' << cell_f(c[5]) << '\n';
                }
        }
        if (static bool looked = false; !looked && song && song_time() > 6.5) { // everyone's feet, and the drummer's seat
            looked = true;
            std::lock_guard lock(g_m);
            for (const auto& [slot, ped] : g_slots) {
                const V3 a = frame_of(ped).at(bone_of(ped, g_bone_ids.back())), b = frame_of(ped).at(bone_of(ped, g_bone_ids[g_bone_ids.size() - 2]));
                const V3 at = g_things[ped].pos;
                const bool on_deck = g_deck_top > 0 && std::hypot(at[0] - g_deck[0], at[1] - g_deck[1]) < 5.0 && at[2] > g_deck_top + 0.6;
                const double floor = on_deck ? g_deck_top : ground_at(at[0], at[1]), foot = std::min(a[2], b[2]) - floor;
                const double hip = frame_of(ped).at(bone_of(ped, 2167660057u))[2] - floor; // for the one who sits
                std::printf("ped %llu: ankles %.3f, hips %.3f over the %s\n", ped, foot, hip, on_deck ? "deck" : "ground");
                g_badly_placed += std::abs(foot - 0.09) > (g_stage >= 0 ? 0.03 : 0.012) && std::abs(hip - 0.571) > 0.012;
            }
        }
        if (mode == "knocked" && song_time() > 6.0)
            g_knocked = true;
        if (static bool upset = false; (asked == "song" || asked == "clean") && !upset && song_time() > 2.0) // the barkeeper comes for you
            upset = true, g_angry = 1;
        if (calm_at_end < 0 && finished > 0 && t > finished + 13.0)
            calm_at_end = g_calm_asked;
        if ((asked == "song" || asked == "stop") && stars_sent == 0 && song_time() > (asked == "stop" ? 0.5 : 5.0)) // somebody calls the police in the middle of it
            g_stars = 2, stars_sent = 1;
        if (asked == "stop" && stars_sent == 1 && finished > 0 && t > finished + 4.0) // and again after you left
            g_stars = 2, stars_sent = 2;
        if (asked == "stop" && stars_sent == 2 && t > finished + 15.0) // and much later, for something of your own
            stars_later = g_stars, g_stars = 3, stars_sent = 3;
        if (asked == "song" && finished > 0 && t > finished + 9.0) { // you fire a shot of your own after the show, and somebody calls the police
            if (stars_sent == 1)
                stars_later = g_stars, g_shooting = 1, stars_sent = 2;
            else if (stars_sent == 2 && t > finished + 9.3)
                g_shooting = 0, g_stars = 2, stars_sent = 3;
        }
        core.dispatch(t - last);
        if (const double took = (now_s() - t) * 1000.0; took > 20.0)
            std::printf("%7.2f  SLOW TICK: %.0f ms\n", t, took);
        ++ticks;
        last = t;
        if (finished == 0.0) {
            std::lock_guard lock(g_m);
            // The end of each test's report
            for (const auto& s : g_logs)
                if (s.find("Saved. The picture") != std::string::npos || s.find("trouble with the movements") != std::string::npos ||
                    s.find("ERROR") != std::string::npos || s.find("FAIL") != std::string::npos ||
                    s.find("The tour is over") != std::string::npos || s.find("The tour cannot") != std::string::npos || s.find("Not enough") != std::string::npos || s.find("Stopped.") != std::string::npos ||
                    s.find("so the song stopped") != std::string::npos || s.find("The police are after you") != std::string::npos || s.find("VI Emotes is too old") != std::string::npos || s.find("VI Emotes can't read") != std::string::npos || (asked == "bare" && s.find("the song page closed") != std::string::npos))
                    finished = t;
        } else if (t > finished + (asked == "stop" ? 17.0 : asked == "song" || asked == "clean" ? 14.5 : song ? 9.5 : 0.7)) {
            break;
        }
    }
    quit = true;
    hud.join();
    hands.join();
    luau.stop();
    fest.stop();
    pose.stop();
    core.set_native_registry(nullptr);

    int bad = 0;
    const auto check = [&](bool ok, const std::string& what) {
        std::printf("%s  %s\n", ok ? "PASS" : "FAIL", what.c_str());
        bad += !ok;
    };
    check(finished > 0.0, "the test ran to its end");
    if (asked == "bare")
        std::erase_if(g_script_errors, [](const std::string& l) { return l.find("radio songs: the game's audio file was not found") != std::string::npos || l.find("this song was not found in the game") != std::string::npos; }); // that is the point of it
    check(g_script_errors.empty(), "no script or plugin errors");
    if (asked == "wanted") {
        const auto has = [&](const char* w) { return std::any_of(g_logs.begin(), g_logs.end(), [&](const std::string& l) { return l.find(w) != std::string::npos; }); };
        check(has("The police are after you. Lose them first."), "nobody starts a show while wanted");
        check(g_stars == 1 && g_forgiven == 0 && !has("police: "), "and the star you had stays");
        check(!has("people: ") && g_cams.empty() && std::hypot(g_things[1].pos[0] - 100, g_things[1].pos[1] - 200) < 0.01, "no stage, and you stay where you are");
        std::printf("%s\n", bad ? "FAILED" : "all passed");
        return bad ? 1 : 0;
    }
    if (asked == "oldpose" || asked == "newpose") {
        const auto has = [&](const char* w) { return std::any_of(g_logs.begin(), g_logs.end(), [&](const std::string& l) { return l.find(w) != std::string::npos; }); };
        check(has("Your VI Emotes is too old for the band.") == (asked == "oldpose") && has("Install the newest Open Mic.") == (asked == "newpose"), "the right words for a plugin that cannot read our movements");
        check(!has("people: ") && g_cams.empty() && std::hypot(g_things[1].pos[0] - 100, g_things[1].pos[1] - 200) < 0.01, "no stage, and you stay where you are");
        std::printf("%s\n", bad ? "FAILED" : "all passed");
        return bad ? 1 : 0;
    }
    if (asked == "song")
        check(stars_sent == 3 && stars_later == 0 && g_forgiven == 1, "stars that come up during a song are taken away"),
            check(g_stars == 2, "those for a shot of your own right after it stay");
    if (asked == "song" || asked == "clean") {
        check(g_calmed == 1 && !g_angry, "whoever comes for you during a song is stopped");
        check(g_22_held == 0, "and is let be afterwards");
        std::printf("asked to stay calm %d times, %d of them until 13 s after the end\n", g_calm_asked.load(), calm_at_end);
        check(g_calm_asked > 100 && calm_at_end == g_calm_asked, "everybody around stays calm during the show, and only then");
    }
    if (asked == "stop")
        check(stars_sent == 3 && stars_later == 0 && g_forgiven == 2 && g_stars == 3, "also just after you left, but not what you get later");
    if (song && asked != "drink" && asked != "bare" && mode != "tour" && mode != "retour") {
        std::printf("the crowd: at most %.2f, %.3f at the end\n", loudest, crowd_after);
        check(loudest > 0.1 && crowd_after < 0.05, "the crowd is heard during the song and quiet afterwards");
    }
    if (on_stage) {
        const auto has = [&](const char* w) { return std::any_of(g_logs.begin(), g_logs.end(), [&](const std::string& l) { return l.find(w) != std::string::npos; }); };
        const Kept& k = g_kept.at(g_stage);
        for (const auto& l : g_logs)
            if (l.find("stage: the map's own") != std::string::npos || l.find("the map's own things") != std::string::npos || l.find("people: ") != std::string::npos || l.find("cameras:") != std::string::npos)
                std::printf("%s\n", l.c_str());
        check(has("stage: the map's own at"), "the band is on the map's own stage");
        static const char* names[] = {"Key Lento, west side", "Key Lento, by the Marina Club", "Downtown amphitheater", "Virginia Key", "North Beach", "North side", "The marsh, south", "Lowlands, middle"};
        check(has((std::string("playing on the map's stage: ") + names[g_stage]).c_str()), "and it is the stage that was chosen");
        { // the drum camera: before the two of you on a stage of the usual size, behind you where you stand close together
            std::vector<std::array<float, 8>> cams;
            for (const auto& l : g_last_args)
                if (l.starts_with("CAMERA::CREATE_CAMERA_WITH_PARAMS:")) {
                    std::array<float, 8> v{};
                    std::stringstream in(l.substr(l.find(":", l.find("PARAMS")) + 1));
                    std::string one;
                    std::vector<uint64_t> raw;
                    while (std::getline(in, one, ','))
                        raw.push_back(std::stoull(one));
                    for (int i = 0; i < 8 && 1 + i / 2 < static_cast<int>(raw.size()); ++i)
                        v[i] = std::bit_cast<float>(static_cast<uint32_t>(raw[1 + i / 2] >> (i % 2 * 32)));
                    cams.push_back(v);
                }
            float apart = 0, ahead = 0;
            int drums = -1, crowd = -1;
            for (const auto& l : g_logs) {
                if (const auto at = l.find("; you "); at != std::string::npos)
                    std::sscanf(l.c_str() + at, "; you %f m apart, %f ahead", &apart, &ahead);
                if (const auto at = l.find("cameras: wide"); at != std::string::npos && crowd < 0)
                    if (const auto d = l.find("crowd", at); d != std::string::npos)
                        crowd = static_cast<int>(std::count(l.begin() + at, l.begin() + d, ','));
                if (const auto at = l.find("cameras: wide"); at != std::string::npos && drums < 0)
                    if (const auto d = l.find("drums", at); d != std::string::npos)
                        drums = static_cast<int>(std::count(l.begin() + at, l.begin() + d, ','));
            }
            // At the marsh (stage6) the wide camera has its own place, 0.5 to the left and 4.2 ahead, and looks at 0.4 to the right
            const float wide_f = mode == "stage6" ? 4.2f : 8.7f, wide_r = mode == "stage6" ? -0.5f : 0.0f;
            const auto front = [&](const auto& wide) {
                const float fx = std::sin(wide[6]), fy = -std::cos(wide[6]), turn = mode == "stage6" ? std::atan2(0.9f, 4.2f) : 0.0f;
                return std::pair{fx * std::cos(turn) + fy * std::sin(turn), fy * std::cos(turn) - fx * std::sin(turn)};
            };
            bool right = false;
            if (apart > 0 && drums > 0 && drums < static_cast<int>(cams.size())) {
                // the front of the stage is the way the wide camera looks, turned round
                const auto& wide = cams[0];
                const auto& cam = cams[drums];
                const auto [fx, fy] = front(wide);
                const float dx = cam[0] - wide[0], dy = cam[1] - wide[1];
                const float f = wide_f + dx * fx + dy * fy, r = wide_r + dx * fy - dy * fx;
                std::printf("drum camera: %.2f ahead, %+.2f to the right; the two of you %.2f ahead, %.2f m apart\n", f, r, ahead, apart);
                right = apart > 2.5f ? std::abs(f - 0.85f) < 0.05f && std::abs(r - 0.45f) < 0.05f : std::abs(f - (ahead - 0.40f)) < 0.05f && std::abs(r) < 0.05f;
            }
            check(right, "nobody stands in front of the drum camera");
            bool there = false;
            if (crowd > 0 && crowd < static_cast<int>(cams.size())) {
                const auto& wide = cams[0];
                const auto& cam = cams[crowd];
                const auto [fx, fy] = front(wide);
                const float dx = cam[0] - wide[0], dy = cam[1] - wide[1];
                const float f = wide_f + dx * fx + dy * fy, r = wide_r + dx * fy - dy * fx;
                std::printf("crowd camera: %.2f ahead, %+.2f to the right\n", f, r);
                there = mode == "stage1" ? std::abs(f + 1.30f) < 0.05f && std::abs(r) < 0.05f : std::abs(f + 2.30f) < 0.05f && std::abs(r - 2.35f) < 0.05f;
            }
            check(there, "the crowd camera stands where it should at this stage");
            if (mode == "stage1") {
                float nearest = 99;
                for (const auto& p : g_people_at)
                    for (const auto& q : {std::array{-2540.11f, -5717.46f}, std::array{-2537.33f, -5715.52f}})
                        nearest = std::min(nearest, std::hypot(p[0] - q[0], p[1] - q[1]));
                std::printf("%zu people, the nearest %.2f m from the middle of a table\n", g_people_at.size(), nearest);
                check(g_people_at.size() >= 15 && nearest > 1.24f, "nobody stands on a table");
            }
        }
        check(g_lines > 20 && !has("could not be checked") && has(mode == "stage1" ? "cameras left out: high (switched off here)" : mode == "stage6" ? "cameras left out: left (switched off here), right (switched off here), high (switched off here)" : mode == "stage3" ? "cameras left out: high (3 hidden)" : "cameras left out: none"), "a camera behind something is left out, and no other");
        check(!has("no level place for the two"), "there is a level place for the two of you");
        check(g_badly_placed == 0, "soles on the floor, and the drummer on the stool");
        check(has("missed 0;") && has(" 5 stars"), "the song runs to its end");
        if (mode.ends_with("fixed")) // the kit of the map cannot be hidden
            check(has("the map's kit") && !g_objects.empty(), "the drummer sits at the kit that stands there");
        else if (k.i != 3 && k.i != 8 && k.i != 15) // on these three nothing small stands where the band does
            check(!g_ever_unseen.empty(), "what stood in the way was out of sight");
        std::printf("%zu things of the map out of sight\n", g_ever_unseen.size());
        check(!g_all_objects, "nobody asked for every object of the world");
        check(g_unseen.empty(), "and is back afterwards");
        check(g_music_touched == 0, "the music of the place is left as it was");
        check(g_put_away > 0 && g_weapon[1] == 0x5875B5DCu && g_weapon[2] == 0x5875B5DCu, "your weapons are put away for the show and back in your hands afterwards");
        check(g_objects == g_objects_gone && g_objects.size() >= 5 && g_deleted == g_arrived, "props and people came and went");
        check(g_arrived.size() >= 8, "there is a crowd");
        int held = 0;
        for (const auto& l : g_logs) {
            double cm = 99;
            int deg = 99;
            if (const auto at = l.find(" cm and "); at != std::string::npos && std::sscanf(l.c_str() + l.rfind(' ', at - 1), "%lf cm and %d", &cm, &deg) == 2)
                held += cm < 1.0 && deg < 2;
        }
        check(held == 4, "guitar, bass and sticks sit where they should");
        const V3 e = g_things[1].pos;
        std::printf("you end %.3f %.3f %.3f from that place\n", e[0] - k.x, e[1] - k.y, e[2] - k.z - 1);
        check(std::hypot(e[0] - k.x, e[1] - k.y) < 0.02 && std::abs(e[2] - k.z - 1) < 0.1, "you are back where you stood on that stage");
        std::printf("%s\n", bad ? "FAILED" : "all passed");
        return bad ? 1 : 0;
    }
    if (asked == "bare") { // somebody new, whose game file cannot be found
        const auto has = [&](const char* w) { return std::any_of(g_logs.begin(), g_logs.end(), [&](const std::string& l) { return l.find(w) != std::string::npos; }); };
        check(g_most_blips >= 8 && g_short_blips.size() == g_most_blips, "a new player has every stage on the map");
        check(has("the song page is open") && has("the song page closed"), "the song page opens, and closes again");
        check(has("radio songs: missing, 0 of 523 (file)"), "the songs are missing");
        check(!has("playing on the map's stage") && !has("loaded ") && !has("the page plays a taste"), "and nothing plays in their place");
        check(!has("ERROR") && g_fonts > 0, "the page was drawn");
        std::printf("%s\n", bad ? "FAILED" : "all passed");
        return bad ? 1 : 0;
    }
    if (mode == "page") {
        const auto has = [&](const char* w) { return std::any_of(g_logs.begin(), g_logs.end(), [&](const std::string& l) { return l.find(w) != std::string::npos; }); };
        check(!early_prompt, "no prompt while you only stand there, look away, or look at somebody in front of the stage");
        check(has("the game's own prompt is up"), "the game's prompt comes when you walk up to a stage, also with a drink");
        check(!g_drink || (has("the game's prompt is off, hands full") && has("the game's prompt is on, hands full (after allowing its kind)")), "with a drink the game's prompt is kept on");
        check(has("the song page closed"), "it opens the song page");
        check(has("the floating microphone is there"), "a microphone floats over the stage");
        check(g_drink || (has("the camera turned towards the stage") && std::abs(double(g_turned)) < 0.2), "holding L2 turns the camera to the stage");
        check(g_turns_wrong == 0, "the camera is left alone when you look elsewhere or at somebody");
        std::printf("      camera: asked %d times, from 23 to %.0f degrees beside the stage\n", int(g_turns_asked), std::abs(double(g_turned)) * 57.3);
        check(!has("how to focus"), "no hint box at the top left");
        check(has("Test Track, Hard"), "the song and difficulty chosen there are played");
        check(has("playing on the map's stage"), "on that stage");
        check(has("missed 0;") && has(" 5 stars"), "the song runs to its end");
        check(has("the prompt was pressed; seen by the button being down"), "a press is seen although its one frame was missed");
        check(has("the page plays a taste of"), "the page plays a taste of the song");
        check(has("radio songs: ready, 523 of 523") && has("loaded radio:radio_"), "the radio's songs come out of the game's own file");
        check(!has("ERROR while drawing") && g_fonts > 0, "the page and the results were drawn, big letters in our own font");
        check(g_most_blips >= 8 && g_short_blips.size() == g_most_blips, "every stage is on the map from the start, each short range");
        check(g_music_touched == 0, "the music of the place is left as it was");
        check(g_put_away > 0 && g_weapon[1] == 0x5875B5DCu && g_weapon[2] == 0x5875B5DCu, "your weapons are put away for the show and back in your hands afterwards");
        std::printf("%s\n", bad ? "FAILED" : "all passed");
        return bad ? 1 : 0;
    }
    if (mode == "retour") {
        const auto has = [&](const char* w) { return std::any_of(g_logs.begin(), g_logs.end(), [&](const std::string& l) { return l.find(w) != std::string::npos; }); };
        check(has("places to see: 8 10 16"), "only the three that were missed");
        check(has("KEPT stage 8 ") && has("tour: skipped Downtown arena") && has("KEPT stage 16 "), "each could be judged, the one far above the ground too");
        check(has("2 kept this time, 0 places not seen yet"), "nothing is left");
        const V3 e = g_things[1].pos;
        check(std::hypot(e[0] - 100, e[1] - 200) < 0.01 && std::abs(e[2] - 30) < 0.01, "you are back where you were");
        std::printf("%s\n", bad ? "FAILED" : "all passed");
        return bad ? 1 : 0;
    }
    if (mode == "tour") {
        const auto has = [&](const char* w) { return std::any_of(g_logs.begin(), g_logs.end(), [&](const std::string& l) { return l.find(w) != std::string::npos; }); };
        check(has("KEPT stage 1 Key Lento, west side") && has("survey 1 f+12"), "the first place was kept, with a survey");
        check(has("tour: skipped Key Lento, by the Marina Club"), "the second was skipped");
        check(has("1 kept this time, 13 places not seen yet"), "the tour ends when asked, and knows what is left");
        check(has("icon on the map for Key Lento, west side: made"), "an icon on the map");
        const V3 e = g_things[1].pos;
        check(std::hypot(e[0] - 100, e[1] - 200) < 0.01 && std::abs(e[2] - 30) < 0.01, "you are back where you were");
        std::printf("at most %d draw calls\n", max_ops);
        check(max_ops > 25, "the menu was drawn");
        std::printf("%s\n", bad ? "FAILED" : "all passed");
        return bad ? 1 : 0;
    }
    if (mode == "stop" || mode == "break" || mode == "knocked" || mode == "radio")
            check(last_ops == 0, "nothing is left on the screen afterwards");
        else
            check(last_ops > 0 || mode == "watch", "the results are still drawn afterwards");
    std::printf("%d pictures, at most %d draw calls in one\n", drawn.load(), max_ops);
    std::printf("at most %d pictures from files in one frame of the song\n", g_most_files);
    check(asked == "break" || g_most_files <= 4, "the effects on the road read no files");
    const auto last_arg = [&](const char* name, const char* filter = "") {
        std::string r;
        for (const auto& s : g_last_args)
            if (s.starts_with(std::string(name) + ":" + filter))
                r = s;
        return r;
    };
    check(last_arg("PLAYER::SET_PLAYER_CONTROL") == "PLAYER::SET_PLAYER_CONTROL:0,1,0,", "player control was given back");
    check(g_blocked.count(0xD9D0E1C0) && g_blocked.count(0x4CF871D0) && g_blocked.size() > 120, "the game's actions were blocked");
    std::printf("%zu actions blocked, %.0f times each over %d ticks\n", g_blocked.size(),
                double(g_calls["PAD::DISABLE_CONTROL_ACTION"]) / std::max<size_t>(1, g_blocked.size()), ticks);
    if (song) {
        const auto has = [&](const char* w) {
            return std::any_of(g_logs.begin(), g_logs.end(), [&](const std::string& l) { return l.find(w) != std::string::npos; });
        };
        std::map<std::string, int> plays, stops;
        double fastest = 0;
        const std::string me = "0100000000000000", mate = "0200000000000000";
        for (size_t i = 0; i < g_pose.size(); ++i) {
            const auto& p = g_pose[i];
            const auto at = p.find("\"ped\":\"");
            const std::string ped = at == std::string::npos ? "" : p.substr(at + 7, 16);
            if (const auto r = p.find("\"rate\":\""); r != std::string::npos)
                fastest = std::max(fastest, std::atof(p.c_str() + r + 8));
            stops[ped] += p.find("\"stop\"") != std::string::npos;
            if (p.find("\"play\"") == std::string::npos)
                continue;
            const auto cl = p.find("\"clip\":\"") + 8;
            const std::string clip = p.substr(cl, p.find('"', cl) - cl);
            if (!clip.starts_with("fest-now-") && !fs::exists(bin / "scripts" / "vi_emotes" / "poses" / (clip + ".vian"))) {
                std::printf("NO SUCH CLIP: %s\n", clip.c_str());
                ++bad;
            }
            const bool loose = clip.ends_with("-miss") || clip.ends_with("-win") || clip.ends_with("-lose") || clip.ends_with("-ready");
            plays[ped] += !loose; // while the stage is put up and after the song they need not be in time
            if (loose)
                continue;
        }
        // you, your partner, two at the back, and those who clap
        const size_t busy = 2u + 2 + 1; // nearly all of the crowd cheers
        check(plays.size() >= busy, "everyone plays");
        check(g_badly_placed == 0, "soles on the floor, and the drummer on the stool");
        std::printf("%zu people in movement at once\n", g_most_posed);
        check(g_most_posed >= busy, "everyone moves at the same time");
        check(fastest == 0, "the movements keep their own natural speed");
        check(g_no_clip == 0, "the song's own clips are there when they are asked for");
        for (const auto& [ped, on] : g_face)
            std::printf("face of %llu: %s\n", ped, on ? "STILL OURS" : "its own");
        check(g_face.size() >= 2 && std::none_of(g_face.begin(), g_face.end(), [](const auto& f) { return f.second; }), "the band has faces, and you get your own back");
        if (g_alone) { // from here on as if they were not there
            check(has(g_solo ? "your partner is out of sight" : "your partner is somewhere else"), "a partner who is not with you does not play");
            for (const auto& l : g_done_to_partner)
                std::printf("DONE TO YOUR PARTNER: %s\n", l.c_str());
            check(g_done_to_partner.empty() && g_things[2].pos == partner_was, "nothing at all was done to your partner");
            g_partner = false;
        }
        check(!g_copied, "nobody looks like your partner");
        check(!g_forced, "nobody is called into the world");
        check(plays[me] > 0 && (!g_partner || plays[me] == plays[mate]), "both in front always change together");
        if (!g_partner)
            plays.erase(mate);
        check(std::all_of(plays.begin(), plays.end(), [&](const auto& p) { return stops[p.first] == 1; }), "everyone was let go once");
        // Where they were on stage: the last place before they were put back
        const auto places = [&](const char* id) {
            std::vector<V3> v;
            for (const auto& l : g_last_args)
                if (l.starts_with(std::string("ENTITY::SET_ENTITY_COORDS_NO_OFFSET:") + id)) {
                    uint64_t c[4];
                    std::sscanf(l.c_str() + 36, "%llu,%llu,%llu,%llu", &c[0], &c[1], &c[2], &c[3]);
                    v.push_back({cell_f(c[2]), cell_f(c[2], 1), cell_f(c[3])});
                }
            return v;
        };
        const auto mine = places("1,"), theirs = places("2,");
        const bool flat = mode != "knocked";
        check(mine.size() >= 1 && std::abs(mine[0][2] - (flat ? 30.52 - 0.10 + 0.09 : 30)) < 0.6 && (!flat || mine[0][2] > 30.3), "you stand on the deck, or on the ground where there is no room");
        const V3 end = g_things[1].pos;
        check(mode == "knocked" || (std::abs(end[0] - 100) < 0.01 && std::abs(end[1] - 200) < 0.01 && std::abs(end[2] - 30) < 0.01), "you are back where you were");
        if (g_partner) {
            const V3 p = g_things[2].pos;
            std::printf("partner on stage %.1f m to your right, afterwards at %.1f %.1f %.1f\n", theirs[0][0] - mine[0][0], p[0], p[1], p[2]);
            check(std::abs(theirs[0][0] - mine[0][0] - 2.6) < 0.01 && std::abs(theirs[0][2] - mine[0][2]) < 0.1 + 3 * g_slope, "your partner stands beside you");
            check(std::abs(p[0] - partner_was[0]) < 0.01 && std::abs(p[1] - partner_was[1]) < 0.01 && std::abs(p[2] - partner_was[2]) < 0.01, "your partner is back where they were");
        }
        std::printf("props: %d asked, %zu came, %zu deleted, %d lights drawn\n", g_objects_asked, g_objects.size(), g_objects_gone.size(), g_lights);
        check(g_objects.size() >= (flat ? 23u : 21u) && g_objects == g_objects_gone, "the stage came and went");
        if (mode != "stop")
            check(g_lights > 500, "the lights are on");
        // The guitar in the player's hands, seen from the guitar: x across, y thickness, z along the neck
        double hands = 9;
        int decks = 0;
        std::set<int> tops;
        for (const auto& [id, t] : g_things) {
            if (t.on == 1) {
                const Pose3 g = frame_of(id), p = frame_of(1);
                const V3 l = g.local(p.at(bone_of(1, g_bone_ids[5]))), r = g.local(p.at(bone_of(1, g_bone_ids[6])));
                std::printf("seen from the guitar: left hand %.3f %.3f %.3f, right hand %.3f %.3f %.3f\n", l[0], l[1], l[2], r[0], r[1], r[2]);
                hands = std::max({std::abs(l[0] - .091), std::abs(l[1] - .032), std::abs(l[2] - .151), std::abs(r[0] + .082), std::abs(r[1] + .095), std::abs(r[2] + .235)});
            }
            if (t.model == 0xE1AECC0D44E2ED40ull) {
                ++decks;
                tops.insert(int(std::lround(t.pos[2] * 100)));
            }
        }
        check(hands < 0.03, "both hands are where they belong on the guitar");
        check(decks == (flat ? 2 : 0) && tops.size() <= 1, "the deck lies level");
        int held = 0;
        for (const auto& l : g_logs) {
            double cm = 99;
            int deg = 99;
            if (const auto at = l.find(" cm and "); at != std::string::npos && std::sscanf(l.c_str() + l.rfind(' ', at - 1), "%lf cm and %d", &cm, &deg) == 2)
                held += cm < 1.0 && deg < 2;
        }
        check(held == 4, "guitar, bass and sticks sit where they should");
        check(last_arg("ENTITY::FREEZE_ENTITY_POSITION", "1,") == "ENTITY::FREEZE_ENTITY_POSITION:1,7,0,", "you can move again");
        if (g_partner)
            check(last_arg("ENTITY::FREEZE_ENTITY_POSITION", "2,") == "ENTITY::FREEZE_ENTITY_POSITION:2,9,0,", "the partner was let go");
        std::printf("camera at %.2f %.2f %.2f, pitch %.2f yaw %.2f\n", g_cam[0], g_cam[1], g_cam[2], g_cam[4], g_cam[6]);
        check(!flat || std::abs(g_cam[0] - 101.3f) < 0.01f && std::abs(g_cam[1] - 207.75f) < 0.01f &&
                  std::abs(std::abs(g_cam[6]) - 3.14159f) < 0.01f, "the camera stands behind the crowd and looks at the stage");
        int off_line = 0, during = 0;
        for (const auto& [at, on] : g_cuts)
            if (at > 0) {
                ++during;
                const double b = (at + 0.104 - first_beat) / bar, late = (b - std::round(b)) * bar * 1000.0;
                off_line += !(late > -3 && late < 55);
                if (on != 1)
                    ++off_line;
            }
        std::printf("%zu cameras, %d cuts, %d of them not on a bar line\n", g_cams.size(), during, off_line);
        // A fade from one movement into another can show a body jumping, so nobody may be seen in one: every change comes at once,
        // with a cut or while the curtain is still down.
        double began = 1e9;
        for (const double t : g_pose_at)
            if (t > -900)
                began = std::min(began, t);
        int seen = 0, hidden = 0;
        for (size_t i = 0; i < g_pose.size(); ++i) {
            const auto& p = g_pose[i];
            if (g_pose_at[i] < -900 || p.find("\"cmd\":\"play\"") == std::string::npos || p.find("-clap") != std::string::npos)
                continue;
            const bool at_once = p.find("\"blend\":\"0.05\"") != std::string::npos;
            const bool cut = std::any_of(g_cuts.begin(), g_cuts.end(), [&](const auto& c) { return std::abs(c.first - g_pose_at[i]) < 0.05; });
            const bool behind = at_once && g_pose_at[i] < began + 0.1; // the curtain is still down
            if (at_once && (cut || behind))
                ++hidden;
            else
                ++seen, std::printf("SEEN CHANGING at %.2f: %s\n", g_pose_at[i], p.c_str());
        }
        std::printf("%d changes of movement in the song, %d of them in view\n", hidden + seen, seen);
        check(seen == 0, "nobody is seen changing from one movement to another");
        // The end goes back to the wide shot
        check(g_lines > 20 && has("cameras left out: none"), "no camera is left out without a reason");
        check(!g_nude && has("not copied, naked: a_f_o_aa_nudist_nude_mixed_mid_00"), "nobody naked in the crowd or the band");
        check(g_swim_band == 0 && g_swim_crowd > 0, "swimwear in the crowd, not in the band");
        check(g_cams.size() == 8u && during >= int(mode != "stop" && mode != "knocked") && off_line <= (asked == "pause" || asked == "break" ? 5 : 1), "cameras cut on the bar lines, and when our menu opens and closes");
        check(g_cams_gone.size() == g_cams.size() && g_cams_on.empty(), "every camera was put away");
        std::printf("crowd: %d asked, %zu came, %zu deleted\n", g_asked, g_arrived.size(), g_deleted.size());
        if (!g_partner)
            check(g_bass.size() == 1 && has("somebody else takes the bass"), "a local took the bass");
        check(g_asked == (g_partner ? 17 : 19) && g_arrived.size() >= 15, "band and crowd came, all but the one that failed");
        check(g_deleted == g_arrived, "all of them were deleted again, nobody else");
        check(asked == "song" || asked == "clean" || (!g_touched.count(22)), "people beside the stage were left alone");
        for (const char* id : {"20,", "21,"}) {
            const auto arg = [&](const char* name) { const std::string l = last_arg(name, id); return l.empty() ? -1 : l[l.find(',', l.find(',') + 1) + 1] - '0'; };
            const bool was = id[1] == '1' || (mode != "knocked" && mode != "stop") || g_touched.count(20);
            check(!was || (g_touched.count(std::atoi(id)) && arg("ENTITY::SET_ENTITY_VISIBLE") == 1 && arg("ENTITY::SET_ENTITY_COLLISION") == 1 && arg("ENTITY::FREEZE_ENTITY_POSITION") == 0),
                  id[1] == '1' ? "who sat where the stage came is back afterwards" : "who walked onto the stage is back afterwards");
        }
        check(last_arg("AUDIO::STOP_PED_SPEAKING", "1,").ends_with(",0,") && (!g_partner || last_arg("AUDIO::STOP_PED_SPEAKING", "2,").ends_with(",0,")), "you two have your voices back");
        check((!g_partner || (g_aside_wrong == 0 && g_aside_ever)) && !g_aside["INTERACTION"] && !g_aside["TARGETING"], "no holding hands on stage, and everything as before afterwards");
        if (g_partner && mode != "stop")
            check(g_cut_short > 0, "talk during the song was cut short");
        if (mode == "song") {
            check(has("stumble") && has("ms after the beginning of their clips"), "the band has this song's own movements");
            check(has("missed 14;"), "14 misses counted");
            check(g_notes_past > 10, "a missed note falls off its button");
        } else if (mode == "radio") {
            check(has("song: Circoloco Records Radio: Bickering (Max Dean Remix) - Black Loun") && has("missed 0 so far"), "the song chosen in the menu plays, and its notes can be hit");
            check(g_previewed, "the menu plays a taste of the song");
            check(has("overdrive with") && has("overdrive ended"), "the overdrive starts and ends");
            check(g_fx_made >= 2 && g_fx_made % 2 == 0 && has("anm_fire_dj_pyro started"), "two fountains at the start of an overdrive");
        } else if (mode == "watch") {
            check(has("Watch,") && has("layout 2") && has("missed 0;") && has(" 5 stars"), "the band plays by itself");
        } else if (mode == "stop") {
            check(has("Stopped."), "the key stops the song");
            if (asked == "break")
                check(break_silent > 0 && break_right == 3 && has("the menu: resume") && has("the menu: restart") && has("the menu: quit"), "the menu in the song: silence, resume, start over, leave");
        } else if (mode == "knocked") {
            check(has("knocked down, so the song stopped"), "a knock ends the song");
        } else {
            check(has("missed 0;") && has(" 5 stars"), "a clean run gets 5 stars");
            std::printf("notes: %d pictures waiting on the button, %d past it\n", g_notes_wait.load(), g_notes_past.load());
            check(g_notes_wait > 100 && (mode == "freeze" || mode == "pause" || g_notes_past * 20 < g_notes_wait), "a note waits on its button until the press shows");
        }
        int fitted = 0;
        for (const auto& s : g_logs) {
            double a = 99, b = 99, c = 99;
            if (const auto at = s.find("the hands are "); at != std::string::npos && s.find(", playing: ") == std::string::npos && std::sscanf(s.c_str() + at, "the hands are %lf cm right, %lf ahead, %lf up", &a, &b, &c) == 3)
                fitted += std::max({std::abs(a), std::abs(b), std::abs(c)}) < 9;
        }
        check(fitted == 2, "keyboard and drums were moved to the hands");
        check(mode != "song" || (has("-keys, playing: the hands are ") && has("-keys: moves ") && has("-drums: moves ")), "the keyboard and the drums go to where the hands are while playing");
        check(g_fx.empty() && (mode == "stop" || mode == "knocked" || g_fx_made > 0), "sparks and flames were put out");
        if (guitar) {
            check(has("layout 4") && has("layout 4 with strumming") == (asked == "strum"), "the guitar was kept as the controller");
            check(!has("the menu: "), "the strum bar held down does not open the menu");
            check(has("overdrive with"), asked == "strum" ? "the tilt starts the overdrive" : "the orange fret starts the overdrive");
            check(asked != "strum" || (has("[guitar test]") && !has("[guitar test] FAIL")), "what a strum plays, case by case");
            check(has("guitar: 0 wrong strums") || asked != "strum", "no strum was taken for a wrong one");
        }
        if (mode == "song" || mode == "clean")
            check(has("12 cheer, 1 clap instead"), "nearly everyone cheers; who cannot claps along");
        if (mode == "pause") {
            check(quiet_pauses == 4, "silence while the game is paused");
            check(g_ghosts == 0, "nothing of ours is drawn over the pause menu");
            check(rewinds == 4 && has("the game stood still") && has("VI Emotes' watcher") && has("the pause flag") && has("the game's timer"), "all four pauses were noticed, and the song went on from two seconds before");
        }
        if (mode == "freeze")
{
            check(has("the game stood still"), "the song waited for the game");
            std::printf("      a hiccup of about 0.4 s: the song went on by %.2f s; display there %g times, gone %g\n", g_hiccup[0], g_hiccup[3], g_hiccup[2]);
            check(g_hiccup[0] > 0.3 && g_hiccup[2] == 0 && g_hiccup[3] > 20, "over a short hiccup the song and the display go on");
            check(std::count_if(g_logs.begin(), g_logs.end(), [](const std::string& l) { return l.find("the game stood still") != std::string::npos; }) == 1, "and it is not taken for a pause");
        }
    }
    check(g_fonts > 0 && g_fonts_late == 0, "no new letters are made while a song plays");
    std::printf(bad ? "%d FAILED\n" : "all passed\n", bad);
    return bad ? 1 : 0;
}
