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
enum : int { Spine0 = 2, Spine1 = 3, Spine6 = 8, Neck0 = 9, Neck2 = 10, Head = 11, LClavicle = 12, LThigh = 35, RClavicle = 39, RUpper = 40, RHand = 42, RThigh = 62 }; // as make_clips.py lists the bones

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
    double accent = .5;    // how much it stands out in the song, 0..1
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

// How much each played stroke stands out: by how loud the song gets just there, next to its own surroundings, and by its place in the bar
inline void accents(std::vector<Stroke>& S, const Song* song, const Request& r)
{
    std::vector<double> jump;
    const auto loud = [&](double a, double b) {
        double sum = 0;
        int n = 0;
        for (auto k = std::max<int64_t>(0, static_cast<int64_t>(a * kRate)); k < std::min<int64_t>(song->frames(), static_cast<int64_t>(b * kRate)); k += 3, ++n)
            sum += static_cast<double>(song->pcm[k * 2]) * song->pcm[k * 2];
        return n ? std::sqrt(sum / n) : 0.0;
    };
    const bool heard = song && !song->pcm.empty();
    for (const Stroke& s : S) {
        const double t = s.t + r.first_beat, around = heard ? loud(t - 1.2, t + 1.2) : 0;
        jump.push_back(s.hard > 0 && around > 1e-5 ? (loud(t - .01, t + .10) - .6 * loud(t - .12, t - .01)) / around : 0);
    }
    for (size_t i = 0; i < S.size(); ++i) {
        if (S[i].hard <= 0)
            continue;
        int under = 0, all = 0; // among the two dozen strokes around it
        for (size_t k = i > 16 ? i - 16 : 0; k < std::min(S.size(), i + 17); ++k)
            if (S[k].hard > 0 && k != i)
                ++all, under += jump[k] < jump[i];
        const double place = std::clamp((S[i].hard - .55) / .55, 0.0, 1.0), ear = heard && all ? static_cast<double>(under) / all : place;
        S[i].accent = std::clamp(.55 * ear + .45 * place + (S[i].held > .5 ? .10 : 0), 0.0, 1.0);
        S[i].hard = std::clamp(.50 + .60 * S[i].accent, .45, 1.1);
    }
}

