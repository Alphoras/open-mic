#pragma once
// The drummer plays the song's own drums. clips/moves/songs.drums says for each song which hand hits what and when (clips/make_drums.py writes it).
// Here every stroke is worked out: the shoulder goes first, then the elbow, the hand and the stick, and the body leans into it.
// The trunk's own sway comes from the piece that was sampled before. Included by moves.h.

namespace festival::moves {

enum : int { AtSnare, AtFloor, AtRide, AtHat, AtCrash, kSpots, AtKick = kSpots, AtSide };
struct Hit {
    double t = 0;    // seconds into the song
    int at = 0;      // which drum
    double high = .1; // how high the stick comes from, metres
    double x = 0, y = 0, wide = 1, strong = 1; // where on the drum, how round its way, how much shoulder: no two are alike
};
struct Drums {
    std::array<std::vector<Hit>, 2> hands;           // left, right
    std::vector<std::pair<double, double>> kicks;    // when, how hard
    std::vector<std::pair<double, bool>> sides;      // from when on the right hand keeps time on the ride, or the left on the hi-hat
};
using DrumBook = std::map<std::string, std::vector<uint32_t>>;

// "OMDR", 1, how many songs; for each: the length of its name, the name, how many entries, the entries:
// milliseconds (20 bits), which drum (3), which hand (1: right), how high or how hard (8)
inline DrumBook read_drums(const std::filesystem::path& path)
{
    std::ifstream f(path, std::ios::binary);
    const std::string b(std::istreambuf_iterator<char>(f), {});
    DrumBook book;
    size_t at = 0;
    const auto number = [&] {
        uint32_t v = 0;
        if (at + 4 > b.size())
            throw std::runtime_error(path.filename().string() + " is damaged");
        std::memcpy(&v, b.data() + at, 4);
        at += 4;
        return v;
    };
    if (b.empty())
        return book; // then the drummer keeps to the pieces
    if (b.compare(0, 4, "OMDR") != 0)
        throw std::runtime_error(path.filename().string() + " is not one of ours");
    at = 4;
    if (number() != 1)
        throw std::runtime_error(path.filename().string() + " is of another version");
    for (uint32_t n = number(); n > 0; --n) {
        const uint32_t name = number();
        if (name > 64 || at + name > b.size())
            throw std::runtime_error(path.filename().string() + " is damaged");
        const std::string id = b.substr(at, name);
        at += name;
        const uint32_t count = number();
        if (count > 20000 || at + size_t{count} * 4 > b.size())
            throw std::runtime_error(path.filename().string() + " is damaged");
        auto& list = book[id];
        list.resize(count);
        std::memcpy(list.data(), b.data() + at, size_t{count} * 4);
        at += size_t{count} * 4;
    }
    return book;
}
// `from`: where the clip begins. Every hit goes onto its nearest picture, or the stick would turn round above the drum between two of them.
inline Drums drums_of(const std::vector<uint32_t>& list, Chance g, double from)
{
    Drums d;
    const auto near_middle = [&g](double most) { return (g.real(-1, 1) + g.real(-1, 1)) / 2 * most; };
    for (const uint32_t v : list) {
        const double t = from + std::round(((v & 0xFFFFF) / 1000.0 - from) * kFps) / kFps, much = (v >> 24) / 255.0;
        const int at = (v >> 20) & 7, right = (v >> 23) & 1;
        if (at == AtKick)
            d.kicks.emplace_back(t, much);
        else if (at == AtSide)
            d.sides.emplace_back(t, right == 1);
        else {
            Hit h{t, at, much * .5};
            h.x = near_middle(.030), h.y = near_middle(.030), h.wide = g.real(.75, 1.25), h.strong = g.real(.7, 1.3);
            d.hands[right].push_back(h);
        }
    }
    return d;
}

struct Sitting { // one body, from clips/skeleton.json; the grip from round_stick in clips/make_clips.py. Left, right.
    Vec pelvis, to_spine;
    double floor = 0;
    std::array<Vec, 2> hip, collar, wrist;      // from the pelvis, from Spine6, from the fist in the stick's own axes
    std::array<double, 5> length{};              // collarbone, upper arm, forearm, thigh, calf
    std::array<Quat, 2> grip;                    // the hand in the stick's axes
};
inline const Sitting kHimSits{{0, .0121, .0561}, {0, .0116, .0027}, -.9642, {{{.0929, -.0205, -.0938}, {-.0929, -.0205, -.0938}}}, {{{.0235, -.0323, -.0664}, {-.0235, -.0323, -.0664}}}, {{{-.0125, .1368, .0274}, {.0125, .1368, .0274}}},
                              {.1661, .2995, .2588, .4462, .4247}, {{{-.30351f, -.58039f, -.23141f, .71936f}, {-.30351f, .58039f, .23141f, .71936f}}}};
inline const Sitting kHerSits{{0, 0, -.0317}, {0, 0, .0116}, -.9819, {{{.0916, -.0040, -.0615}, {-.0916, -.0040, -.0615}}}, {{{.0274, -.0390, -.0367}, {-.0274, -.0390, -.0367}}}, {{{-.0147, .1378, .0136}, {.0147, .1378, .0136}}},
                              {.1327, .2718, .2633, .4178, .4147}, {{{-.32134f, -.60448f, -.15388f, .71251f}, {-.32137f, .60447f, .15391f, .71250f}}}};
inline const Vec kLeft{1, 0, 0}, kBack{0, 1, 0}, kUp{0, 0, 1};
// Where the sticks land on the game's kit, from the player's seat and over the floor: snare, floor tom, ride, hi-hat, crash. Then, for the left and the right
// hand, how the arm gets there: these were searched for together, so that wrist, elbow and shoulder bend as they do on a real, captured drummer.
struct Way {
    double x, y, z;  // the spot
    double lie;      // which way the stick lies: how far it comes from the left for every metre from behind
    double rise;     // how much higher the hand is than the tip
    double tilt;     // the palms look towards each other by so many degrees
    double elbow;    // the elbow, outwards from where it hangs: one place for each drum, so that it never jumps
    double left, back; // how much the metal or the skin rises there for every metre to the left and to the back: no hit is exactly on the spot
};
inline constexpr Way kWays[2][kSpots] = {{{.355, -.800, .6966, -.10, -.002, -10, -30, .123, -.218}, {}, {}, {.565, -.653, .7433, -.34, -.017, 22, -45, .128, .091}, {.505, -.755, 1.041, -.04, -.030, 32, -50, .212, -.483}},
                                         {{.255, -.688, .6599, -1.07, .038, 28, 33, .124, -.219}, {-.359, -.778, .6262, .03, .040, 27, -21, -.091, -.085}, {-.545, -.765, .9092, .10, .010, 35, -43, -.494, -.258}, {}, {}}};
// The ride is 2.5 cm lower than its metal: measured in the game, the tip stays that much higher there than in the clip (vise.log, "big cymbal")
inline constexpr Way kHisRide = {-.545, -.765, .9092, -.05, .010, 35, -20, -.494, -.258}; // longer arms: with hers his wrist would be hooked
inline constexpr double kTip = -.001; // the middle of the tip over what it hits
inline constexpr double kStick = .29;

inline Quat axes(const Vec& a, const Vec& b, const Vec& c) // a turn from its three columns
{
    const double t = a.x + b.y + c.z;
    Quat q;
    const auto f = [](double v) { return static_cast<float>(v); };
    if (t > 0) {
        const double s = std::sqrt(t + 1) * 2;
        q = {f((b.z - c.y) / s), f((c.x - a.z) / s), f((a.y - b.x) / s), f(s / 4)};
    } else if (a.x > b.y && a.x > c.z) {
        const double s = std::sqrt(std::max(1 + a.x - b.y - c.z, 1e-12)) * 2;
        q = {f(s / 4), f((b.x + a.y) / s), f((c.x + a.z) / s), f((b.z - c.y) / s)};
    } else if (b.y > c.z) {
        const double s = std::sqrt(std::max(1 + b.y - a.x - c.z, 1e-12)) * 2;
        q = {f((b.x + a.y) / s), f(s / 4), f((c.y + b.z) / s), f((c.x - a.z) / s)};
    } else {
        const double s = std::sqrt(std::max(1 + c.z - a.x - b.y, 1e-12)) * 2;
        q = {f((c.x + a.z) / s), f((c.y + b.z) / s), f(s / 4), f((a.y - b.x) / s)};
    }
    return q.unit();
}
inline Quat back_of(const Quat& q) { return {-q.x, -q.y, -q.z, q.w}; }
inline Quat frame(const Vec& d, const Vec& n) // as in make_clips.py: axes from a direction and a second one near a right angle to it
{
    const Vec a = d.unit(), c = a.cross(n).unit();
    return axes(a, c.cross(a), c);
}
inline std::pair<Vec, Vec> reach(const Vec& from, const Vec& to, double l1, double l2, const Vec& hint) // the joint between two bones, and the end
{
    const Vec d = to - from, way = d.unit();
    const double r = std::min(d.length(), (l1 + l2) * .995), k = (l1 * l1 + r * r - l2 * l2) / (2 * r), h = std::sqrt(std::max(l1 * l1 - k * k, 0.0));
    return {from + way * k + (hint - way * hint.dot(way)).unit() * h, from + way * r};
}

struct Girdle {
    double up = 3, ahead = 3; // degrees
};
// One arm, worked out from the hand: the shoulder moves on the chest, the elbow goes where `swing` (degrees outwards) lets it.
// `top`: where Spine6 is. The fingers are not touched.
inline void arm_to(std::array<Quat, kBones>& turn, int s, const Quat& chest, const Vec& top, const Sitting& who, const Girdle& g, const Vec& wrist, const Quat& held, double swing)
{
    const double k = s == 0 ? 1 : -1;
    const int collar = s == 0 ? LClavicle : RClavicle;
    const Quat round = (chest * about(kUp, -k * g.ahead)).unit(), girdle = (round * about(kBack, -k * g.up)).unit();
    const Vec rest0 = Vec{.996 * k, .05, -.067}.unit(), rest1 = Vec{.362 * k, .041, -.931}.unit(), rest2 = Vec{.285 * k, -.437, -.853}.unit(), palm = Vec{-.99 * k, .058, -.13}.unit();
    const Vec shoulder = top + turned(chest, who.collar[s]) + turned(girdle, rest0) * who.length[0];
    const Vec hint = Vec{.5 * k, 1, -.35}.unit(); // back, out and down: an arm that plays never points that way, so the elbow has one place only
    const auto straight = reach(shoulder, wrist, who.length[1], who.length[2], hint);
    const auto [elbow, end] = reach(shoulder, wrist, who.length[1], who.length[2], turned(about(straight.second - shoulder, k * swing), hint));
    const Vec u = (elbow - shoulder).unit(), f = (end - elbow).unit(), n0 = rest1.cross(rest2), n = u.cross(f);
    Quat fore = (frame(f, n) * back_of(frame(rest2, n0))).unit();
    // Half of the hand's turn about the forearm goes to the forearm, as in a real arm
    const Vec v0 = turned(fore, palm), v = (v0 - f * v0.dot(f)).unit(), w0 = turned(held, palm), w = w0 - f * w0.dot(f);
    if (w.length() > .15)
        fore = (about(f, std::clamp(std::atan2(v.cross(w.unit()).dot(f), v.dot(w.unit())) * 180 / kPi, -150.0, 150.0) * .5) * fore).unit();
    turn[collar] = girdle, turn[collar + 1] = (frame(u, n) * back_of(frame(rest1, n0))).unit(), turn[collar + 2] = fore, turn[collar + 3] = held;
}

// How high the stick is, s seconds after a hit, `gap` to the next one, which comes from `high`; the last came from `was`
inline double stick_height(double s, double gap, double high, double was)
{
    high = std::min(high, .05 + .62 * gap);
    const double fall = std::min(.090 + .24 * high, .45 * gap), wind = std::min(.20 + .75 * high, gap * .96), bounce = std::min({.028 + .20 * was, high, .35 * gap});
    double low = bounce * smooth(s / std::min(.10, .4 * gap));
    if (gap > .8 && s > .18)
        low += (std::min(.035, low) - low) * smooth((s - .18) / .35);
    if (s >= gap - fall) {
        const double u = (s - gap + fall) / fall;
        return high * (1 - u * u);
    }
    return low + (high - low) * smooth((s - (gap - wind)) / std::max(wind - fall, .02));
}
inline double into(double d, double rise, double fall) { return d > -3 * rise && d < 4 * fall ? std::exp(-std::pow(d / (d < 0 ? rise : fall), 2)) : 0; }

struct Stroke3 { // one hand just now
    Vec on;
    double up = 0, lead = 0, lie = 0, rise = 0, tilt = 0, swing = 0, elbow = 0, shoulder = 0, down = 0, back = 0, inward = 0, idle = 0;
};
inline Stroke3 stroke_at(const std::vector<Hit>& H, int hand, double t, bool his)
{
    Stroke3 o;
    const int first = hand == 0 ? AtHat : AtRide;
    const auto next = std::upper_bound(H.begin(), H.end(), t, [](double v, const Hit& h) { return v < h.t; });
    const Hit a = next != H.begin() ? *(next - 1) : Hit{t - 5, next != H.end() ? next->at : first}, z = next != H.end() ? *next : Hit{t + 5, a.at};
    const double gap = std::max(z.t - a.t, .02), u = t - a.t, then = next != H.end() && next + 1 != H.end() ? (next + 1)->t - z.t : 5, then_high = next != H.end() && next + 1 != H.end() ? (next + 1)->high : .1;
    const auto high = [&](double ahead) { return u + ahead < gap ? stick_height(u + ahead, gap, z.high, a.high) : stick_height(u + ahead - gap, std::max(then, .02), then_high, z.high); };
    const double fall = std::min(.10, .2 * gap), start = gap > .75 ? std::max(.05, gap - fall - .60) : .05 * gap, w = smooth((u - start) / std::max(gap - fall - start, .03));
    const auto way = [&](int at) -> const Way& { return his && hand == 1 && at == AtRide ? kHisRide : kWays[hand][at]; };
    const Way &p = way(a.at), &q = way(z.at);
    // Nothing to hit for a while: down into the lap, and up again in time
    if (gap > 4)
        o.idle = smooth((u - 1.1) / 1.2) * (1 - smooth((t - z.t + 1.7) / 1.1));
    const auto blend = [w](double v, double to) { return v * (1 - w) + to * w; };
    o.on = {blend(p.x + a.x, q.x + z.x), blend(p.y + a.y, q.y + z.y), blend(p.z + p.left * a.x + p.back * a.y, q.z + q.left * z.x + q.back * z.y)};
    if (a.at != z.at)
        o.on.z += .10 * std::sin(kPi * w); // over the rims on its way
    o.up = high(0), o.lead = high(.03);
    o.lie = blend(p.lie, q.lie), o.rise = blend(p.rise, q.rise), o.tilt = blend(p.tilt, q.tilt), o.swing = blend(p.elbow, q.elbow);
    o.back = .42 * o.up * z.wide, o.inward = .24 * o.up * z.wide;
    o.elbow = high(.075) / .33 * z.strong, o.shoulder = high(.11) / .33 * z.strong;
    for (auto h = next - std::min<ptrdiff_t>(3, next - H.begin()); h != H.end() && h->t < t + .2; ++h)
        o.down += into(t - h->t, .035, .14) * std::min(h->high, .36) / .36;
    return o;
}

// The pieces have a fixed drum part in them: what it did to the chest and the head is taken out, so that only the sway is left.
inline void only_sway(Body& b, double beat, bool calm, int samples)
{
    // Worked out where the samples are, and a straight line between: a calm piece turns towards the crash of whatever comes next, and lets go from one sample to the next
    const auto crash_at = [&](double at) {
        const double in = at - 16 * std::floor(at / 16);
        return smooth(std::max(0.0, 1 - (calm ? 16 - in : std::min(in, 16 - in)) / 1.2));
    };
    const double i = std::floor(beat * samples + 1e-9), f = std::clamp(beat * samples - i, 0.0, 1.0), crash = crash_at(i / samples) * (1 - f) + crash_at((i + 1) / samples) * f;
    b.turn[Spine6] = about(kUp, 9 * crash) * b.turn[Spine6] * about(kLeft, -(11 + 7 * crash));
    b.turn[Head] = about(kUp, 20 * crash) * b.turn[Head] * about(kLeft, -12);
}

inline void drum(Body& body, const Drums& d, const Sitting& who, double t, double beat)
{
    auto& turn = body.turn;
    const auto was = turn;
    const Quat sway = was[Spine6], gaze = was[Head];
    const std::array<Stroke3, 2> S{stroke_at(d.hands[0], 0, t, &who == &kHimSits), stroke_at(d.hands[1], 1, t, &who == &kHimSits)};
    // What the body does: into the snare, towards a crash, over to the hi-hat or the ride
    double snare = 0, left_crash = 0, right_crash = 0, kick = 0, lift = 0, down = 0;
    for (int s = 0; s < 2; ++s)
        for (auto h = std::lower_bound(d.hands[s].begin(), d.hands[s].end(), t - 1.7, [](const Hit& q, double v) { return q.t < v; }); h != d.hands[s].end() && h->t < t + .6; ++h) {
            if (h->at == AtSnare && h->high > .17)
                snare += into(t - h->t, .05, .16) * std::min(h->high, .36) / .36;
            else if (h->at != AtSnare && h->high >= .355)
                (s == 0 ? left_crash : right_crash) += into(t - h->t, .16, .40);
        }
    for (auto k = std::lower_bound(d.kicks.begin(), d.kicks.end(), t - .6, [](const auto& q, double v) { return q.first < v; }); k != d.kicks.end() && k->first < t + .3; ++k) {
        const double u = t - k->first;
        kick += into(u, .05, .12) * k->second;
        if (u > -.22 && u < -.05)
            lift = std::max(lift, std::pow(std::sin(kPi * (u + .22) / .17), 2) * (.6 + .4 * k->second));
        if (u > -.05 && u < .20)
            down = std::max(down, u < 0 ? smooth((u + .05) / .05) : 1 - smooth((u - .06) / .14));
    }
    double ride = 0;
    for (const auto& [from, on] : d.sides) { // over there before the bar begins
        const double w = smooth((t - from + .40) / .45);
        if (w <= 0)
            break;
        ride += ((on ? 1 : 0) - ride) * w;
    }
    const double apart = S[0].shoulder - S[1].shoulder, hit = S[0].down - S[1].down, slow = std::sin(kPi * beat / 2 + .4) * (.75 + .25 * std::sin(beat * .21));
    const double roll = -1.5 * apart + 1.5 * hit + 1.6 * slow, yaw = -1.5 * apart + 2 * hit + 1.3 * std::sin(kPi * beat / 4 + 1);
    const Quat chest = (about(kUp, -7 * right_crash + 7 * left_crash + 3 * (1 - ride) - 7 * ride - yaw) * about(kBack, roll) * sway * about(kLeft, 6 + 3.2 * snare + 1.4 * kick + 4 * (left_crash + right_crash) - 2 * std::max(S[0].shoulder, S[1].shoulder))).unit();
    const Quat head = (about(kUp, -16 * right_crash + 14 * left_crash + 7 * (1 - ride) - 3 * ride - .4 * yaw) * about(kBack, .35 * roll) * gaze * about(kLeft, 8 + 5 * snare - 4 * (left_crash + right_crash))).unit();
    const Quat pelvis = (about(kLeft, -3) * about(kBack, .22 * roll) * about(kLeft, 3) * was[0]).unit();
    body.root[0] += static_cast<float>(.010 * slow + .006 * hit);
    body.root[2] -= static_cast<float>(.006 * snare + .004 * kick);
    turn[0] = turn[1] = pelvis;
    for (int i = 0; i < 7; ++i)
        turn[Spine0 + i] = mix(pelvis, chest, std::min(1.f, (i + 1) / 3.f));
    turn[Neck0] = mix(chest, head, .25f), turn[Neck2] = mix(chest, head, .6f), turn[Head] = head;

    const Vec hips = who.pelvis + Vec{body.root[0], body.root[1], body.root[2]};
    Vec top = hips + turned(pelvis, who.to_spine);
    const Bones& bones = &who == &kHerSits ? kHer : kHim;
    for (int i = 0; i < 6; ++i)
        top = top + turned(turn[Spine0 + i], bones.spine[i]);
    for (int s = 0; s < 2; ++s) {
        const double k = s == 0 ? 1 : -1;
        const int hand = s == 0 ? LClavicle + 3 : RClavicle + 3;
        const Stroke3& o = S[s];
        const Vec flat = Vec{o.lie, 1, 0}.unit(), tip = o.on + kUp * (who.floor + kTip + o.up) + flat * o.back - kLeft * (k * o.inward);
        const double rise = std::clamp(o.on.z + who.floor + o.rise + o.lead * (.40 + .4 * std::min(o.lead, .35)) - tip.z, -.22, .22);
        const Vec plays = tip + flat * std::sqrt(kStick * kStick - rise * rise) + kUp * rise, points = (tip - plays).unit();
        // In the lap: the fist on the thigh, the stick across it; sometimes it taps along
        const double taps = std::max(0.0, std::sin(beat * .19 + s * 2.1)) * std::pow((1 + std::cos(2 * kPi * (beat / (s == 0 ? 2 : 1) - .5 * (s == 0)))) / 2, 3);
        const Vec lap{s == 0 ? .185 : -.125, -.300, who.floor + .665}, lies = Vec{-.50 * k, -.86, -.03 + .10 * taps}.unit();
        const Vec fist = plays * (1 - o.idle) + lap * o.idle + Vec{0, .05, .07} * std::sin(kPi * o.idle), along = (points * (1 - o.idle) + lies * o.idle).unit(), side = along.cross(kUp).unit();
        const Quat stick = (about(along, k * (o.tilt * (1 - o.idle) + 12 * o.idle)) * axes(side * -1, along * -1, side.cross(along))).unit(), held = (stick * who.grip[s]).unit();
        const Vec wrist = fist + turned(stick, who.wrist[s]);
        arm_to(turn, s, chest, top, who, {3 + 15 * o.shoulder - 7 * o.down, 3 - 7 * o.shoulder + 11 * o.down}, wrist, held, o.swing * (1 - o.idle) + 12 * o.elbow - 6 * o.down);
        for (int b = hand + 1; b < hand + 20; ++b) // the fingers stay round the stick
            turn[b] = (held * back_of(was[hand]) * was[b]).unit();
    }
    // Feet: the right on the kick's pedal, the left heel keeps time on the hi-hat's
    const double heel = (1 + std::cos(2 * kPi * beat)) / 2;
    for (int s = 0; s < 2; ++s) {
        const int thigh = s == 0 ? LThigh : RThigh;
        const double k = s == 0 ? 1 : -1, pitch = s == 0 ? 4 + 7 * (1 - heel) : 13 - 12 * down;
        const Vec ankle{s == 0 ? .31 : -.07, s == 0 ? -.41 : -.48, who.floor + .082 + .0012 * pitch + (s == 0 ? 0 : .040 * lift)}, rest1 = Vec{.114 * k, .005, -.993}.unit(), rest2 = Vec{.072 * k, .08, -.994}.unit(), side0{-1, 0, 0};
        const Quat way = about(kUp, s == 0 ? 14 : -8);
        const Vec hint = turned(way, {0, -1, 1.2}), from = hips + turned(pelvis, who.hip[s]), side = hint.cross(kUp);
        const auto [knee, end] = reach(from, ankle, who.length[3], who.length[4], hint);
        turn[thigh] = (frame(knee - from, side) * back_of(frame(rest1, side0))).unit();
        turn[thigh + 1] = (frame(end - knee, side) * back_of(frame(rest2, side0))).unit();
        turn[thigh + 2] = (way * about(kLeft, pitch)).unit(), turn[thigh + 3] = way;
    }
}

} // namespace festival::moves
