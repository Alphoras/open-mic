#pragma once
// The bass player. His line is made up for every song: it goes with the song's kick drum, long notes where the song is calm, running ones where it is loud.
// Two fingers take turns: each pulls its string and comes to rest against the next one; the other hand presses one note at a time.
// Legs, hips, chest and the way along the neck come from the pieces. Included by moves.h.

namespace festival::moves {

struct Pluck {
    double t = 0, until = 0; // seconds into the song
    int string = 0;          // 0 the thickest, nearest to his head, to 3
    int press = 1;           // which finger of the other hand: 1 to 4
    double strong = .5;
    bool kick = false;       // one the whole body goes into
};

inline std::vector<Pluck> line_of(const Request& r, const std::vector<double>& loud, const std::vector<std::pair<double, double>>& kicks, Chance g)
{
    std::vector<Pluck> out;
    const double beat = 60 / r.bpm, half = beat > .33 ? beat / 2 : beat; // the running notes: eighths, or quarters in a fast song
    // Two rounds of four bars, which come back all through the song: the string of the root, and the finger on it
    int roots[2][4][2];
    for (auto& round : roots)
        for (auto& c : round)
            c[0] = g.whole(5) < 3 ? 0 : 1, c[1] = g.whole(3) ? 1 : 2;
    const auto add = [&](double at, double until, int string, int press, double strong, bool kick) {
        Pluck p{r.from + std::round((at - r.from) * kFps) / kFps, 0, std::clamp(string, 0, 3), press, std::clamp(strong * g.real(.85, 1.15), .2, 1.1), kick};
        p.until = std::max(until, p.t + .08);
        if (p.press == 4 && p.string == 0) // the little finger is too short for the thickest string
            p.press = 3;
        while (!out.empty() && p.t - out.back().t < .125 + .012 * std::abs(p.string - out.back().string)) { // one finger after the other, no faster; the strong one wins
            if (!kick || out.back().kick)
                return;
            out.pop_back();
        }
        if (!out.empty())
            out.back().until = std::min(out.back().until, p.t - .015);
        out.push_back(p);
    };
    enum { Long, Kicks, Running, Walking };
    const int bars = static_cast<int>(loud.size()), first = std::max(static_cast<int>(std::floor((r.from - r.first_beat) / beat / 4)), 0), last = std::min(static_cast<int>(std::ceil((r.to - r.first_beat) / beat / 4)), bars);
    int style = Long, before = -1;
    size_t kick = 0;
    for (int b = first; b < last; ++b) {
        const double e = loud[b], a = r.first_beat + b * 4 * beat;
        if (b % 4 == 0 || b == first) {
            const double want[4] = {e < .5 ? 6.0 : .3, e < .5 ? 1.0 : 4.0, e < .5 ? 0.0 : e > .85 ? 4.0 : 2.0, e < .5 ? 1.5 : 1.0};
            double sum = 0;
            for (int i = 0; i < 4; ++i)
                sum += want[i] * (i == before ? .5 : 1);
            double x = g.real(0, sum);
            for (style = 0; style < 3; ++style)
                if ((x -= want[style] * (style == before ? .5 : 1)) <= 0)
                    break;
            before = style;
        }
        const int root = roots[b / 8 % 2][b % 4][0], on = roots[b / 8 % 2][b % 4][1];
        const double hard = .45 + .45 * std::clamp(e, 0.0, 1.0);
        const bool fill = b % 8 == 7 && e > .55 && g.real(0, 1) < .7; // the last beats of eight bars run up to the next ones
        const double end = a + (fill ? 2.5 : 4) * beat;
        while (kick < kicks.size() && kicks[kick].first < a - .06)
            ++kick;
        std::vector<double> low; // the kicks of this bar he goes with
        for (size_t i = kick; i < kicks.size() && kicks[i].first < end - .06; ++i)
            if (low.empty() || kicks[i].first - low.back() > .42 * beat)
                low.push_back(kicks[i].first);
        const auto by_kick = [&](double t) { return std::any_of(low.begin(), low.end(), [&](double k) { return std::abs(k - t) < .07; }); };
        if (style == Long) {
            const bool two = g.real(0, 1) < .5;
            add(a, a + (two ? 1.9 : 3.7) * beat, root, on, hard, true);
            if (two)
                add(a + 2 * beat, a + 3.8 * beat, root + (g.whole(2) ? 1 : 0), g.whole(2) ? 3 : on, hard * .85, false);
        } else if (style == Kicks) {
            if (low.empty())
                low = {a, a + 1.5 * beat, a + 2 * beat};
            for (size_t i = 0; i < low.size(); ++i) {
                const double next = i + 1 < low.size() ? low[i + 1] : end;
                add(low[i], low[i] + .8 * (next - low[i]), root, on, hard * 1.1, true);
                if (next - low[i] > 1.4 * beat) // something small on the way to the next one
                    add(next - half, next - .03, root + 1 + g.whole(2), g.whole(2) ? 3 : 4, hard * .6, false);
            }
        } else if (style == Running) {
            for (int i = 0; a + i * half < end - .05; ++i) {
                const double t = a + i * half;
                const bool strong = i == 0 || by_kick(t), high = !strong && i % 4 == 3 && g.real(0, 1) < .4;
                add(t, t + .85 * half, high ? root + 2 : root, high ? 4 : on, hard * (strong ? 1.1 : .65), strong);
            }
        } else {
            static constexpr int kSteps[3][4][2] = {{{0, 1}, {0, 4}, {1, 1}, {1, 3}}, {{0, 2}, {1, 1}, {1, 4}, {0, 4}}, {{0, 1}, {1, 3}, {2, 3}, {1, 1}}};
            const auto& way = kSteps[g.whole(3)];
            for (int i = 0; i < 4 && a + i * beat < end - .05; ++i)
                add(a + i * beat, a + (i + .88) * beat, root + way[i][0], way[i][1], hard * (i % 2 ? .75 : 1), i % 2 == 0);
        }
        if (fill)
            for (int i = 0; end + i * half < a + 4 * beat - .05; ++i)
                add(end + i * half, end + (i + .9) * half, root + (i + 1) / 2, 1 + (i * 2 + 1) % 4, hard * .85, false);
    }
    if (out.empty())
        out.push_back({r.from - 9, r.from - 8, 0, 1, .3, false});
    return out;
}

struct Holding { // how somebody has the bass: against the hips, and the plucking hand against the bass. Measured from clips/make_clips.py's own poses.
    Vec at, down, in, neck;   // the middle of it; its axes: down across the strings, into the body, along the neck
    Quat hand;                // the plucking hand, in those axes
    Vec wrist;                // over the middle of the strings
    double hang;              // how much the elbow on that side gives in to its own weight
};
inline const Holding kHisBass{{.1750, -.1833, .0305}, {.3647, .1679, -.9159}, {-.2173, .9718, .0916}, {.9054, .1656, .3909}, {-.3884f, -.5067f, .4157f, .6478f}, {-.1040, -.0810, -.3150}, .10};
inline const Holding kHerBass{{.2057, -.1565, .0788}, {.2887, .2454, -.9254}, {-.2832, .9452, .1623}, {.9146, .2152, .3424}, {-.3959f, -.5915f, .4441f, .5443f}, {-.0740, -.1005, -.3260}, .20};
inline constexpr double kStringsIn = -.0198, kPad = .0045; // where the strings are, and how thick a fingertip is
inline double string_at(double s, bool neck) { return (s - 1.5) * (neck ? .0098 : .0120); }

// Bends one finger (1 to 4) until its tip is at a place across the strings and in front of them. Gives the two angles.
inline std::pair<double, double> bend_to(const Fingers& hands, double k, int f, const Quat& held, const Vec& wrist, const Vec& want, const Vec& down, const Vec& in, double a0, double b0)
{
    const Vec(&v)[5] = hands.finger[f - 1];
    const Vec curl = Vec{.19 * k, .94, -.285}.unit() * k;
    const auto mirrored = [k](const Vec& p) { return Vec{k * p.x, p.y, p.z}; };
    const Vec root = wrist + turned(held, mirrored(v[0]) + mirrored(v[1])) - want;
    const auto off = [&](double a, double b) {
        const Vec d = root + turned(held, turned(about(curl, a), mirrored(v[2])) + turned(about(curl, a + b), mirrored(v[3])) + turned(about(curl, a + 1.7 * b), mirrored(v[4])));
        return std::pair{d.dot(down) * 1000, d.dot(in) * 1000}; // millimetres
    };
    double a = a0, b = b0;
    for (int n = 0; n < 7; ++n) { // Gauss and Newton; a little pull towards the usual shape keeps it from folding up
        const auto e = off(a, b), ea = off(a + 1, b), eb = off(a, b + 1);
        const double ax = ea.first - e.first, ay = ea.second - e.second, bx = eb.first - e.first, by = eb.second - e.second, pull = .004;
        const double m00 = ax * ax + ay * ay + pull, m01 = ax * bx + ay * by, m11 = bx * bx + by * by + pull, g0 = ax * e.first + ay * e.second + pull * (a - a0), g1 = bx * e.first + by * e.second + pull * (b - b0), det = m00 * m11 - m01 * m01;
        if (std::abs(det) < 1e-12)
            break;
        a = std::clamp(a - std::clamp((g0 * m11 - g1 * m01) / det, -18.0, 18.0), -25.0, 88.0), b = std::clamp(b - std::clamp((g1 * m00 - g0 * m01) / det, -18.0, 18.0), 2.0, 82.0);
    }
    return {a, b};
}
inline void bend(std::array<Quat, kBones>& turn, int hand, double k, int f, double a, double b)
{
    const Vec curl = Vec{.19 * k, .94, -.285}.unit() * k;
    const Quat held = turn[hand];
    const int bone = hand + f * 4;
    turn[bone] = held, turn[bone + 1] = (held * about(curl, a)).unit(), turn[bone + 2] = (held * about(curl, a + b)).unit(), turn[bone + 3] = (held * about(curl, a + 1.7 * b)).unit();
}

// Where one plucking finger is: across the strings and in front of them. `mine`: the notes it plays, in order.
struct Tip {
    double across = 0, front = 0;
};
inline Tip plucking(const std::vector<Pluck>& P, int finger, double t)
{
    constexpr Tip kAway{.0110, -.0120}, kOn{.0070, -kPad};
    const auto next = std::upper_bound(P.begin(), P.end(), t + .03, [](double v, const Pluck& p) { return v < p.t; });
    const Pluck *a = nullptr, *z = nullptr; // the last of this finger, and its next one; they take turns
    for (auto p = next; p != P.begin();)
        if (--p; (p - P.begin()) % 2 == finger) {
            a = &*p;
            break;
        }
    for (auto p = next; p != P.end(); ++p)
        if ((p - P.begin()) % 2 == finger) {
            z = &*p;
            break;
        }
    const auto mix2 = [](const Tip& p, const Tip& q, double w) { return Tip{p.across * (1 - w) + q.across * w, p.front * (1 - w) + q.front * w}; };
    const auto over = [](const Pluck& p, const Tip& q) { return Tip{string_at(p.string, false) + q.across, q.front}; };
    Tip o = z ? over(*z, kAway) : over(*a, kAway);
    if (a) {
        const double gap = z ? z->t - a->t : 9, u = t - a->t, lift = std::clamp(.45 * (gap - .17), .05, .16);
        const Tip through{-.0075 - .0035 * a->strong, -kPad};
        o = u < .05 ? mix2(over(*a, kOn), over(*a, through), smooth((u + .03) / .08)) : mix2(over(*a, through), z && gap < 1.2 ? over(*z, kAway) : over(*a, kAway), smooth((u - .05) / lift));
        if (z && gap >= 1.2)
            o = mix2(o, over(*z, kAway), smooth((u - gap + .6) / .35));
    }
    if (z) // back on the string just before the pull
        o = mix2(o, over(*z, kOn), smooth((t - z->t + .11) / .08));
    return o;
}

struct Slide { // how fast the other hand goes along the neck, picture by picture
    double at = 0, fast = 0;
    bool known = false;
};
inline void play_bass(Body& body, const std::vector<Pluck>& P, const Sitting& who, const Bones& bones, const Holding& h, const Fingers& hands, double t, double beat, Slide& slide)
{
    auto& turn = body.turn;
    const Quat hips = turn[0];
    const Vec down = turned(hips, h.down), in = turned(hips, h.in), neck = turned(hips, h.neck), at = turned(hips, h.at); // everything from the middle of the hips
    const auto place = [&](const Vec& p) { return at + down * p.x + in * p.y + neck * p.z; };
    Vec top = turned(hips, who.to_spine);
    for (int i = 0; i < 6; ++i)
        top = top + turned(turn[Spine0 + i], bones.spine[i]);
    const auto now = std::upper_bound(P.begin(), P.end(), t, [](double v, const Pluck& p) { return v < p.t; });
    // The plucking hand: over the string it plays, a little ahead of the note
    {
        const Pluck& a = now != P.begin() ? *(now - 1) : P.front();
        const Pluck& z = now != P.end() ? *now : P.back();
        const double gap = z.t - a.t, w = gap > .01 ? smooth((t - z.t + .05 + std::min(.22, .6 * gap)) / std::min(.22, .6 * gap)) : 1, s = string_at(a.string, false) * (1 - w) + string_at(z.string, false) * w;
        double pull = 0;
        for (auto p = now - std::min<ptrdiff_t>(3, now - P.begin()); p != P.end() && p->t < t + .2; ++p)
            pull += into(t - p->t - .03, .04, .09) * p->strong;
        const double k = -1, far_ = .006 * std::sin(2 * kPi * beat / 16);
        const Quat axes_ = axes(down, in, neck), held = (axes_ * about({0, 1, 0}, -2.5 * pull) * h.hand).unit();
        const Vec wrist = place({h.wrist.x + .8 * s - .003 * pull, h.wrist.y - .002 * pull, h.wrist.z + far_});
        const Vec s1 = top + turned(turn[Spine6], bones.right[0]) + turned(turn[RClavicle], bones.right[1]), e0 = turned(turn[RUpper], bones.right[2]), f0 = turned(turn[RUpper + 1], bones.right[3]), d = wrist - s1;
        const double l1 = e0.length(), l2 = f0.length(), r = std::min(d.length(), (l1 + l2) * .998), m = (l1 * l1 + r * r - l2 * l2) / (2 * r), up = std::sqrt(std::max(l1 * l1 - m * m, 0.0));
        const Vec way = d.unit(), before = (e0 + f0).unit(), side = turned(between(before, way), (e0 - before * e0.dot(before)).unit()), low = (kUp * -1 + way * kUp.dot(way)).unit(), out = (side + low * h.hang).unit(), e1 = way * m + out * up, f1 = way * r - e1, real = s1 + way * r;
        turn[RUpper] = (between(e0, e1) * turn[RUpper]).unit(), turn[RUpper + 1] = (between(f0, f1) * turn[RUpper + 1]).unit(), turn[RHand] = held;
        double two[2][2];
        for (int f = 0; f < 2; ++f) {
            const Tip tip = plucking(P, f, t);
            const auto [a1, b1] = bend_to(hands, k, f + 1, held, real, place({tip.across, kStringsIn + tip.front, 0}), down, in, 42, 34);
            bend(turn, RHand, k, f + 1, a1, b1), two[f][0] = a1, two[f][1] = b1;
        }
        bend(turn, RHand, k, 3, 46 + .30 * (two[1][0] - 42), 44 + .25 * (two[1][1] - 34)); // the other two go along a little
        bend(turn, RHand, k, 4, 50 + .15 * (two[1][0] - 42), 46 + .12 * (two[1][1] - 34));
        // The thumb rests on the pickup
        const auto mirrored = [k](const Vec& v) { return Vec{k * v.x, v.y, v.z}; };
        const Vec base = real + turned(held, mirrored(hands.thumb[0])), points = turned(held, mirrored(hands.thumb[1] + hands.thumb[2])).unit(), to = (place({-.0320, -.0250, h.wrist.z + .074}) - base).unit(), axis = points.cross(to);
        const double angle = std::min(std::atan2(axis.length(), points.dot(to)) * 180 / kPi, 45.0);
        const Quat more = about(axis, 8), first = (about(axis, angle - 8) * held).unit();
        turn[RHand + 1] = first, turn[RHand + 2] = (more * first).unit(), turn[RHand + 3] = (more * more * first).unit();
    }
    // The other hand: the arm stays as the pieces have it, one finger presses, the others wait over the strings
    {
        const Vec wrist = top + turned(turn[Spine6], bones.left[0]) + turned(turn[LClavicle], bones.left[1]) + turned(turn[LClavicle + 1], bones.left[2]) + turned(turn[LClavicle + 2], bones.left[3]);
        const int hand = LClavicle + 3;
        const double along = (wrist - at).dot(neck), speed = slide.known ? std::abs(along - slide.at) * kFps : 0;
        slide.fast += (smooth((speed - .05) / .20) - slide.fast) * (speed > .05 ? .5 : .28), slide.at = along, slide.known = true;
        for (int f = 1; f <= 4; ++f) {
            double down_ = 0, sum = 0, where = 0, under = 0;
            for (auto p = now - std::min<ptrdiff_t>(4, now - P.begin()); p != P.end() && p->t < t + .6; ++p) {
                const double in_ = smooth((t - p->t + .10) / .08), out_ = 1 - smooth((t - p->until) / .10);
                const double w = p->press == f ? std::min(in_, out_) : 0, close = std::exp(-std::pow(std::max({p->t - t, t - p->until, 0.0}) / .12, 2)) + 1e-6;
                down_ = std::max(down_, w), under = std::max(under, p->press > f ? std::min(in_, out_) : 0);
                where += close * string_at(p->string, true), sum += close;
            }
            const double reach_ = f == 4 ? .0030 : f == 3 ? -.0085 : -1, s = std::max(sum > 0 ? where / sum : 0, reach_ + (string_at(0, true) - reach_) * (f == 3 ? down_ : 0)), high = (.0115 + .0025 * (f - 1) + .002 * std::sin(t * 1.3 + f * 1.7)) * (1 - .55 * under);
            const double front = -kPad * .8 - high * (1 - down_) - .010 * slide.fast;
            const auto [a, b] = bend_to(hands, 1, f, turn[hand], wrist, place({s, kStringsIn + front, 0}), down, in, 38, 42);
            bend(turn, hand, 1, f, a, b);
        }
    }
}

} // namespace festival::moves