// What a stroke does to the rest of the body: the shoulder goes up before it and drops into it, the chest follows, the elbow goes out and in.
struct Push {
    double t = 0, much = 0, before = .3, after = 1; // seconds to the strokes next to it
    int way = 1;
    double yaw = 1, pitch = 1, roll = 1, lift = 1, elbow = 1, along = 0; // no two are alike
};
struct Carry {
    double yaw = 0, pitch = 0, roll = 0, lift = 0, ahead = 0, elbow = 0, along = 0, across = 0, out = 0, loose = 0, dip = 0;
    double over = 0;                 // the strumming hand tipped round the pick: the wrist comes up over the guitar (degrees)
    double fret = 0, neck_elbow = 0; // the hand on the neck so much further along it (metres), and that elbow turned (degrees)
};
inline std::vector<Push> pushes(const std::vector<Stroke>& S, const std::vector<double>& loud, double beat, Chance g)
{
    std::vector<Push> out;
    double last = -9;
    for (size_t i = 0; i < S.size(); ++i) {
        const Stroke& s = S[i];
        Push p;
        p.t = s.t, p.way = s.way;
        p.before = i ? s.t - S[i - 1].t : 1, p.after = i + 1 < S.size() ? S[i + 1].t - s.t : 2;
        const double e = std::min(loud[std::clamp<size_t>(static_cast<size_t>(std::max(s.t, 0.0) / (4 * beat)), 0, loud.size() - 1)], 1.0);
        p.much = s.hard > 0 ? (.07 + 1.0 * std::pow(s.accent, 3.2)) * (.45 + .55 * e) * (s.way > 0 ? 1 : .45) : .05;
        if (p.much > .35) { // two big ones close together: the second is smaller
            p.much *= s.t - last < beat * 1.4 ? .5 : 1;
            last = s.t;
        }
        p.yaw = g.real(.6, 1.3), p.pitch = g.real(.5, 1.35), p.roll = g.real(.5, 1.3), p.lift = g.real(.65, 1.3), p.elbow = g.real(.5, 1.4);
        p.along = g.real(-.011, .011);
        out.push_back(p);
    }
    return out;
}
inline double swell(double u, double rise, double top, double end) // 0 at `rise`, 1 at `top`, 0 again at `end`
{
    return u <= top ? smooth((u - rise) / (top - rise)) : smooth((end - u) / (end - top));
}
inline Carry carry_at(const std::vector<Push>& P, double t)
{
    Carry c;
    const auto from = std::lower_bound(P.begin(), P.end(), t - 1.2, [](const Push& p, double v) { return p.t < v; });
    double place = 0, sum = 0;
    for (auto i = from; i != P.end() && i->t < t + 1.2; ++i) {
        const Push& p = *i;
        const double u = t - p.t, length = std::clamp(p.before * .95, .14, .42), rest = std::clamp(p.after * 1.2, .16, .50);
        const double wind = p.way > 0 ? swell(u, -length, -length * .48, 0) * std::clamp((length - .08) / .32, 0.0, 1.0) : 0, arm = swell(u, -.11, .055, .055 + rest * .7), chest = swell(u, -.06, .10, .10 + rest);
        const double m = p.much, side = p.way > 0 ? 1 : -.8;
        c.yaw += m * p.yaw * side * (14.0 * chest - 9.0 * wind);
        c.pitch += m * p.pitch * (10.0 * chest * side - 5.0 * wind);
        c.roll += m * p.roll * side * (-8.0 * chest + 7.0 * wind);
        c.lift += m * p.lift * (8.0 * wind - 8.0 * arm * side);
        c.ahead += m * p.lift * 9.0 * arm * side;
        c.elbow += m * p.elbow * (3.0 * wind - 4.0 * arm * side);
        c.dip += m * p.pitch * (.034 * chest * (p.way > 0 ? 1 : .3) - .010 * wind);
        c.across -= m * p.lift * .030 * wind; // the hand comes up with the arm before a big one
        c.out += m * p.lift * .030 * wind;
        c.loose += .8 * std::min(m, 1.0) * wind;
        const double w = std::exp(-u * u / (2 * .12 * .12)) + 1e-9;
        place += w * p.along, sum += w;
    }
    c.along = sum > 0 ? place / sum : 0;
    return c;
}

