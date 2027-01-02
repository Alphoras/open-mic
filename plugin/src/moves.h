#pragma once
// Puts the band's movements for one song together: one clip a person, as long as the song and in time with it.
//
// clips/make_moves.py makes the pieces (scripts/festival/moves/<who>.moves): four bars each, counted in beats. Here they are laid one after
// the other at the song's tempo, calm or wild by how loud the song is just there, and the guitar's strokes go on the song's own notes.
// The clips are written beside VI Emotes' own, as fest-now-<name>-<who>.vian. Every set gets a new name: VI Emotes keeps what it has read.

#include "audio_engine.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <random>
#include <string>
#include <vector>

namespace festival::moves {

inline constexpr int kBones = 66;
inline constexpr double kFps = 30.0, kPi = 3.14159265358979323846;
enum : int { Spine6 = 8, Neck0 = 9, Neck2 = 10, Head = 11, RUpper = 40, RHand = 42 }; // as make_clips.py lists the bones

struct Quat {
    float x = 0, y = 0, z = 0, w = 1;
    Quat operator*(const Quat& b) const
    {
        return {w * b.x + x * b.w + y * b.z - z * b.y, w * b.y - x * b.z + y * b.w + z * b.x, w * b.z + x * b.y - y * b.x + z * b.w, w * b.w - x * b.x - y * b.y - z * b.z};
    }
    float dot(const Quat& b) const { return x * b.x + y * b.y + z * b.z + w * b.w; }
    void add(const Quat& b, float k)
    {
        x += b.x * k, y += b.y * k, z += b.z * k, w += b.w * k;
    }
    Quat unit() const
    {
        const float l = std::sqrt(dot(*this));
        return l > 1e-9f ? Quat{x / l, y / l, z / l, w / l} : Quat{};
    }
};
inline Quat turn_x(double degrees) { const double a = degrees * kPi / 360; return {static_cast<float>(std::sin(a)), 0, 0, static_cast<float>(std::cos(a))}; }
inline Quat turn_z(double radians) { return {0, 0, static_cast<float>(std::sin(radians / 2)), static_cast<float>(std::cos(radians / 2))}; }
// From a to b, the short way
inline Quat mix(const Quat& a, const Quat& b, float t)
{
    Quat q{a.x * (1 - t), a.y * (1 - t), a.z * (1 - t), a.w * (1 - t)};
    q.add(b, a.dot(b) < 0 ? -t : t);
    return q.unit();
}
inline double smooth(double x)
{
    x = std::clamp(x, 0.0, 1.0);
    return x * x * (3 - 2 * x);
}

struct Piece {
    float bpm = 0;
    int energy = 0, from = 0, to = 0, moving = 0;
    uint32_t count = 0;
    std::array<uint8_t, kBones> still{};
    std::array<Quat, kBones> rest{};
    std::vector<int> slot;      // bone -> place among the moving ones, or -1
    const int16_t* root = nullptr; // count x 3, tenths of a millimetre
    const int16_t* turns = nullptr; // count x moving x 4
    const int16_t* arm = nullptr;   // count x grid x 3 x 4: the picking arm
};
struct Library {
    std::vector<char> bytes;
    uint32_t samples = 0, beats = 0, tail = 0, grid = 0;
    std::string head;
    std::array<int32_t, kBones> parent{};
    std::vector<Piece> pieces;
};

inline std::shared_ptr<Library> read_library(const std::filesystem::path& path)
{
    auto lib = std::make_shared<Library>();
    std::ifstream f(path, std::ios::binary);
    lib->bytes.assign(std::istreambuf_iterator<char>(f), {});
    const auto& b = lib->bytes;
    size_t at = 0;
    const auto take = [&](void* to, size_t n) {
        if (at + n > b.size())
            throw std::runtime_error(path.filename().string() + " is damaged");
        std::memcpy(to, b.data() + at, n);
        at += n;
    };
    const auto shorts = [&](size_t n) { // they lie at even places
        if (at + n * 2 > b.size())
            throw std::runtime_error(path.filename().string() + " is damaged");
        const auto* p = reinterpret_cast<const int16_t*>(b.data() + at);
        at += n * 2;
        return p;
    };
    char magic[4]{};
    uint32_t version = 0, count = 0, head = 0;
    if (b.empty())
        throw std::runtime_error(path.filename().string() + " is missing");
    take(magic, 4), take(&version, 4);
    if (std::memcmp(magic, "OMMV", 4) != 0 || version != 1)
        throw std::runtime_error(path.filename().string() + " is not one of ours");
    take(&lib->samples, 4), take(&lib->beats, 4), take(&lib->tail, 4), take(&count, 4), take(&lib->grid, 4), take(&head, 4);
    if (!lib->samples || !lib->beats || !lib->tail || !count || count > 1000 || head < 16 || head > 100000 || (lib->grid != 0 && lib->grid != 20))
        throw std::runtime_error(path.filename().string() + " is damaged");
    lib->head.resize(head);
    take(lib->head.data(), head);
    take(lib->parent.data(), sizeof(lib->parent));
    for (int i = 0; i < kBones; ++i)
        if (lib->parent[i] >= i)
            throw std::runtime_error(path.filename().string() + " is damaged");
    for (uint32_t n = 0; n < count; ++n) {
        Piece p;
        uint8_t four[4]{};
        char pad[2];
        take(&p.bpm, 4), take(four, 4), take(&p.count, 4), take(p.still.data(), kBones), take(pad, 2);
        p.energy = four[0], p.from = four[1], p.to = four[2], p.moving = four[3];
        if (p.count != (lib->beats + lib->tail) * lib->samples || !(p.bpm > 30 && p.bpm < 300))
            throw std::runtime_error(path.filename().string() + " is damaged");
        const int16_t* first = shorts(kBones * 4);
        int slots = 0;
        for (int i = 0; i < kBones; ++i) {
            p.rest[i] = Quat{first[i * 4] / 32767.f, first[i * 4 + 1] / 32767.f, first[i * 4 + 2] / 32767.f, first[i * 4 + 3] / 32767.f}.unit();
            p.slot.push_back(p.still[i] ? -1 : slots++);
        }
        if (slots != p.moving)
            throw std::runtime_error(path.filename().string() + " is damaged");
        p.root = shorts(static_cast<size_t>(p.count) * 3);
        p.turns = shorts(static_cast<size_t>(p.count) * p.moving * 4);
        if (lib->grid)
            p.arm = shorts(static_cast<size_t>(p.count) * lib->grid * 12);
        lib->pieces.push_back(std::move(p));
    }
    return lib;
}

struct Note {
    int at = 0;      // sixteenths from the first beat
    double held = 0; // beats
};
struct Request {
    std::vector<std::string> who;
    double bpm = 120, first_beat = 0, from = 0, to = 0; // seconds into the song: where the clips begin and end
    std::vector<Note> notes;                          // what the guitar plays
    std::string seed;
};

// How loud each bar is, 0..1 or so: 1 is as loud as the loud parts of this song
inline std::vector<double> loud_bars(const Song* song, const Request& r)
{
    const double bar = 240 / r.bpm;
    const int n = std::max(1, static_cast<int>(std::ceil((r.to - r.first_beat) / bar)));
    std::vector<double> e(n, 0.0);
    if (!song || song->pcm.empty())
        return std::vector<double>(n, 0.8);
    for (int i = 0; i < n; ++i) {
        const auto a = std::clamp<int64_t>(static_cast<int64_t>((r.first_beat + i * bar) * kRate), 0, song->frames()), b = std::clamp<int64_t>(static_cast<int64_t>((r.first_beat + (i + 1) * bar) * kRate), 0, song->frames());
        double sum = 0;
        size_t used = 0;
        for (int64_t k = a; k < b; k += 7, ++used)
            sum += static_cast<double>(song->pcm[k * 2]) * song->pcm[k * 2];
        e[i] = used ? std::sqrt(sum / used) : 0;
    }
    auto sorted = e;
    std::sort(sorted.begin(), sorted.end());
    const double high = sorted[static_cast<size_t>((sorted.size() - 1) * 0.85)];
    for (double& v : e)
        v = high > 1e-6 ? std::min(v / high, 1.1) : 0.0;
    return e;
}

struct Stroke {
    double t = 0;          // seconds from the first beat
    int way = 1;           // 1 down, -1 up
    double hard = 0, held = 0;
};
class Chance { // the same on every PC
public:
    explicit Chance(const std::string& s)
    {
        uint32_t h = 2166136261u;
        for (const unsigned char c : s)
            h = (h ^ c) * 16777619u;
        g_.seed(h);
    }
    double real(double a, double b) { return a + (b - a) * (g_() / 4294967296.0); }
    int whole(int n) { return static_cast<int>(g_() % static_cast<uint32_t>(n)); }

private:
    std::mt19937 g_;
};

// The picking hand's way through the song. Where nothing is played it passes over the strings; where a note rings it stays away and comes back in time.
inline std::vector<Stroke> strokes(const Request& r)
{
    const double beat = 60 / r.bpm;
    std::map<int, double> at;
    for (const Note& n : r.notes)
        at[n.at] = std::max(at[n.at], n.held);
    Chance g(r.seed + "-strokes");
    std::vector<Stroke> S, out;
    for (const auto& [k, held] : at) {
        const int q = ((k % 4) + 4) % 4, bar = ((k % 16) + 16) % 16;
        const bool fast = at.count(k - q + 1) || at.count(k - q + 3);
        const int way = fast ? (k % 2 == 0 ? 1 : -1) : q == 0 ? 1 : -1;
        const double hard = (bar == 0 ? 1.0 : bar % 8 == 4 ? .88 : q == 0 ? .78 : .62) * g.real(.88, 1.08);
        S.push_back({k * beat / 4, way, std::min(hard + (held > 0 ? .12 : 0), 1.1), held * beat});
    }
    for (size_t i = 0; i < S.size(); ++i) {
        out.push_back(S[i]);
        if (i + 1 == S.size())
            break;
        const Stroke &a = S[i], &b = S[i + 1];
        const double gap = b.t - a.t;
        if (a.held > beat * .9 || gap > beat * 2.1)
            continue;
        const int m = static_cast<int>(std::lround(gap / beat * 2));
        int w = a.way;
        for (int j = 1; j < m; ++j)
            out.push_back({a.t + gap * j / m, w = -w, 0, 0});
        if (w == b.way) // twice the same way: back over the strings in between
            out.push_back({(out.back().t + b.t) / 2, -w, 0, 0});
    }
    return out;
}

struct Pick {
    double x = 0, up = 0; // across the strings (-1 above, 1 below, 0 exactly on a stroke), and how far off them (0..1)
};
inline double turn_round(double u, double gap) // half a stroke, from the strings to where it turns round: quick over the strings, slow at the end
{
    const double a = std::sin(kPi / 2 * std::clamp(u, 0.0, 1.0)), k = .25 + .75 * std::clamp((gap - .18) / .15, 0.0, 1.0);
    return a * (1 - k) + std::sin(kPi / 2 * a) * k;
}
inline Pick pick_at(const std::vector<Stroke>& S, double t)
{
    const auto next = std::lower_bound(S.begin(), S.end(), t, [](const Stroke& s, double v) { return s.t < v; });
    const Stroke* a = next == S.begin() ? nullptr : &*(next - 1);
    const Stroke* b = next == S.end() ? nullptr : &*next;
    const auto size = [](const Stroke& s, double gap) { return (s.hard > 0 ? .34 + .66 * std::min(s.hard, 1.1) : .50) * std::min(1.0, .45 + gap / .36); };
    if (!a && !b)
        return {-.5, 1};
    if (!a) {
        const double d = b->t - t;
        return {-b->way * size(*b, 1) * std::sin(kPi / 2 * std::min(d / .16, 1.0)), smooth(d / .25) * .7};
    }
    if (!b) {
        const double u = t - a->t;
        return {a->way * size(*a, 1) * std::sin(kPi / 2 * std::min(u / .17, 1.0)), smooth(u / .3)};
    }
    const double gap = b->t - a->t, end = a->way * size(*a, gap), go = -b->way * size(*b, gap), half = std::min(gap / 2, .17), u = t - a->t, d = b->t - t;
    if (gap <= .36) { // straight on into the next one
        const double w = gap > half * 1.1 ? smooth((u - half * .55) / (gap - half * 1.1)) : (u > gap / 2 ? 1.0 : 0.0), s = smooth(u / gap);
        return {end * turn_round(2 * u / gap, gap) * (1 - w) + go * turn_round(2 * d / gap, gap) * w,
                (a->hard == 0 ? 1 - s : 0) + (b->hard == 0 ? s : 0) + (a->hard + b->hard > 0 ? .22 * std::sin(kPi * u / gap) : 0)};
    }
    const double w = smooth((d - half) / std::max(std::min(gap - 2 * half, .42), .05));
    const double out = end * std::sin(kPi / 2 * std::min(u / half, 1.0)) * (1 + (gap > .8 ? .25 * smooth(u / .5) : 0)), back = go * std::sin(kPi / 2 * std::min(d / half, 1.0));
    return {out * w + back * (1 - w), smooth((u - .06) / .22) * smooth((d - .05) / .20)};
}

struct Look {
    double at = 0, yaw = 0, pitch = 0, much = 0; // seconds; degrees to the left and down; how much of it
};
// Where somebody looks through the song: at the hands, a mate, the crowd, up; in between the head goes as the captured one did
inline std::vector<Look> looks(const std::string& role, const std::vector<double>& loud, double from, double to, double beat, Chance& g)
{
    struct Place { double yaw, pitch, much, calm, wild; };
    static const std::map<std::string, std::vector<Place>> all = {
        {"guitar", {{24, 22, .8, 4, 2}, {-42, 4, .75, 2, 2}, {-14, -2, .6, 2, 3}, {12, -3, .6, 2, 2}, {4, -14, .8, 1, 2}, {-10, 30, .6, 1, 2}}},
        {"bass", {{24, 20, .8, 3, 2}, {42, 4, .75, 2, 2}, {14, -2, .6, 2, 3}, {-12, -3, .6, 2, 2}, {0, -12, .7, 1, 2}, {-36, 0, .6, 1, 1}}},
        {"drums", {{26, 8, .6, 2, 2}, {-26, 8, .6, 2, 2}, {0, -4, .6, 2, 3}, {-55, 2, .5, 1, 1}}},
        {"keys", {{45, 2, .6, 2, 2}, {0, -4, .6, 2, 3}, {20, 0, .6, 1, 2}}}};
    std::vector<Look> out{{from - 99, 0, 0, 0}};
    const auto places = all.find(role);
    if (places == all.end())
        return out;
    int last = -1;
    for (double t = from + g.real(2, 7) * beat; t < to;) {
        const double e = loud[std::clamp<size_t>(static_cast<size_t>(std::max(t, 0.0) / (4 * beat)), 0, loud.size() - 1)];
        double sum = 0;
        const auto weight = [&](size_t i) { const Place& p = places->second[i]; return static_cast<int>(i) == last ? 0.0 : p.calm * (1 - std::min(e, 1.0)) + p.wild * std::min(e, 1.0); };
        for (size_t i = 0; i < places->second.size(); ++i)
            sum += weight(i);
        double x = g.real(0, sum);
        size_t n = 0;
        while (n + 1 < places->second.size() && (x -= weight(n)) > 0)
            ++n;
        last = static_cast<int>(n);
        const Place& p = places->second[n];
        out.push_back({t, p.yaw + g.real(-5, 5), p.pitch + g.real(-3, 3), p.much * g.real(.85, 1.05)});
        t += std::max(g.real(3, 8) * beat, 1.3);
        if (g.real(0, 1) < .78) {
            out.push_back({t, p.yaw, p.pitch, 0});
            t += std::max(g.real(3, 12) * beat, 1.5);
        }
    }
    return out;
}

struct Body {
    std::array<float, 3> root{};
    std::array<Quat, kBones> turn{};
};

// One piece at a beat of it (0 to 18). The turns come out against the world, as a clip has them.
// `sharp`: straight from sample to sample, for drumsticks, which stop where they hit.
inline void sample(const Library& lib, const Piece& p, double beat, const Pick* pick, double way, bool sharp, Body& out)
{
    const double x = std::clamp(beat * lib.samples, 0.0, static_cast<double>(p.count - 1));
    const int i = std::min(static_cast<int>(x), static_cast<int>(p.count) - 2), last = static_cast<int>(p.count) - 1;
    const float f = static_cast<float>(x - i), f2 = f * f, f3 = f2 * f;
    const int at[4] = {std::max(i - 1, 0), i, i + 1, std::min(i + 2, last)};
    const std::array<float, 4> smoothly{-.5f * f3 + f2 - .5f * f, 1.5f * f3 - 2.5f * f2 + 1, -1.5f * f3 + 2 * f2 + .5f * f, .5f * f3 - .5f * f2}; // a smooth line through the samples
    const std::array<float, 4> k = sharp ? std::array<float, 4>{0, 1 - f, f, 0} : smoothly;
    for (int c = 0; c < 3; ++c) {
        out.root[c] = 0;
        for (int n = 0; n < 4; ++n)
            out.root[c] += k[n] * p.root[at[n] * 3 + c] / 10000.f;
    }
    const auto read = [&](const int16_t* base, size_t stride, size_t place) {
        Quat q{0, 0, 0, 0};
        for (int n = 0; n < 4; ++n) {
            const int16_t* v = base + (at[n] * stride + place) * 4;
            q.add({static_cast<float>(v[0]), static_cast<float>(v[1]), static_cast<float>(v[2]), static_cast<float>(v[3])}, k[n] / 32767.f);
        }
        return q;
    };
    for (int b = 0; b < kBones; ++b) {
        const Quat own = p.still[b] ? p.rest[b] : read(p.turns, p.moving, p.slot[b]).unit();
        if (pick && p.arm && b >= RUpper && b <= RHand) {
            const double gx = std::clamp((pick->x + 1.3) / .65, 0.0, 3.9999);
            const int cx = static_cast<int>(gx);
            const float fx = static_cast<float>(gx - cx), fu = static_cast<float>(std::clamp(pick->up, 0.0, 1.0)), fw = static_cast<float>(std::clamp((way + 1) / 2, 0.0, 1.0));
            Quat q{0, 0, 0, 0};
            for (int n = 0; n < 8; ++n) {
                const float w = (n & 4 ? fx : 1 - fx) * (n & 2 ? fu : 1 - fu) * (n & 1 ? fw : 1 - fw);
                if (w > 0)
                    q.add(read(p.arm, lib.grid * 3, static_cast<size_t>(((cx + (n >> 2)) * 4 + (n & 3)) * 3 + b - RUpper)), w);
            }
            out.turn[b] = q.unit();
        } else {
            out.turn[b] = lib.parent[b] < 0 ? own : (out.turn[lib.parent[b]] * own).unit();
        }
    }
}

// The clip for one person, ready to be written
inline std::string compose(const Library& lib, const Request& r, const std::string& who, const std::vector<double>& loud)
{
    const double beat = 60 / r.bpm;
    const std::string role = who.substr(who.find('-') + 1);
    Chance g(r.seed + "-" + who);
    const int first = static_cast<int>(std::floor((r.from - r.first_beat) / beat / lib.beats)) - 1, last = static_cast<int>(std::floor((r.to - r.first_beat) / beat / lib.beats)) + 1;
    // Which piece when: near the song's tempo, as calm or wild as the song there, the feet where the one before left them, and not one of the last three
    std::vector<int> order;
    int feet = -1;
    const auto off = [&](const Piece& p) { return std::abs(std::log(p.bpm / r.bpm)); };
    double nearest = 9;
    for (const Piece& p : lib.pieces)
        nearest = std::min(nearest, off(p));
    for (int n = first; n <= last; ++n) {
        double e = 0;
        for (int b = 0; b < 4; ++b)
            e += loud[std::clamp(n * 4 + b, 0, static_cast<int>(loud.size()) - 1)] / 4;
        const int want = n < 0 || e < .5 ? 0 : e > .95 ? 2 : 1;
        double best = -1e9;
        int choice = 0;
        for (size_t i = 0; i < lib.pieces.size(); ++i) {
            const Piece& p = lib.pieces[i];
            double v = g.real(0, 2.0) - 25 * std::max(0.0, off(p) - std::max(.11, nearest + .03)) - 2.2 * std::abs(p.energy - want);
            if (feet >= 0 && p.from != feet)
                v -= 100;
            for (size_t k = 1; k <= 3 && k <= order.size(); ++k)
                v -= order[order.size() - k] == static_cast<int>(i) ? 9.0 / k : 0;
            if (v > best)
                best = v, choice = static_cast<int>(i);
        }
        order.push_back(choice);
        feet = lib.pieces[choice].to;
    }
    const auto hits = lib.grid ? strokes(r) : std::vector<Stroke>{};
    const auto eyes = looks(role, loud, r.from - r.first_beat, r.to - r.first_beat, beat, g);
    const double nods = role == "guitar" || role == "bass" ? 1.0 : role == "drums" ? .6 : role == "keys" ? .5 : 0;
    const auto frames = static_cast<uint32_t>(std::max(2.0, std::ceil((r.to - r.from) * kFps)));
    std::string out = lib.head;
    std::memcpy(out.data() + 12, &frames, 4);
    const size_t start = out.size(), row = 3 + kBones * 4;
    out.resize(start + frames * row * 4);
    std::vector<float> line(row);
    Body a, b;
    std::array<Quat, kBones> before{};
    size_t eye = 0;
    for (uint32_t i = 0; i < frames; ++i) {
        const double t = r.from + i / kFps - r.first_beat, at = t / beat; // from the first beat on
        const int n = static_cast<int>(std::floor(at / lib.beats));
        const double u = at - n * static_cast<double>(lib.beats), fade = std::min<double>(lib.tail, 2) * .85;
        Pick pick;
        double way = 0;
        if (lib.grid) {
            pick = pick_at(hits, t);
            way = std::clamp((pick.x - pick_at(hits, t - .030).x) / .5, -1.0, 1.0);
        }
        sample(lib, lib.pieces[order[n - first]], u, &pick, way, role == "drums", a);
        if (u < fade && n > first) {
            sample(lib, lib.pieces[order[n - first - 1]], u + lib.beats, &pick, way, role == "drums", b);
            const auto w = static_cast<float>(smooth(u / fade));
            for (int c = 0; c < 3; ++c)
                a.root[c] = b.root[c] * (1 - w) + a.root[c] * w;
            for (int k = 0; k < kBones; ++k)
                a.turn[k] = mix(b.turn[k], a.turn[k], w);
        }
        // The head: somewhere to look, and a nod on the beat
        while (eye + 1 < eyes.size() && eyes[eye + 1].at <= t)
            ++eye;
        Look look = eyes[eye];
        if (eye + 1 < eyes.size()) {
            const Look& to = eyes[eye + 1];
            const double w = smooth(1 - (to.at - t) / .5);
            look = {t, look.yaw * (1 - w) + to.yaw * w, look.pitch * (1 - w) + to.pitch * w, look.much * (1 - w) + to.much * w};
        }
        if (look.much > 0) {
            const Quat c = a.turn[Spine6];
            const double fx = -2.0 * (c.x * c.y - c.w * c.z), fy = -(1.0 - 2.0 * (c.x * c.x + c.z * c.z)); // where the chest faces: -y, turned
            const Quat want = turn_z(std::atan2(fx, -fy) + look.yaw * kPi / 180) * turn_x(look.pitch), head = mix(a.turn[Head], want, static_cast<float>(look.much));
            const auto in = static_cast<float>(smooth(look.much / .3)); // the neck goes over to it little by little
            a.turn[Neck0] = mix(a.turn[Neck0], mix(c, head, .3f), in);
            a.turn[Neck2] = mix(a.turn[Neck2], mix(c, head, .65f), in);
            a.turn[Head] = head;
        }
        if (nods > 0) {
            const double bars = std::clamp(at / 4 - .5, 0.0, static_cast<double>(loud.size() - 1));
            const auto bar = static_cast<size_t>(bars);
            const double e = std::clamp((loud[bar] + (loud[std::min(bar + 1, loud.size() - 1)] - loud[bar]) * (bars - bar) - .25) / .75, 0.0, 1.0);
            const double whole = std::floor(at + .10), v = at + .10 - whole, down = (1 - std::cos(2 * kPi * std::pow(v, .72))) / 2, two = std::fmod(std::abs(whole), 2.0) == 1 ? 1.0 : .75;
            const double deep = (3.5 + 7.5 * e) * down * two * nods;
            a.turn[Neck0] = a.turn[Neck0] * turn_x(deep * .35 - 2 * e * nods);
            a.turn[Neck2] = a.turn[Neck2] * turn_x(deep * .65 - 2 * e * nods);
            a.turn[Head] = a.turn[Head] * turn_x(deep - 2 * e * nods);
        }
        std::copy(a.root.begin(), a.root.end(), line.begin());
        for (int k = 0; k < kBones; ++k) {
            Quat q = a.turn[k];
            if (i && q.dot(before[k]) < 0)
                q = {-q.x, -q.y, -q.z, -q.w};
            before[k] = q;
            line[3 + k * 4] = q.x, line[4 + k * 4] = q.y, line[5 + k * 4] = q.z, line[6 + k * 4] = q.w;
        }
        std::memcpy(out.data() + start + i * row * 4, line.data(), row * 4);
    }
    return out;
}

// Writes one clip a person. `name` goes into the file names; the sets before the last one are taken away.
class Maker {
public:
    Maker(std::filesystem::path pieces, std::filesystem::path clips) : pieces_(std::move(pieces)), clips_(std::move(clips)) {}
    void make(const Request& r, const std::string& name, const Song* song)
    {
        sweep(name);
        std::filesystem::create_directories(clips_);
        const auto loud = loud_bars(song, r);
        for (const std::string& who : r.who) {
            if (who.empty() || who.find('-') == std::string::npos || who.find_first_not_of("abcdefghijklmnopqrstuvwxyz-") != std::string::npos)
                throw std::runtime_error("nobody is called " + who);
            auto& lib = libraries_[who];
            if (!lib)
                lib = read_library(pieces_ / (who + ".moves"));
            const std::string clip = compose(*lib, r, who, loud);
            const auto path = clips_ / ("fest-now-" + name + "-" + who + ".vian");
            std::ofstream f(path, std::ios::binary);
            f.write(clip.data(), static_cast<std::streamsize>(clip.size()));
            f.close();
            if (!f)
                throw std::runtime_error("could not write " + path.filename().string());
        }
        last_ = name;
    }
    void sweep(const std::string& keep = {})
    {
        std::error_code e;
        std::vector<std::filesystem::path> old;
        for (const auto& f : std::filesystem::directory_iterator(clips_, e)) {
            const std::string n = f.path().filename().string();
            if (n.starts_with("fest-now-") && n.ends_with(".vian") && (keep.empty() || (!n.starts_with("fest-now-" + keep + "-") && (last_.empty() || !n.starts_with("fest-now-" + last_ + "-")))))
                old.push_back(f.path());
        }
        for (const auto& p : old)
            std::filesystem::remove(p, e);
    }

private:
    std::filesystem::path pieces_, clips_;
    std::map<std::string, std::shared_ptr<Library>> libraries_;
    std::string last_;
};

} // namespace festival::moves
