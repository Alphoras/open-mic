#pragma once
// What keeps the band from looking like a loop: nothing here repeats, and nothing is tied to the bar. Somebody looks down at the hands for
// a while, glances at a mate, shifts the weight to the other foot; the nodding comes and goes. Included by moves.h.

namespace festival::moves {

// A line that wanders between -1 and 1 and never comes back the same way. One step of `x` is about as long as it stays on one side.
class Drift {
public:
    explicit Drift(Chance& g) : seed_(static_cast<uint32_t>(g.whole(1 << 30))) {}
    double at(double x) const { return .72 * one(x) + .28 * one(x * 2.63 + 71.3); }

private:
    double one(double x) const
    {
        const double n = std::floor(x), w = smooth(x - n);
        return dot(static_cast<int64_t>(n)) * (1 - w) + dot(static_cast<int64_t>(n) + 1) * w;
    }
    double dot(int64_t n) const
    {
        uint32_t h = seed_ ^ static_cast<uint32_t>(n * 2654435761ll);
        h = (h ^ (h >> 15)) * 2246822519u, h = (h ^ (h >> 13)) * 3266489917u, h ^= h >> 16;
        return h / 2147483648.0 - 1;
    }
    uint32_t seed_;
};

struct Stand { // how the weight is on the feet from `t` on: metres to the left and back, degrees of the hips
    double t = 0, takes = 1, side = 0, back = 0, yaw = 0, roll = 0;
};
struct Habits {
    Drift yaw, pitch, roll, head_yaw, head_pitch, nod, half, sway, go_side, go_back, tilt, tip;
    double reach = 1; // how far somebody goes: 1 is a small step of the weight
    std::vector<Stand> stands;
    Habits(Chance g, double from, double to, double reach_ = 1) : yaw(g), pitch(g), roll(g), head_yaw(g), head_pitch(g), nod(g), half(g), sway(g), go_side(g), go_back(g), tilt(g), tip(g), reach(reach_)
    {
        stands.push_back({from - 99, 1, 0, 0, 0, 0});
        int on = g.whole(2) ? 1 : -1;
        for (double t = from + g.real(1, 5); t < to;) {
            on = g.real(0, 1) < .8 ? -on : on; // mostly to the other foot
            const double much = g.real(.35, 1);
            stands.push_back({t, g.real(.8, 1.7), .034 * reach * on * much, g.real(-.022, .022) * reach, g.real(-7, 7) * reach, -2.6 * std::min(reach, 1.5) * on * much});
            t += g.real(0, 1) < .3 ? g.real(2.2, 4) : g.real(5, 13);
        }
    }
    Stand stand_at(double t) const
    {
        Stand o;
        const auto next = std::upper_bound(stands.begin(), stands.end(), t, [](double v, const Stand& s) { return v < s.t; });
        const Stand &z = *(next - 1), &a = next - 1 == stands.begin() ? z : *(next - 2);
        const double w = smooth((t - z.t) / z.takes);
        o.side = a.side + (z.side - a.side) * w, o.back = a.back + (z.back - a.back) * w, o.yaw = a.yaw + (z.yaw - a.yaw) * w, o.roll = a.roll + (z.roll - a.roll) * w;
        return o;
    }
};

inline const std::array<Vec, 2> kHisHips{{{.0929, -.0205, -.0938}, {-.0929, -.0205, -.0938}}}, kHerHips{{{.0916, -.0040, -.0615}, {-.0916, -.0040, -.0615}}}; // from the middle of the hips, as in drummer.h

// Puts the weight somewhere else: the hips move and turn with everything they carry, the feet stay, the chest stays nearly upright.
inline void shift_weight(Body& body, const Stand& s, const Bones& bones, const std::array<Vec, 2>& hip)
{
    auto& turn = body.turn;
    const Quat q = (about(kUp, s.yaw) * about(kBack, s.roll)).unit(), pelvis = turn[0];
    const Vec go{s.side, s.back, -.004 - .10 * std::abs(s.side) - 1.1 * s.side * s.side - .8 * s.back * s.back};
    for (const int thigh : {static_cast<int>(LThigh), static_cast<int>(RThigh)}) {
        const bool left = thigh == LThigh;
        const auto& l = left ? bones.left_leg : bones.right_leg;
        const Vec h0 = turned(pelvis, hip[left ? 0 : 1]), e0 = turned(turn[thigh], l[0]), f0 = turned(turn[thigh + 1], l[1]), d = h0 + e0 + f0 - go - turned(q, h0);
        const double l1 = e0.length(), l2 = f0.length(), r = std::min(d.length(), (l1 + l2) * .9995), k = (l1 * l1 + r * r - l2 * l2) / (2 * r), h = std::sqrt(std::max(l1 * l1 - k * k, 0.0));
        const Vec before = (e0 + f0).unit(), way = d.unit(), out0 = e0 - before * e0.dot(before), out1 = turned(between(before, way), out0.length() > 1e-4 ? out0.unit() : Vec{0, -1, 0}), out = (out1 - way * out1.dot(way)).unit(), e1 = way * k + out * h, f1 = way * r - e1;
        turn[thigh] = (between(e0, e1) * turn[thigh]).unit(), turn[thigh + 1] = (between(f0, f1) * turn[thigh + 1]).unit();
    }
    for (int b = 0; b < kBones; ++b) // all but the legs: thigh, calf, foot and toes
        if (!(b >= LThigh && b < LThigh + 4) && !(b >= RThigh && b < RThigh + 4))
            turn[b] = (q * turn[b]).unit();
    body.root[0] += static_cast<float>(go.x), body.root[1] += static_cast<float>(go.y), body.root[2] += static_cast<float>(go.z);
}

// Where the hands are just now, from the player's mark: both wrists, or for the keys the last joints of the eight fingers
inline Vec hands_of(const Body& body, const Sitting& who, const Bones& bones, const Fingers* fingers, int only = -1)
{
    const auto& turn = body.turn;
    Vec top = who.pelvis + Vec{body.root[0], body.root[1], body.root[2]} + turned(turn[0], who.to_spine), sum{};
    for (int i = 0; i < 6; ++i)
        top = top + turned(turn[Spine0 + i], bones.spine[i]);
    for (int s = 0; s < 2; ++s) {
        if (only >= 0 && s != only)
            continue;
        const auto& a = s == 0 ? bones.left : bones.right;
        const int collar = s == 0 ? LClavicle : RClavicle, hand = collar + 3;
        const double k = s == 0 ? 1 : -1;
        const auto mirrored = [k](const Vec& v) { return Vec{k * v.x, v.y, v.z}; };
        const Vec wrist = top + turned(turn[Spine6], a[0]) + turned(turn[collar], a[1]) + turned(turn[collar + 1], a[2]) + turned(turn[collar + 2], a[3]);
        if (!fingers) {
            sum = sum + wrist * (only < 0 ? .5 : 1);
            continue;
        }
        for (int f = 0; f < 4; ++f) {
            const Vec(&v)[5] = fingers->finger[f];
            const int bone = hand + 4 + f * 4;
            sum = sum + (wrist + turned(turn[hand], mirrored(v[0]) + mirrored(v[1])) + turned(turn[bone + 1], mirrored(v[2])) + turned(turn[bone + 2], mirrored(v[3]))) * .125;
        }
    }
    return sum - kUp * who.floor;
}

struct Look {
    double at = 0, yaw = 0, pitch = 0, much = 0, takes = .5, roll = 0; // seconds; degrees to the left and down; how much of it; how long the head takes to get there
    bool hands = false;
};
// Where somebody looks through the song: at their hands for a while, at a mate for a moment, at the crowd, up; now and then the head goes as the captured one did
inline std::vector<Look> looks(const std::string& role, const std::vector<double>& loud, double from, double to, double beat, Chance& g)
{
    struct Place { double yaw, pitch, much, calm, wild, least, most; bool hands; }; // seconds
    static const std::map<std::string, std::vector<Place>> all = {
        // the hand on the neck, the picking hand, the mate, the crowd on both sides, eyes up, and nowhere in particular
        {"guitar", {{34, 30, .90, 5, 4, 1.6, 6.5, true}, {-10, 38, .90, 3, 3, 1.0, 4.0, true}, {-42, 4, .80, 2, 2, .8, 2.4, false}, {-16, -2, .65, 2, 3, 1.2, 4.5, false}, {16, -2, .65, 2, 2, 1.0, 4.0, false}, {4, -15, .8, .7, 1.6, 1.0, 3.0, false}, {0, 0, 0, 2, 2, 2.0, 5.0, false}}},
        {"bass", {{34, 28, .90, 5, 4, 1.6, 6.5, true}, {-10, 36, .90, 3, 3, 1.0, 3.5, true}, {42, 4, .80, 2, 2, .8, 2.4, false}, {16, -2, .65, 2, 3, 1.2, 4.5, false}, {-16, -2, .65, 2, 2, 1.0, 4.0, false}, {-58, 2, .75, 1, 1, .7, 1.8, false}, {0, 0, 0, 2, 2, 2.0, 5.0, false}}},
        // the snare, the hi-hat, the ride's side, the mates, the crowd
        {"drums", {{14, 32, .85, 4, 4, 1.2, 5.0, true}, {34, 20, .80, 2, 2, .8, 2.6, true}, {-34, 20, .80, 2, 2, .8, 2.6, true}, {22, 3, .7, 2, 2, .8, 2.5, false}, {-24, 3, .7, 2, 2, .8, 2.5, false}, {0, -3, .6, 2, 3, 1.2, 4.0, false}, {0, 0, 0, 1.5, 2, 1.5, 4.0, false}}},
        {"keys", {{14, 38, .90, 4, 3, 1.5, 6.0, true}, {-14, 38, .90, 5, 4, 1.5, 6.5, true}, {45, 3, .75, 2, 2, .8, 2.4, false}, {0, -3, .65, 2, 3, 1.2, 4.0, false}, {22, 0, .65, 1, 2, 1.0, 3.0, false}, {0, 0, 0, 1.5, 2, 1.5, 4.0, false}}}};
    std::vector<Look> out{{from - 99, 0, 0, 0}};
    const auto places = all.find(role);
    if (places == all.end())
        return out;
    int last = -1;
    for (double t = from + g.real(.3, 2.5); t < to;) {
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
        Look l{t, p.yaw + g.real(-7, 7), p.pitch + g.real(-4, 4), p.much * g.real(.85, 1.05), .5, 0, p.hands};
        if (!p.hands) // the real ones turn their heads further than one would think
            l.yaw = std::clamp(l.yaw * 1.3, -62.0, 62.0);
        l.roll = g.real(-11, 11) - .10 * l.yaw; // nobody holds the head straight
        const Look& was = out.back();
        const double way = std::hypot(l.yaw * l.much - was.yaw * was.much, l.pitch * l.much - was.pitch * was.much);
        l.takes = std::clamp(.26 + way / 95, .35, .95) * g.real(.85, 1.3), l.at = t + l.takes;
        out.push_back(l);
        const double u = g.real(0, 1); // mostly short, now and then long
        t = l.at + p.least + (p.most - p.least) * u * u;
    }
    return out;
}

} // namespace festival::moves