struct Vec {
    double x = 0, y = 0, z = 0;
    Vec operator+(const Vec& b) const { return {x + b.x, y + b.y, z + b.z}; }
    Vec operator-(const Vec& b) const { return {x - b.x, y - b.y, z - b.z}; }
    Vec operator*(double k) const { return {x * k, y * k, z * k}; }
    double dot(const Vec& b) const { return x * b.x + y * b.y + z * b.z; }
    Vec cross(const Vec& b) const { return {y * b.z - z * b.y, z * b.x - x * b.z, x * b.y - y * b.x}; }
    double length() const { return std::sqrt(dot(*this)); }
    Vec unit() const { const double l = length(); return l > 1e-9 ? *this * (1 / l) : Vec{}; }
};
inline Vec turned(const Quat& q, const Vec& v)
{
    const Vec a{q.x, q.y, q.z}, c = a.cross(v) * 2;
    return v + c * q.w + a.cross(c);
}
inline Quat about(const Vec& axis, double degrees)
{
    const Vec a = axis.unit() * std::sin(degrees * kPi / 360);
    return {static_cast<float>(a.x), static_cast<float>(a.y), static_cast<float>(a.z), static_cast<float>(std::cos(degrees * kPi / 360))};
}
inline Quat between(const Vec& from, const Vec& to) // the shortest turn
{
    const Vec a = from.unit(), b = to.unit(), c = a.cross(b);
    return Quat{static_cast<float>(c.x), static_cast<float>(c.y), static_cast<float>(c.z), static_cast<float>(1 + a.dot(b))}.unit();
}
struct Body {
    std::array<float, 3> root{};
    std::array<Quat, kBones> turn{};
};
struct Bones { // lengths from clips/skeleton.json; arms and legs point as in the rest that clips turn them from (REST in clips/make_clips.py), the arms 25 degrees lower
    std::array<Vec, 6> spine;          // Spine0 to 1, ... 5 to 6
    std::array<Vec, 4> left, right;    // Spine6 to the collarbone, to the shoulder, to the elbow, to the wrist
    std::array<Vec, 2> left_leg, right_leg; // hip to the knee, to the ankle
    Vec across, out, neck;                  // the guitar against the hips: down across the strings, away from them, along the neck
};
inline const Bones kHim{{{{0.0000, -0.0048, 0.0592}, {0.0000, 0.0097, 0.0615}, {0.0000, 0.0168, 0.0656}, {0.0000, 0.0233, 0.0771}, {0.0000, 0.0059, 0.0990}, {0.0000, -0.0376, 0.1045}}}, {{{0.0235, -0.0323, -0.0664}, {0.1655, 0.0083, -0.0111}, {0.1085, 0.0123, -0.2789}, {0.0738, -0.1131, -0.2208}}}, {{{-0.0235, -0.0323, -0.0664}, {-0.1655, 0.0083, -0.0111}, {-0.1085, 0.0123, -0.2789}, {-0.0738, -0.1131, -0.2208}}}, {{{0.0509, 0.0022, -0.4433}, {0.0306, 0.0340, -0.4222}}}, {{{-0.0509, 0.0022, -0.4433}, {-0.0306, 0.0340, -0.4222}}}, {0.365, 0.168, -0.916}, {0.217, -0.972, -0.092}, {0.905, 0.166, 0.391}};
inline const Bones kHer{{{{0.0000, -0.0083, 0.0553}, {0.0000, 0.0029, 0.0588}, {0.0000, 0.0129, 0.0613}, {0.0000, 0.0233, 0.0722}, {0.0000, 0.0136, 0.0931}, {0.0000, -0.0168, 0.0985}}}, {{{0.0274, -0.0390, -0.0367}, {0.1322, 0.0066, -0.0089}, {0.0984, 0.0111, -0.2532}, {0.0750, -0.1151, -0.2246}}}, {{{-0.0274, -0.0390, -0.0367}, {-0.1322, 0.0066, -0.0089}, {-0.0984, 0.0111, -0.2532}, {-0.0750, -0.1151, -0.2246}}}, {{{0.0476, 0.0021, -0.4151}, {0.0299, 0.0332, -0.4123}}}, {{{-0.0476, 0.0021, -0.4150}, {-0.0299, 0.0332, -0.4123}}}, {0.289, 0.245, -0.925}, {0.283, -0.945, -0.162}, {0.915, 0.215, 0.342}};

