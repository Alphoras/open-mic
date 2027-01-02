#pragma once
// The keyboard player. What both hands play is made up for every song: chords, broken chords and melodies, calm or wild as the song is there. The right
// hand goes with the song's notes, the left with its kick drum. Every finger finds its own key; a hand near the keys, hanging upper arms, a high
// wrist and palms that look a little outwards are as measured on a real, captured pianist. Legs, hips and the sway come from the pieces. Included by moves.h.

namespace festival::moves {

struct Press { // what one hand does at one moment
    double t = 0, until = 0;       // seconds into the song: down, and up again
    double x = 0, in = 0;          // where the middle of the hand is: to the player's left, and how travel into the keys
    double wide = 1, strong = .5;  // how travel the fingers are spread, how hard
    unsigned fingers = 0;          // one bit for each, the thumb first
};
using Score = std::array<std::vector<Press>, 2>; // left, right

inline constexpr double kKey = .0267, kKeysTop = .953, kKeysFront = -.33; // the game's keyboard: a white key's width, over the floor, from the player

inline Score score_of(const Request& r, const std::vector<double>& loud, const std::vector<std::pair<double, double>>& kicks, Chance g)
{
    Score out;
    const double beat = 60 / r.bpm, step = beat / 4;
    const auto picture = [&r](double t) { return r.from + std::round((t - r.from) * kFps) / kFps; }; // the finger lands on a picture, not between two
    std::map<int, double> notes;
    for (const Note& n : r.notes)
        notes[n.at] = std::max(notes[n.at], n.held);
    // Two rounds of four chords, which come back all through the song
    int chords[2][4][2];
    for (auto& round : chords) {
        int left = g.whole(5), right = g.whole(5);
        for (auto& c : round) {
            c[0] = left, c[1] = right;
            left = std::clamp(left + (g.whole(2) ? 1 : -1) * (1 + g.whole(3)), 0, 5);
            right = std::clamp(right + (g.whole(2) ? 1 : -1) * (1 + g.whole(2)), 0, 5);
        }
    }
    static constexpr unsigned kShapes[] = {0b10101, 0b10011, 0b01101, 0b10110, 0b10111, 0b11010};
    enum { Hold, Comp, Broken, Melody };
    const int bars = static_cast<int>(loud.size()), first = static_cast<int>(std::floor((r.from - r.first_beat) / beat / 4)), last = static_cast<int>(std::ceil((r.to - r.first_beat) / beat / 4));
    int style = Hold, before = -1, finger = 2, up = 1, melody_at = 2;
    unsigned shape = kShapes[0];
    size_t kick = 0;
    for (int b = std::max(first, 0); b < std::min(last, bars); ++b) {
        const double e = loud[b], a = r.first_beat + b * 4 * beat;
        if (b % 4 == 0) {
            const double want[4] = {e < .5 ? 6.0 : e < .8 ? 1.5 : .3, e < .5 ? 0.0 : 5.0, e < .5 ? 4.0 : 2.5, e < .5 ? .5 : 3.0};
            double sum = 0;
            for (int i = 0; i < 4; ++i)
                sum += i == before ? 0 : want[i];
            double x = g.real(0, sum);
            for (style = 0; style < 3; ++style)
                if (style != before && (x -= want[style]) <= 0)
                    break;
            if (style == before)
                style = (style + 1) % 4;
            before = style;
        }
        const auto& c = chords[b / 8 % 2][b % 4];
        const double lx = .095 + c[0] * kKey, rx = -.075 - c[1] * kKey, hard = .35 + .5 * std::clamp(e, 0.0, 1.1);
        if (g.real(0, 1) < .5)
            shape = kShapes[g.whole(6)];
        const auto add = [&](int s, double at, double until, double x, unsigned fingers, double wide, double strong) {
            Press p{picture(at), 0, x, .035 + g.real(-.012, .03), wide * g.real(.94, 1.06), strong * g.real(.8, 1.2), fingers};
            p.until = std::max(until, p.t + .09);
            auto& list = out[s];
            while (!list.empty() && p.t - list.back().t < .10 + 1.1 * std::abs(p.x - list.back().x)) { // no time to get there: the chord of a new bar is worth more than the last small note before it
                if (list.back().t >= a - .06)
                    return;
                list.pop_back();
            }
            if (!list.empty())
                list.back().until = std::min(list.back().until, p.t - .02);
            list.push_back(p);
        };
        // The left hand
        while (kick < kicks.size() && kicks[kick].first < a - .06)
            ++kick;
        if (style == Hold || e < .5)
            add(0, a, a + 3.7 * beat, lx, e < .5 ? 0b10001 : 0b10101, 1, hard * .8);
        else {
            std::vector<double> at;
            for (size_t i = kick; i < kicks.size() && kicks[i].first < a + 4 * beat - .06; ++i)
                if (at.empty() || kicks[i].first - at.back() > .9 * beat)
                    at.push_back(kicks[i].first);
            if (at.empty())
                at = {a, a + 2 * beat};
            for (size_t i = 0; i < at.size(); ++i) {
                const double next = i + 1 < at.size() ? at[i + 1] : a + 4 * beat;
                const bool octave = style == Comp && e > .8;
                add(0, at[i], octave ? at[i] + .55 * (next - at[i]) : next - .08, lx, octave ? 0b10001 : 0b10000, octave ? 1.5 : 1.15, hard);
                if (!octave && next - at[i] > 1.6 * beat && g.real(0, 1) < .7)
                    add(0, at[i] + beat, next - .08, lx, i % 2 ? 0b00101 : 0b00010, 1.15, hard * .6);
            }
        }
        // The right hand
        std::vector<std::pair<double, double>> here; // the song's notes in this bar: when, how long
        for (auto n = notes.lower_bound(b * 16); n != notes.end() && n->first < b * 16 + 16; ++n)
            here.emplace_back(r.first_beat + n->first * step, n->second * beat);
        if (style == Hold) {
            const bool two = g.real(0, 1) < .55;
            add(1, a, a + (two ? 1.85 : 3.7) * beat, rx, shape, 1, hard * .8);
            if (two)
                add(1, a + 2 * beat, a + 3.75 * beat, rx - (g.whole(3) - 1) * kKey, kShapes[g.whole(6)], 1, hard * .7);
        } else if (style == Comp) {
            std::vector<double> at;
            for (const auto& [t, held] : here)
                if (std::lround((t - a) / step) % 2 == 0 && (at.empty() || t - at.back() > std::max(.34, .9 * beat)))
                    at.push_back(t);
            if (at.size() < 2)
                at = b % 2 ? std::vector<double>{a, a + 1.5 * beat, a + 3 * beat} : std::vector<double>{a + .5 * beat, a + 1.5 * beat, a + 2.5 * beat};
            for (size_t i = 0; i < at.size(); ++i) {
                const double next = i + 1 < at.size() ? at[i + 1] : a + 4 * beat;
                add(1, at[i], at[i] + (g.real(0, 1) < .6 ? .45 : .85) * std::min(next - at[i], 1.5), rx, shape, 1, hard * (i ? .9 : 1.1));
            }
        } else if (style == Broken) {
            static constexpr int kWay[2][8] = {{0, 1, 2, 4, 2, 1, 2, 4}, {4, 2, 1, 0, 1, 2, 4, 2}};
            const int n = beat < .40 ? 4 : 8;
            for (int i = 0; i < n; ++i)
                add(1, a + i * 4 * beat / n, a + (i + 1.05) * 4 * beat / n, rx, 1u << kWay[b % 4 / 2][i * 8 / n], 1.15, hard * (i % 4 ? .5 : .75));
        } else {
            if (here.size() < 3)
                for (here.clear(); here.size() < 6;)
                    here.emplace_back(a + here.size() * .5 * beat, .4 * beat);
            double before_t = -9;
            for (size_t i = 0; i < here.size(); ++i) {
                const double t = here[i].first;
                if (t - before_t < .13)
                    continue;
                before_t = t;
                if (g.real(0, 1) < .25)
                    up = -up;
                finger += up * (g.real(0, 1) < .75 ? 1 : 2);
                if (finger > 4 || finger < 0) { // the thumb goes under, and the hand goes on from there
                    melody_at = std::clamp(melody_at + (finger > 4 ? 3 : -3), 0, 7);
                    finger = finger > 4 ? 1 : 3;
                    if (melody_at == 0 || melody_at == 7)
                        up = melody_at ? -1 : 1;
                }
                const double next = i + 1 < here.size() ? here[i + 1].first : a + 4 * beat;
                add(1, t, std::max(t + here[i].second, t + .9 * std::min(next - t, .8)), -.055 - melody_at * kKey, 1u << finger, 1, hard * (i ? .6 : .85));
            }
        }
    }
    for (int s = 0; s < 2; ++s) // where the last chord rang out
        if (out[s].empty())
            out[s].push_back({r.from - 9, r.from - 8, s ? -.13 : .15, .04, 1, .3, 0});
    return out;
}

struct Fingers { // how the joints of a left hand follow each other, in the clip file's own hand; the right is its mirror image. From clips/skeleton.json.
    Vec thumb[4], finger[4][5];
};
inline const Fingers kHisHand{{{-.0201, -.0274, -.0076}, {-.0122, -.0398, -.0322}, {-.0084, -.0193, -.0246}, {-.0067, -.0155, -.0197}},
                              {{{-.0001, -.0271, -.0111}, {-.0001, -.0330, -.0653}, {-.0091, -.0154, -.0425}, {-.0174, -.0015, -.0182}, {-.0145, -.0013, -.0152}},
                               {{.0058, -.0160, -.0186}, {.0034, -.0198, -.0669}, {-.0106, -.0101, -.0466}, {-.0218, .0002, -.0211}, {-.0151, .0001, -.0146}},
                               {{.0102, -.0014, -.0218}, {-.0017, -.0079, -.0637}, {-.0085, -.0036, -.0458}, {-.0188, -.0009, -.0224}, {-.0135, -.0006, -.0161}},
                               {{.0070, .0152, -.0245}, {-.0017, .0003, -.0602}, {-.0102, .0043, -.0366}, {-.0114, .0007, -.0186}, {-.0110, .0007, -.0179}}}};
inline const Fingers kHerHand{{{-.0190, -.0179, -.0128}, {-.0146, -.0370, -.0224}, {-.0119, -.0172, -.0229}, {-.0100, -.0144, -.0192}},
                              {{{-.0043, -.0168, -.0137}, {.0050, -.0347, -.0504}, {-.0124, -.0155, -.0382}, {-.0153, -.0028, -.0177}, {-.0136, -.0025, -.0158}},
                               {{-.0008, -.0077, -.0172}, {.0086, -.0226, -.0552}, {-.0099, -.0139, -.0432}, {-.0173, -.0038, -.0206}, {-.0134, -.0029, -.0159}},
                               {{.0020, .0011, -.0189}, {.0060, -.0127, -.0585}, {-.0058, -.0067, -.0372}, {-.0164, -.0028, -.0198}, {-.0133, -.0022, -.0161}},
                               {{.0027, .0111, -.0223}, {.0036, -.0045, -.0584}, {-.0033, .0017, -.0284}, {-.0101, .0002, -.0175}, {-.0105, .0002, -.0182}}}};

struct Touch { // one hand just now
    double x = 0, in = 0, wide = 1, lift = 0, push = 0, weight = 0, lean = 0;
    std::array<double, 5> over{}; // each fingertip over its key
};
inline Touch touch_at(const std::vector<Press>& P, double t)
{
    Touch o;
    const auto next = std::upper_bound(P.begin(), P.end(), t, [](double v, const Press& p) { return v < p.t; });
    const Press& a = next != P.begin() ? *(next - 1) : P.front();
    const Press& z = next != P.end() ? *next : P.back();
    const double gap = z.t - a.t, travel = std::abs(z.x - a.x) + .5 * std::abs(z.in - a.in);
    double w = 1;
    if (gap > .01 && t >= a.t) { // the hand lets go as late as it can, and is there just before the key goes down
        const double way = std::clamp(.12 + 2.2 * travel, .10, .45), end = z.t - std::min(.045, .2 * gap), from = std::max(a.t + .25 * gap, std::min(end - way, std::max(a.until, end - 2 * way)));
        w = smooth((t - from) / std::max(end - from, .02));
    }
    o.x = a.x * (1 - w) + z.x * w, o.in = a.in * (1 - w) + z.in * w, o.wide = a.wide * (1 - w) + z.wide * w;
    const double free = z.t - a.until;
    if (t > a.until && t < z.t && free > .06) { // up and down again: higher for a hard one and a long way
        const double high = std::min(.010 + .045 * std::min(free, .5) * 2 * (.4 + z.strong) * .8 + .12 * travel, .045) * smooth(free / .22), u = (t - a.until) / free, top = free > .9 ? 1 - .5 / free : .55;
        o.lift = high * (u < top ? smooth(u / top) * (free > .9 ? .12 + .88 * smooth((u - top + .35 / free) / (.35 / free)) : 1) : 1 - std::pow((u - top) / (1 - top), 2));
    }
    for (auto p = next - std::min<ptrdiff_t>(3, next - P.begin()); p != P.end() && p->t < t + .35; ++p)
        o.push += into(t - p->t, .035, .13) * p->strong;
    for (auto p = P.begin() + std::max<ptrdiff_t>(0, next - P.begin() - 8); p != P.end() && p->t < t + .6; ++p) // the body is heavier than a hand: it begins sooner and takes longer
        o.weight += into(t - p->t, .13, .30) * p->strong * p->strong * 1.4;
    o.weight = 1 - std::exp(-o.weight);
    // Each finger: on its key, or a little over it; before it strikes it goes up
    for (int f = 0; f < 5; ++f) {
        double down = 0, high = 0;
        for (auto p = next - std::min<ptrdiff_t>(3, next - P.begin()); p != P.end() && p->t < t + .35; ++p) {
            if (!(p->fingers >> f & 1))
                continue;
            const double d = t - p->t;
            down = std::max(down, d < 0 ? smooth((d + .07) / .07) : 1 - smooth((t - p->until) / .09));
            high = std::max(high, d < -.03 && d > -.24 ? std::pow(std::sin(kPi * (d + .24) / .21), 2) * (.5 + .7 * p->strong) : 0);
            o.lean += (f - 2) * down * .5;
        }
        const double rest = .0025 + .0025 * std::sin(t * (1.1 + .23 * f) + f * 1.9) + (f == 4 ? .002 : 0);
        o.over[f] = (rest + .013 * high) * (1 - down);
    }
    return o;
}

inline constexpr double kWristBends = 22; // degrees sideways a wrist gets near to, and never beyond
inline void play_keys(Body& body, const Score& score, const Sitting& who, const Fingers& hands, double t, double beat, const Quat& sways = {})
{
    auto& turn = body.turn;
    const std::array<Touch, 2> S{touch_at(score[0], t), touch_at(score[1], t)};
    const double middle = (S[0].x + S[1].x) / 2, push = S[0].weight + S[1].weight, apart = S[0].weight - S[1].weight, lift = std::max(S[0].lift, S[1].lift) / .045, slow = std::sin(kPi * beat / 4 + .7) * (.7 + .3 * std::sin(beat * .17));
    // The body goes along with the hands: over to where they are, into a strong chord, back before it
    const Quat all = about(kUp, 24 * middle + 1.5 * apart) * about(kBack, 42 * middle + 2.5 * apart + 2.0 * slow) * about(kLeft, 1 + 3.2 * push - 2.5 * lift + 1.2 * std::sin(kPi * beat / 8)) * sways, none{};
    // The groove of the pieces twists the chest far more than somebody does who plays keys: half of it goes, and the head stays where it looks
    const Vec before = turned(turn[Spine6], kBack);
    const Quat less = about(kUp, -.35 * std::atan2(-before.x, before.y) * 180 / kPi);
    for (int b = Spine0; b < Head; ++b)
        turn[b] = (mix(none, less, b == Spine0 ? .2f : b == Spine0 + 1 ? .5f : b == Spine0 + 2 ? .75f : b == Neck0 ? .7f : b > Neck0 ? .35f : 1.f) * turn[b]).unit();
    for (int b = Spine0; b < LClavicle; ++b)
        turn[b] = (mix(none, all, b == Spine0 ? .33f : b == Spine1 ? .67f : b == Neck0 ? .8f : b == Neck2 ? .6f : b == Head ? .45f : 1.f) * turn[b]).unit();
    const Quat chest = turn[Spine6];
    Vec top = who.pelvis + Vec{body.root[0], body.root[1], body.root[2]} + turned(turn[0], who.to_spine);
    const Bones& bones = &who == &kHerSits ? kHer : kHim;
    for (int i = 0; i < 6; ++i)
        top = top + turned(turn[Spine0 + i], bones.spine[i]);
    const double floor = who.floor;
    for (int s = 0; s < 2; ++s) {
        const double k = s == 0 ? 1 : -1, high = S[s].lift / .045;
        const int hand = s == 0 ? LClavicle + 3 : RClavicle + 3;
        const Touch& o = S[s];
        const auto mirrored = [k](const Vec& v) { return Vec{k * v.x, v.y, v.z}; };
        const Vec curl = Vec{.19 * k, .94, -.285}.unit() * k, palm = Vec{-.99 * k, .058, -.13}.unit(), rest = Vec{.099 * k, -.384, -.918}.unit();
        // The hand slopes down to the keys from a high wrist; it turns outwards the nearer it is to the middle
        const double slope = (-15 - 14 * high + 5 * o.push) * kPi / 180;
        const double likes = (4 - 60 * (k * o.x - .15)) * kPi / 180;
        double out = likes;
        Vec way, mid, wrist;
        Quat held;
        const double skin = .007, keys = floor + kKeysTop + skin;
        const auto tip_of = [&](int f, double a, double b, double aside) { // in the hand's own axes
            const Vec(&v)[5] = hands.finger[f];
            const Quat fan = about(palm, aside);
            return mirrored(v[0]) + mirrored(v[1]) + turned(about(curl, a) * fan, mirrored(v[2])) + turned(about(curl, a + b) * fan, mirrored(v[3])) + turned(about(curl, a + 1.7 * b) * fan, mirrored(v[4]));
        };
        const auto second = [](double a) { return std::clamp(8 + .45 * (a - 18), -4.0, 40.0); };
        // Near the middle the forearms come in from both sides: then the hand goes along with its forearm, or the wrist would have a kink in it
        for (int again = 0; again < 3; ++again) {
            if (again) {
                const Vec fore = turned(turn[hand - 1], Vec{.285 * k, -.437, -.853}.unit());
                const double in = std::atan2(-k * fore.x, -fore.y), bent = std::max(in + likes, 0.0) / (kWristBends * kPi / 180);
                out = (in + likes) / std::cbrt(1 + bent * bent * bent) - in;
            }
            way = Vec{k * std::sin(out) * std::cos(slope), -std::cos(out) * std::cos(slope), std::sin(slope)};
            const Vec down = (kUp * -1 - way * (kUp * -1).dot(way)).unit();
            const Vec looks = turned(about(way, -k * (15 - 2.2 * o.lean)), down);
            held = (frame(way, looks) * back_of(frame(rest, palm))).unit();
            mid = Vec{};
            for (int f = 0; f < 4; ++f)
                mid = mid + turned(held, tip_of(f, 18, second(18), 0)) * .25;
            wrist = Vec{o.x, kKeysFront - o.in, keys + .004 + o.lift - .006 * std::min(o.push, 1.0)} - mid;
            arm_to(turn, s, chest, top, who, {2 + 9 * high - 3 * o.push, 3 + 3 * o.push}, wrist, held, 0);
        }
        for (int f = 0; f < 4; ++f) {
            const double want = keys + o.lift * .8 + o.over[f + 1], across = o.x + k * (f - 1) * kKey * o.wide;
            // Sideways first, then down: both by halving or by the slope
            const double x0 = (wrist + turned(held, tip_of(f, 18, second(18), 0))).x, x1 = (wrist + turned(held, tip_of(f, 18, second(18), 10))).x;
            const double aside = std::abs(x1 - x0) > 1e-4 ? std::clamp((across - x0) / (x1 - x0) * 10, -13.0, 13.0) : 0;
            const auto over = [&](double a) { return (wrist + turned(held, tip_of(f, a, second(a), aside))).z - want; };
            double a = -24, here = over(a); // closes until it touches; one that cannot reach goes as low as it gets
            for (double to = a + 6; here > 0 && to <= 66; to += 6) {
                const double there = over(to);
                if (there >= here)
                    break;
                a = there > 0 ? to : a + 6 * here / (here - there), here = there;
            }
            const double b = second(a);
            const Quat fan = about(palm, aside);
            const int bone = hand + 4 + f * 4;
            turn[bone] = held;
            turn[bone + 1] = (held * about(curl, a) * fan).unit(), turn[bone + 2] = (held * about(curl, a + b) * fan).unit(), turn[bone + 3] = (held * about(curl, a + 1.7 * b) * fan).unit();
        }
        // The thumb points at its key from its root
        const Vec root = wrist + turned(held, mirrored(hands.thumb[0])), now = turned(held, mirrored(hands.thumb[1] + hands.thumb[2])).unit();
        const double length = hands.thumb[1].length() + hands.thumb[2].length() + hands.thumb[3].length() - .004, dx = o.x - k * 2 * kKey * o.wide - root.x, dz = keys + o.lift * .8 + o.over[0] + .002 - root.z;
        const Vec to = Vec{dx, -std::sqrt(std::max(length * length - dx * dx - dz * dz, .0004)), dz}.unit(), axis = now.cross(to);
        const double angle = std::min(std::atan2(axis.length(), now.dot(to)) * 180 / kPi, 55.0);
        const Quat more = about(axis, 8), base = (about(axis, angle - 8) * held).unit();
        turn[hand + 1] = base, turn[hand + 2] = (more * base).unit(), turn[hand + 3] = (more * more * base).unit();
    }
}

} // namespace festival::moves