inline const Vec kPickTip{.0375, -.0590, -.0660}; // from the right wrist to the tip of the pick, in the hand (clips/make_clips.py, both sexes)
// Lays a stroke over the upper body. The guitar hangs from the hips, so the hands stay where they are and both arms are worked out again.
inline void carry(Body& body, const Carry& c, const Bones& bones)
{
    auto& turn = body.turn;
    const auto was = turn;
    const Quat chest = was[Spine6];
    const Vec left = turned(chest, {1, 0, 0}), back = turned(chest, {0, 1, 0}), up = turned(chest, {0, 0, 1});
    const Quat all = about(up, c.yaw) * about(left, c.pitch) * about(back, c.roll), none{};
    for (int b = Spine0; b < LThigh; ++b) { // the spine bends low, as everywhere here, and the head goes along a little
        const float much = b == Spine0 ? .33f : b == Spine1 ? .67f : b == Neck0 ? .8f : b == Neck2 ? .6f : b == Head ? .4f : 1.f;
        if (b <= LClavicle)
            turn[b] = (mix(none, all, much) * was[b]).unit();
    }
    turn[RClavicle] = (all * about(back, c.lift) * about(up, c.ahead) * was[RClavicle]).unit();
    Vec moved{}; // how far the top of the spine has gone
    for (int i = 0; i < 6; ++i)
        moved = moved + turned(turn[Spine0 + i], bones.spine[i]) - turned(was[Spine0 + i], bones.spine[i]);
    const Quat tip = about(turned(was[0], bones.neck).unit(), c.over);
    const Vec pick = turned(was[RHand], kPickTip), lifted = pick - turned(tip, pick);
    for (const int side : {static_cast<int>(LClavicle), static_cast<int>(RClavicle)}) {
        const auto& a = side == LClavicle ? bones.left : bones.right;
        const bool picks = side == RClavicle;
        const Vec s0 = turned(chest, a[0]) + turned(was[side], a[1]), e0 = turned(was[side + 1], a[2]), f0 = turned(was[side + 2], a[3]);
        const Vec s1 = moved + turned(turn[Spine6], a[0]) + turned(turn[side], a[1]);
        const Vec hand = s0 + e0 + f0 + (picks ? turned(was[0], bones.neck * c.along + bones.across * c.across + bones.out * c.out) + lifted : turned(was[0], bones.neck * c.fret + bones.out * (-.07 * c.fret))), d = hand - s1;
        const double l1 = e0.length(), l2 = f0.length(), r = std::min(d.length(), (l1 + l2) * .998), k = (l1 * l1 + r * r - l2 * l2) / (2 * r), h = std::sqrt(std::max(l1 * l1 - k * k, 0.0));
        const Vec way = d.unit(), before = (e0 + f0).unit(), side_way = turned(between(before, way), (e0 - before * e0.dot(before)).unit()), out = turned(about(way, picks ? -c.elbow : c.neck_elbow), side_way), e1 = way * k + out * h, f1 = way * r - e1;
        const Quat spin = about(way, picks ? -c.elbow : c.neck_elbow); // the elbow's hinge turns along, or it would bend sideways
        turn[side + 1] = (between(turned(spin, e0), e1) * spin * was[side + 1]).unit();
        turn[side + 2] = (between(turned(spin, f0), f1) * spin * was[side + 2]).unit();
        if (picks) { // off the strings the hand hangs loose from the forearm
            const Quat with = mix(none, between(f0, f1), static_cast<float>(std::clamp(c.loose, 0.0, .8)));
            for (int b = RHand; b < RThigh; ++b)
                turn[b] = (with * tip * was[b]).unit();
        }
    }
    // The knees give way: the hips go down, the feet stay
    body.root[2] -= static_cast<float>(c.dip);
    for (const int thigh : {static_cast<int>(LThigh), static_cast<int>(RThigh)}) {
        const auto& l = thigh == LThigh ? bones.left_leg : bones.right_leg;
        const Vec e0 = turned(was[thigh], l[0]), f0 = turned(was[thigh + 1], l[1]), d = e0 + f0 + Vec{0, 0, c.dip};
        const double l1 = e0.length(), l2 = f0.length(), r = std::min(d.length(), (l1 + l2) * .9995), k = (l1 * l1 + r * r - l2 * l2) / (2 * r), h = std::sqrt(std::max(l1 * l1 - k * k, 0.0));
        const Vec way = d.unit(), out = (e0 - way * e0.dot(way)).unit(), e1 = way * k + out * h, f1 = way * r - e1;
        turn[thigh] = (between(e0, e1) * was[thigh]).unit();
        turn[thigh + 1] = (between(f0, f1) * was[thigh + 1]).unit();
    }
}

struct Pick {
    double x = 0, up = 0; // across the strings (-1 above, 1 below, 0 exactly on a stroke), and how far off them (0..1)
};
inline double turn_round(double u, double gap) // half a stroke, from the strings to where it turns round: quick over the strings, slow at the end
{
    const double a = std::sin(kPi / 2 * std::clamp(u, 0.0, 1.0)), k = .25 + .75 * std::clamp((gap - .18) / .15, 0.0, 1.0);
    return a * (1 - k) + std::sin(kPi / 2 * a) * k;
}
inline constexpr double kOverPickups = -.070; // the pieces strum at the end of the neck: so much nearer to the bridge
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

} // namespace festival::moves
#include "drummer.h"
#include "pianist.h"
#include "natural.h"
#include "bassist.h"
namespace festival::moves {

// The clip for one person, ready to be written. `book`: what the drummer hits in this song, if that is known.
inline std::string compose(const Library& lib, const Request& r, const std::string& who, const std::vector<double>& loud, const Song* song, const std::vector<uint32_t>* book, std::string* hands = nullptr)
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
    const bool drums = role == "drums" && book, keys = role == "keys", bass = role == "bass";
    const Drums part = drums || ((keys || bass) && book) ? drums_of(*book, Chance(r.seed + "-" + who + "-hits"), r.from) : Drums{};
    const auto plucks = bass ? line_of(r, loud, part.kicks, Chance(r.seed + "-" + who + "-line")) : std::vector<Pluck>{};
    auto hits = lib.grid ? strokes(r) : std::vector<Stroke>{};
    accents(hits, song, r);
    for (const Pluck& p : plucks) // the body goes into the notes on the kick drum
        if (p.kick)
            hits.push_back({p.t - r.first_beat, 1, p.strong, p.until - p.t, std::clamp(.35 + .6 * p.strong, 0.0, 1.0)});
    const auto through = pushes(hits, loud, beat, Chance(r.seed + "-" + who + "-body"));
    const Bones &bones_of = who.starts_with("lucia") || who.starts_with("female") ? kHer : kHim, &bones = who.starts_with("lucia") ? kHer : kHim;
    const bool drives = role == "guitar" || role == "drums" || keys || bass, hers = who.starts_with("lucia") || who.starts_with("female");
    Chance own(r.seed + "-" + who + "-habits");
    const auto eyes = looks(role, loud, r.from - r.first_beat, r.to - r.first_beat, beat, own);
    const Habits habits(own, r.from - r.first_beat, r.to - r.first_beat, role == "guitar" || role == "bass" ? 2.0 : keys ? 2.6 : 1.0);
    const double nods = role == "guitar" || role == "bass" ? 1.0 : role == "drums" ? 1.0 : role == "keys" ? .75 : 0;
    const Score score = keys ? score_of(r, loud, part.kicks, Chance(r.seed + "-" + who + "-score")) : Score{};
    const auto frames = static_cast<uint32_t>(std::max(2.0, std::ceil((r.to - r.from) * kFps)));
    std::string out = lib.head;
    std::memcpy(out.data() + 12, &frames, 4);
    const size_t start = out.size(), row = 3 + kBones * 4;
    out.resize(start + frames * row * 4);
    std::vector<float> line(row);
    Body a, b;
    std::array<Quat, kBones> before{};
    size_t eye = 0;
    Slide slide;
    Vec where{}; // the hands, on average from a tenth of a second to half a second into the clip
    int looked = 0;
    // Each hand of the drummer for a second and a half from its first hit on: only for the log, to see whether the sticks land where they should
    std::array<Vec, 2> strikes{};
    std::array<int, 2> struck{}, since{-1, -1};
    for (int s = 0; drums && s < 2; ++s)
        for (const Hit& h : part.hands[s])
            if (h.t > r.from + 1) {
                since[s] = static_cast<int>(std::ceil((h.t - r.from) * kFps));
                break;
            }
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
        if (drums)
            only_sway(a, u, lib.pieces[order[n - first]].energy == 0, lib.samples);
        if (u < fade && n > first) {
            sample(lib, lib.pieces[order[n - first - 1]], u + lib.beats, &pick, way, role == "drums", b);
            if (drums)
                only_sway(b, u + lib.beats, lib.pieces[order[n - first - 1]].energy == 0, lib.samples);
            const auto w = static_cast<float>(smooth(u / fade));
            for (int c = 0; c < 3; ++c)
                a.root[c] = b.root[c] * (1 - w) + a.root[c] * w;
            for (int k = 0; k < kBones; ++k)
                a.turn[k] = mix(b.turn[k], a.turn[k], w);
        }
        const double alive = smooth((habits.sway.at(t / 9.0) + .75) / 1.0), swing = std::sin(kPi * at / 2), beats = (1 + std::cos(2 * kPi * (at - .06))) / 2; // how much somebody is in it just now
        if (drums) { // the seat is never quite still
            a.turn[0] = (about(kUp, 3.2 * habits.go_side.at(t / 4.1)) * a.turn[0]).unit();
            a.root[1] += static_cast<float>(.014 * habits.go_back.at(t / 3.3));
        }
        if (drums)
            drum(a, part, who.starts_with("female") ? kHerSits : kHimSits, t + r.first_beat, at);
        if (drives && role != "drums") {
            Stand s = habits.stand_at(t);
            if (keys) // the hands have to stay where the keys are
                s.yaw *= .8, s.back *= .6;
            const double free = keys ? .8 : 1;
            s.side += free * (.020 * habits.go_side.at(t / 2.7) + .021 * swing * alive), s.back += free * .026 * habits.go_back.at(t / 3.1), s.yaw += free * 5 * habits.yaw.at(t / 2.3), s.roll -= free * 2.4 * swing * alive;
            shift_weight(a, s, hers ? kHer : kHim, hers ? kHerHips : kHisHips);
        }
        if (keys)
            play_keys(a, score, who.starts_with("female") ? kHerSits : kHimSits, who.starts_with("female") ? kHerHand : kHisHand, t + r.first_beat, at,
                about(kUp, 21 * habits.yaw.at(t / 2.9) + 5 * swing * alive) * about(kBack, 5 * habits.roll.at(t / 3.3) + 3.5 * swing * alive) * about(kLeft, 7.5 * habits.pitch.at(t / 3.7) + 2.5 * beats * alive));
        // The head: somewhere to look, and a nod on the beat
        while (eye + 1 < eyes.size() && eyes[eye + 1].at <= t)
            ++eye;
        Look look = eyes[eye];
        if (eye + 1 < eyes.size()) {
            const Look& to = eyes[eye + 1];
            const double w = smooth(1 - (to.at - t) / to.takes);
            look = {t, look.yaw * (1 - w) + to.yaw * w, look.pitch * (1 - w) + to.pitch * w, look.much * (1 - w) + to.much * w, 0, look.roll * (1 - w) + to.roll * w, w > .5 ? to.hands : look.hands};
        }
        if (look.much > 0) {
            const Quat c = a.turn[Spine6];
            const double fx = -2.0 * (c.x * c.y - c.w * c.z), fy = -(1.0 - 2.0 * (c.x * c.x + c.z * c.z)); // where the chest faces: -y, turned
            const Quat want = turn_z(std::atan2(fx, -fy) + (look.yaw + 3 * habits.head_yaw.at(t / 1.7)) * kPi / 180) * turn_x(look.pitch + 2.5 * habits.head_pitch.at(t / 1.3)), head = mix(a.turn[Head], want, static_cast<float>(look.much));
            const auto in = static_cast<float>(smooth(look.much / .3)); // the neck goes over to it little by little
            a.turn[Neck0] = mix(a.turn[Neck0], mix(c, head, .3f), in);
            a.turn[Neck2] = mix(a.turn[Neck2], mix(c, head, .65f), in);
            a.turn[Head] = head;
        }
        if (nods > 0) {
            const double bars = std::clamp(at / 4 - .5, 0.0, static_cast<double>(loud.size() - 1));
            const auto bar = static_cast<size_t>(bars);
            const double e = std::clamp((loud[bar] + (loud[std::min(bar + 1, loud.size() - 1)] - loud[bar]) * (bars - bar) - .25) / .75, 0.0, 1.0);
            const double whole = std::floor(at + .10), v = at + .10 - whole, down = (1 - std::cos(2 * kPi * std::pow(v, .72))) / 2, odd = std::fmod(std::abs(whole), 2.0);
            // Nobody nods through a whole song: it comes and goes, and is sometimes only on every second beat
            const double when = whole * beat, lot = smooth((habits.nod.at(when / 6.5) + .30 + .25 * e) / .75), two = odd == 1 ? 1.0 : .75 * smooth((habits.half.at(when / 11) + .35) / .3);
            const double deep = (3.5 + 7.5 * e) * down * two * nods * lot * (1 + .3 * habits.head_pitch.at(whole * .71));
            a.turn[Neck0] = a.turn[Neck0] * turn_x(deep * .35 - 1.5 * e * nods);
            a.turn[Neck2] = a.turn[Neck2] * turn_x(deep * .65 - 1.5 * e * nods);
            a.turn[Head] = a.turn[Head] * turn_x(deep - 1.5 * e * nods);
        }
        if (nods > 0) { // the head hangs to one side or the other, and rocks with the beat
            const double side = look.roll + 5 * habits.tilt.at(t / 2.2) + (5.5 * swing + 2 * habits.tip.at(t / .7)) * alive;
            a.turn[Neck0] = a.turn[Neck0] * about(kBack, .25 * side), a.turn[Neck2] = a.turn[Neck2] * about(kBack, .6 * side), a.turn[Head] = a.turn[Head] * about(kBack, side);
        }
        // The chest goes along with where somebody looks, and wanders a little by itself
        const double lean_yaw = .16 * look.yaw * look.much + 3.5 * habits.yaw.at(t / 3.1), lean_pitch = .13 * look.pitch * look.much + (bass ? 4.5 : 2.2) * habits.pitch.at(t / 4.3), lean_roll = 4.2 * habits.roll.at(t / 3.7) + (role == "guitar" ? 2.4 * swing * alive : 0);
        if (lib.grid) {
            Carry c = carry_at(through, t);
            c.yaw += lean_yaw, c.pitch += lean_pitch, c.roll += lean_roll, c.along += kOverPickups, c.fret += hers ? -.070 : -.045, c.neck_elbow += hers ? -6 : 0; // nearer to the body: the pieces reach far out along the neck
            c.over += 14, c.elbow += 11, c.ahead += 3;         // the forearm comes over the edge of the guitar; the pieces have it half inside
            carry(a, c, bones);
            bend(a.turn, RHand, -1, 2, 74, 62), bend(a.turn, RHand, -1, 3, 80, 62), bend(a.turn, RHand, -1, 4, 82, 58); // closed loosely round the pick
        }
        if (bass) { // less in the shoulder than somebody who strums, and more in the knees
            const Carry c = carry_at(through, t);
            const double bars = std::clamp(at / 4 - .5, 0.0, static_cast<double>(loud.size() - 1));
            const auto bar = static_cast<size_t>(bars);
            const double e = std::clamp((loud[bar] + (loud[std::min(bar + 1, loud.size() - 1)] - loud[bar]) * (bars - bar) - .2) / .8, 0.0, 1.0); // wilder where the song is loud
            const double lot = smooth((habits.sway.at(t / 7.5) + .55) / .9), rock = std::sin(kPi * at / 2) * (1.0 + 2.2 * e) * lot, bounce = (1 + std::cos(2 * kPi * (at - .06))) / 2 * (.003 + .013 * e) * lot;
            carry(a, {.6 * c.yaw + .8 * rock + lean_yaw, .75 * c.pitch + lean_pitch, .5 * c.roll + rock + lean_roll, .35 * c.lift, .35 * c.ahead, 0, 0, 0, 0, 0, c.dip + bounce}, bones);
            play_bass(a, plucks, who.starts_with("lucia") ? kHerSits : kHimSits, bones, who.starts_with("lucia") ? kHerBass : kHisBass, who.starts_with("lucia") ? kHerHand : kHisHand, t + r.first_beat, at, slide);
        }
        if (hands && (keys || role == "drums") && i >= 3 && i < 15) // pictures: the same moments as in festival.luau, `direct`
            where = where + hands_of(a, hers ? kHerSits : kHimSits, bones_of, keys ? (hers ? &kHerHand : &kHisHand) : nullptr), ++looked;
        for (int s = 0; hands && drums && s < 2; ++s)
            if (const int late = static_cast<int>(i) - since[s]; since[s] >= 0 && late >= 0 && late < 45)
                strikes[s] = strikes[s] + hands_of(a, hers ? kHerSits : kHimSits, bones_of, nullptr, s), ++struck[s];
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
    if (looked) { // to the right, ahead and up from the player's mark, as everywhere in the scripts
        char text[96];
        std::snprintf(text, sizeof(text), "%s%s:%.4f/%.4f/%.4f", hands->empty() ? "" : ",", who.c_str(), -where.x / looked, -where.y / looked, where.z / looked);
        *hands += text;
        for (int s = 0; s < 2; ++s)
            if (struck[s] == 45) {
                std::snprintf(text, sizeof(text), ",%s-%s:%.4f/%.4f/%.4f@%.3f", who.c_str(), s == 0 ? "left" : "right", -strikes[s].x / 45, -strikes[s].y / 45, strikes[s].z / 45, since[s] / kFps);
                *hands += text;
            }
    }
    return out;
}

// Writes one clip a person. `name` goes into the file names; the sets before the last one are taken away.
class Maker {
public:
    Maker(std::filesystem::path pieces, std::filesystem::path clips) : pieces_(std::move(pieces)), clips_(std::move(clips)) {}
    std::string make(const Request& r, const std::string& name, const Song* song) // gives where the hands of the drummer and at the keys should be
    {
        std::string hands;
        sweep(name);
        std::filesystem::create_directories(clips_);
        const auto loud = loud_bars(song, r);
        if (!read_) {
            read_ = true;
            try {
                book_ = read_drums(pieces_ / "songs.drums");
            } catch (const std::exception&) { // no reason for the band to stand still: the drummer keeps to the pieces
            }
        }
        const auto known = book_.find(r.seed);
        for (const std::string& who : r.who) {
            if (who.empty() || who.find('-') == std::string::npos || who.find_first_not_of("abcdefghijklmnopqrstuvwxyz-") != std::string::npos)
                throw std::runtime_error("nobody is called " + who);
            auto& lib = libraries_[who];
            if (!lib)
                lib = read_library(pieces_ / (who + ".moves"));
            const std::string clip = compose(*lib, r, who, loud, song, known == book_.end() ? nullptr : &known->second, &hands);
            const auto path = clips_ / ("fest-now-" + name + "-" + who + ".vian");
            std::ofstream f(path, std::ios::binary);
            f.write(clip.data(), static_cast<std::streamsize>(clip.size()));
            f.close();
            if (!f)
                throw std::runtime_error("could not write " + path.filename().string());
        }
        last_ = name;
        return hands;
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
    DrumBook book_; // by the song's id
    bool read_ = false;
};

} // namespace festival::moves
