-- The stage of Festival: finds room for it, builds it out of the game's own props, hangs the
-- instruments on the band, lights it, and takes everything away again.
--
-- Stage directions: `r` is metres to the band's right of the middle, `f` metres towards the crowd,
-- `up` metres over the floor there. Every prop used here has its front on its own -y side.

local PLACES = require("festival_band_places")

type V = { number }
type M = { { number } } -- columns are axes: m[row][column]
type Item = {
    names: { string }, -- the first the game knows is used
    r: number?, f: number?, up: number?,
    turn: number?, -- degrees away from facing the crowd
    ground: boolean?, -- stands on the ground, not on the deck
    key: string?, -- the script asks for it by this name; it is not placed
    need: boolean?,
    real: boolean?, -- also on the stages the map has already
}

local DECK_WIDTH, DECK_DEPTH, DECK_HEIGHT = 12.18, 5.30, 0.518
local WAIT, GIVE_UP = 7, 20 -- seconds for the props to come; when a late one is no longer waited for

local ITEMS: { Item } = {
    { names = { "prop_am_container_flatrack_lowered" }, key = "deck1" },
    { names = { "prop_am_container_flatrack_lowered" }, key = "deck2" },
    { names = { "prop_am_guitar_electric_02a", "prop_am_guitar_electric_01a" }, key = "guitar" },
    { names = { "prop_am_guitar_bass_01a", "prop_am_guitar_electric_01a" }, key = "bass" },
    { names = { "prop_am_drum_stick_01a" }, key = "stick-L" },
    { names = { "prop_am_drum_stick_01a" }, key = "stick-R" },
    { names = { "prop_am_drum_kit_01a" }, r = 0, f = -1.30, key = "kit", real = true },
    { names = { "prop_am_table_makeup_stool_01a" }, r = PLACES.drum_seat[1], f = -1.30 - PLACES.drum_seat[2] - 0.03, real = true },
    { names = { "prop_am_piano_keyboard_02a" }, r = 3.45, f = -0.55, turn = 180, key = "board", real = true },
    { names = { "prop_am_scaffold_screen_01a" }, r = 0, f = -4.1, ground = true },
    { names = { "prop_am_scaffold_screen_01a" }, r = -5.3, f = -3.9, turn = 14, ground = true },
    { names = { "prop_am_scaffold_screen_01a" }, r = 5.3, f = -3.9, turn = -14, ground = true },
    { names = { "prop_am_guitar_amp_02a" }, r = -2.6, f = -1.9 },
    { names = { "prop_am_guitar_amp_02a" }, r = 1.9, f = -2.2 },
    { names = { "prop_am_speaker_stage_02a" }, r = -5.55, f = 1.9, turn = 8 },
    { names = { "prop_am_speaker_stage_02a" }, r = -4.95, f = 1.95, turn = 4 },
    { names = { "prop_am_speaker_stage_02a" }, r = 5.55, f = 1.9, turn = -8 },
    { names = { "prop_am_speaker_stage_02a" }, r = 4.95, f = 1.95, turn = -4 },
    { names = { "prop_am_microphone_stand_01a" }, r = 0.0, f = 1.65, key = "mic", real = true }, -- in the middle, or it hides a face from some camera
    { names = { "prop_am_stage_light_02a", "prop_am_stage_light_01a" }, r = -4.3, f = -2.3 },
    { names = { "prop_am_stage_light_02a", "prop_am_stage_light_01a" }, r = -1.5, f = -2.4 },
    { names = { "prop_am_stage_light_02a", "prop_am_stage_light_01a" }, r = 2.8, f = -2.4 },
    { names = { "prop_am_stage_light_02a", "prop_am_stage_light_01a" }, r = 4.8, f = -2.3 },
    { names = { "prop_am_stage_light_02a", "prop_am_stage_light_01a" }, r = -4.5, f = 0.4, key = "spark1", real = true },
    { names = { "prop_am_stage_light_02a", "prop_am_stage_light_01a" }, r = 4.5, f = 0.4, key = "spark2", real = true },
    { names = { "prop_am_barrier_metal_01a" }, r = -3.5, f = 4.15, ground = true },
    { names = { "prop_am_barrier_metal_01a" }, r = -1.17, f = 4.15, ground = true },
    { names = { "prop_am_barrier_metal_01a" }, r = 1.17, f = 4.15, ground = true },
    { names = { "prop_am_barrier_metal_01a" }, r = 3.5, f = 4.15, ground = true },
}
-- where the band stands
local MARKS = {
    player = { -1.30, 0.95 },
    partner = { 1.30, 0.95 },
    drums = { PLACES.drum_seat[1], -1.30 - PLACES.drum_seat[2] },
    keys = { 3.45, -0.55 - PLACES.keys_ahead },
}
local USUAL = {}
for role, m in pairs(MARKS) do
    USUAL[role] = { m[1], m[2] }
end
local LAMPS = { -- r, f, up, colour
    { -3.6, 1.6, 3.2, 1 }, { -1.1, 2.0, 3.4, 2 }, { 1.4, 2.0, 3.4, 3 }, { 3.8, 1.6, 3.2, 1 },
    { -4.3, -2.1, 0.8, 3 }, { -1.5, -2.2, 0.8, 1 }, { 2.8, -2.2, 0.8, 2 }, { 4.8, -2.1, 0.8, 3 },
}
local LAMP_RANGE, LAMP_POWER = 7.0, 60.0
-- A steady warm light before everyone who plays, as high as a face: the coloured ones come from above and leave faces black at night
local FRONT = { ahead = 1.9, up = 2.0, colour = { 255, 218, 180 }, range = 6.0, power = 210.0 }
local COLOURS = { -- by multiplier: three colours that take turns
    { { 90, 120, 255 }, { 150, 90, 255 }, { 70, 170, 255 } },
    { { 60, 200, 255 }, { 120, 100, 255 }, { 60, 255, 190 } },
    { { 255, 80, 190 }, { 130, 90, 255 }, { 80, 200, 255 } },
    { { 255, 150, 40 }, { 255, 60, 150 }, { 255, 215, 70 } },
    { { 255, 225, 150 }, { 255, 170, 40 }, { 255, 255, 255 } }, -- overdrive
}
-- The game's own effects: the file, the effect, and how big it is shown. What is not there is replaced by the next one.
local FOUNTAIN = { { "anm_fire", "anm_fire_dj_pyro", 1.0 }, { "core", "ent_anm_electric_sparks_burst_loop", 1.6 } }
-- The two machines the sparks come out of (r, f), one on either side of the band: a light that looks straight up stands in for them
local SPARKERS = { spark1 = -1, spark2 = 1 }
local BESIDE, BESIDE_SMALL, FRONT_SMALL = { 4.5, 0.4 }, { 2.7, 0.3 }, { 2.2, 1.0 } -- the last where the second has no floor
local MUZZLE = 0.33 -- metres over the floor
local SPARK_LIGHT = { colour = { 255, 190, 105 }, up = 1.3, range = 7.0, power = 130.0, fades = 1.3 }

-- ---------------------------------------------------------------------------
-- Vectors and turns
-- ---------------------------------------------------------------------------

local function sub(a: V, b: V): V
    return { a[1] - b[1], a[2] - b[2], a[3] - b[3] }
end
local function add(a: V, b: V, k: number): V
    return { a[1] + b[1] * k, a[2] + b[2] * k, a[3] + b[3] * k }
end
local function dot(a: V, b: V): number
    return a[1] * b[1] + a[2] * b[2] + a[3] * b[3]
end
local function cross(a: V, b: V): V
    return { a[2] * b[3] - a[3] * b[2], a[3] * b[1] - a[1] * b[3], a[1] * b[2] - a[2] * b[1] }
end
local function length(a: V): number
    return math.sqrt(dot(a, a))
end
local function unit(a: V): V
    local l = math.max(length(a), 1e-9)
    return { a[1] / l, a[2] / l, a[3] / l }
end
local function cols(x: V, y: V, z: V): M
    return { { x[1], y[1], z[1] }, { x[2], y[2], z[2] }, { x[3], y[3], z[3] } }
end
local function tr(m: M): M
    return { { m[1][1], m[2][1], m[3][1] }, { m[1][2], m[2][2], m[3][2] }, { m[1][3], m[2][3], m[3][3] } }
end
local function apply(m: M, v: V): V
    return { dot(m[1], v), dot(m[2], v), dot(m[3], v) }
end
local function mul(a: M, b: M): M
    local t = tr(b)
    return tr({ apply(a, t[1]), apply(a, t[2]), apply(a, t[3]) })
end
local function about(axis: V, angle: number): M
    local a, c, s = unit(axis), math.cos(angle), math.sin(angle)
    local x, y, z, k = a[1], a[2], a[3], 1 - c
    return { { c + x * x * k, x * y * k - z * s, x * z * k + y * s }, { y * x * k + z * s, c + y * y * k, y * z * k - x * s },
        { z * x * k - y * s, z * y * k + x * s, c + z * z * k } }
end
local function apart(a: M, b: M): number -- radians between two turns
    local t = mul(tr(a), b)
    return math.acos(math.clamp((t[1][1] + t[2][2] + t[3][3] - 1) / 2, -1, 1))
end
-- Three angles for a turn made about axis p[1] first, then p[2], then p[3]
local function angles(p: V, m: M): V
    local i, j, k = p[1], p[2], p[3]
    local s = if (j - i) % 3 == 1 then 1 else -1
    local out = { 0, 0, 0 }
    out[j] = math.asin(math.clamp(-s * m[k][i], -1, 1))
    out[i] = math.atan2(s * m[k][j], m[k][k])
    out[k] = math.atan2(s * m[j][i], m[i][i])
    return out
end

local Stage = { MARKS = MARKS, DECK_HEIGHT = DECK_HEIGHT }

-- call, exists, say, ground(x, y, z) and clock are the script's own.
function Stage.new(ctx: any)
    local call, say, clock = ctx.call, ctx.say, ctx.clock
    local S = {
        spot = nil :: any,
        asked = {} :: { any }, -- on their way
        here = {} :: { string }, -- every prop that came
        named = {} :: { [string]: string }, -- by key
        homes = {} :: { [string]: any }, -- where the keyboard and the drums were put up
        lost = {} :: { string },
        open = false, -- props that come now are wanted
        pinned = 0,
        placed = {} :: { any },
        unseen = {} :: { any }, -- things of the map, out of sight while we play: x, y, z, how far around, model
        silent = {}, hushed = {} :: { number }, -- the place's own music, switched off
    }

    -- A place on the stage, and which way is towards the crowd there, turned by `turn` degrees
    function S.at(r: number, f: number): (number, number)
        local p = S.spot
        return p.x + p.fy * r + p.fx * f, p.y - p.fx * r + p.fy * f
    end
    function S.where(x: number, y: number): (number, number) -- the other way round: r and f of a place
        local p = S.spot
        local dx, dy = x - p.x, y - p.y
        return dx * p.fy - dy * p.fx, dx * p.fx + dy * p.fy
    end
    function S.floor(r: number, f: number): number
        local p = S.spot
        if p.real then -- the map's own stage: whatever is under that place, but not the top of a table there
            local x, y = S.at(r, f)
            local g = ctx.ground(x, y, p.top)
            return if g and g - p.top < 0.12 and g - p.top > -4.5 then g elseif g and g - p.top < 1.5 and f < 2 then p.top elseif g and g - p.top < 1.5 then g else p.base
        end
        if p.deck and math.abs(r) < DECK_WIDTH / 2 and math.abs(f) < DECK_DEPTH / 2 then
            return p.top
        end
        local x, y = S.at(r, f)
        local g = ctx.ground(x, y, p.base)
        return if g and math.abs(g - p.base) < 1.5 then g else p.base
    end
    -- The heading that looks towards the crowd, or `turn` degrees to the left of it
    function S.heading(turn: number?): number
        local p, a = S.spot, math.rad(turn or 0)
        return math.atan2(-p.fx, p.fy) + a
    end

    -- Room for the stage around the player: level ground and nothing in the way. Tries where they
    -- stand first, then a little ahead, then the other directions.
    function S.find(me: string, x: number, y: number, z: number, fx: number, fy: number)
        for role, m in pairs(USUAL) do
            MARKS[role] = { m[1], m[2] }
        end
        local best: any = nil
        local mark = MARKS.player
        local people = ctx.bystanders() -- a spot nobody sits on is better
        for _, ahead in ipairs({ 0, 4, 8 }) do
            for _, turn in ipairs({ 0, 90, -90, 180 }) do
                local c, s = math.cos(math.rad(turn)), math.sin(math.rad(turn))
                local gx, gy = fx * c - fy * s, fx * s + fy * c
                local p: any = { x = x - gy * mark[1] - gx * (mark[2] - ahead), y = y + gx * mark[1] - gy * (mark[2] - ahead), fx = gx, fy = gy, base = z - 1, deck = false, turn = turn, ahead = ahead }
                S.spot = p
                local low, high, missed, blocked, close = math.huge, -math.huge, 0, 0, 0
                for _, r in ipairs({ -6.1, -3, 0, 3, 6.1 }) do
                    for _, f in ipairs({ -4.4, -2.6, 0, 2.6, 6.5 }) do
                        local px, py = S.at(r, f)
                        local g = ctx.ground(px, py, z)
                        if not g then
                            missed += 1
                        elseif math.abs(f) < 3 then
                            low, high = math.min(low, g), math.max(high, g)
                        elseif math.abs(g - z) > 2 then
                            missed += 1
                        end
                        if g and f ~= 0 and r ~= 0 then
                            local ok, clear = call("ENTITY::HAS_ENTITY_CLEAR_LOS_TO_COORD", "h,v3,b,b->b", me, px, py, g + 1.2, false, false)
                            local shut = if ok and clear == true then 0 else 1
                            blocked += shut
                            close += if math.abs(f) < 3 then shut else 0 -- where the deck would be
                        end
                    end
                end
                p.slope = if low < high + 1 then high - low else 9
                p.missed, p.blocked, p.close, p.high = missed, blocked, close, high
                p.people = 0
                for _, q in ipairs(people) do
                    local r, f = S.where(q.x, q.y)
                    p.people += if math.abs(r) < 5.6 and f > -4.4 and f < 4.4 and math.abs(q.z - z) < 3 then 1 else 0
                end
                p.cost = math.min(p.people, 6) * 0.25 + p.slope * 2 + blocked * 0.2 + close * 0.4 + missed * 0.3 + ahead * 0.02
                if not best or p.cost < best.cost then
                    best = p
                end
                vise.wait(0)
                if p.slope <= 0.45 and missed == 0 and blocked == 0 and p.people == 0 then
                    best = p
                    break
                end
            end
            if best.slope <= 0.45 and best.missed == 0 and best.blocked == 0 and best.people == 0 then
                break
            end
        end
        S.spot = best
        best.deck = best.slope <= 0.8 and best.missed <= 3 and best.close <= 2
        best.base = if best.high > -1e6 then best.high - 0.10 else z - 1 -- a little into the ground at its highest
        best.top = best.base + DECK_HEIGHT
        say(string.format("stage: %s, turned %d, %d m ahead; ground uneven by %.2f m, %d of 16 views blocked (%d of 8 over the deck), %d places without ground, %d people on it",
            if best.deck then "there is room" else "no room for the deck, so everyone plays on the ground", best.turn, best.ahead, best.slope, best.blocked, best.close, best.missed, best.people))
        return best
    end

    -- A stage the map has already. `k` is where you stood when you kept it, with the drum kit that stands there.
    -- The band keeps to the boards that are there, closer together where they are few.
    function S.take(k: any)
        for role, m in pairs(USUAL) do
            MARKS[role] = { m[1], m[2] }
        end
        local function lay(fx: number, fy: number)
            local p: any = { fx = fx, fy = fy, top = k.z, base = k.z, deck = false, real = true, big = k.big, no_cameras = k.no_cameras, cameras = k.cameras, dance = k.dance, slope = 0, own_kit = true }
            if k.kit then -- our kit stands where theirs did
                p.x, p.y = k.kit[1] + fx * 1.30, k.kit[2] + fy * 1.30
            else
                local r = k.shift or 0
                p.x, p.y = k.x - fx * USUAL.player[2] + fy * r, k.y - fy * USUAL.player[2] - fx * r
            end
            S.spot = p
            return p
        end
        local p = lay(k.fx, k.fy)
        if k.kit and not S.kit_of_the_map(k) then -- it cannot be hidden, so our drummer sits at it: everything turns the way it does
            p = lay(k.kx, k.ky)
            p.own_kit = false
        end
        local under = {}
        for _, f in ipairs({ 5.0, 5.8, 6.6, 7.4, 8.2, 9.0 }) do
            for _, r in ipairs({ -2, 0, 2 }) do
                local x, y = S.at(r, f)
                local g = ctx.ground(x, y, p.top)
                if g and g - p.top > -4.5 and g - p.top < 0.5 then
                    table.insert(under, g)
                end
            end
        end
        local most = 0
        for _, g in ipairs(under) do -- the level that most of the places in front share; there may be a pit before it
            local same = 0
            for _, o in ipairs(under) do
                same += if math.abs(o - g) < 0.2 then 1 else 0
            end
            if same > most or (same == most and g > p.base) then
                most, p.base = same, g
            end
        end
        local function flat(r: number, f: number, around: number): boolean
            for _, d in ipairs({ { 0, 0 }, { around, 0 }, { -around, 0 }, { 0, around }, { 0, -around } }) do
                local x, y = S.at(r + d[1], f + d[2])
                local g = ctx.ground(x, y, p.top)
                if not g or math.abs(g - p.top) > 0.09 then
                    return false
                end
            end
            return true
        end
        local pair = nil
        for _, r in ipairs({ k.apart or 1.3, 1.1, 0.95 }) do -- `apart`: a place where something stands in the way of the usual
            for _, c in ipairs({ 0, 0.35, -0.35, 0.7, -0.7, 1.0, -1.0 }) do -- both a little to one side, if the boards are
                for _, f in ipairs({ 0.95, 0.75, 0.55, 0.35 }) do
                    if not pair and flat(c - r, f, 0.25) and flat(c + r, f, 0.25) then
                        pair = { r, f, c }
                    end
                end
            end
        end
        if pair then
            MARKS.player, MARKS.partner = { pair[3] - pair[1], pair[2] }, { pair[3] + pair[1], pair[2] }
        end
        MARKS.keys = nil
        for _, at in ipairs({ { 3.45, -0.55 }, { 2.9, -0.8 }, { 2.5, -1.0 }, { 2.1, -1.1 }, { -2.5, -1.0 }, { -2.1, -1.1 }, { -2.9, -0.8 }, { -3.45, -0.55 } }) do
            if flat(at[1], at[2] - PLACES.keys_ahead, 0.3) and flat(at[1], at[2], 0.4) then
                MARKS.keys = { at[1], at[2] - PLACES.keys_ahead }
                p.board = at
                break
            end
        end
        p.mic = if pair and flat(pair[3], pair[2] + 0.45, 0.12) then { pair[3], pair[2] + 0.45 } else nil
        say(string.format("stage: the map's own at %s; the crowd %.2f m below; %s; keys %s; %s kit", k.name, p.top - p.base,
            if pair then string.format("you %.2f m apart, %.2f ahead, %+.2f to the right", pair[1] * 2, pair[2], pair[3]) else "no level place for the two of you",
            if p.board then string.format("at %.2f", p.board[1]) else "left out: no room", if p.own_kit then "our" else "the map's"))
        return p
    end

    -- One thing of the map, by its model and place. They are not objects the game would hand out (looking for them found none,
    -- on every stage), so the game is told not to show that model there, until `show_all`. Never ask VISE for the list of all
    -- objects (pool 2): there are thousands of them, and the game stops with an assertion.
    local function hide(t: any, around: number)
        local model = vise.mm3_64(t[1])
        call("ENTITY::CREATE_MODEL_HIDE_EXCLUDING_SCRIPT_OBJECTS", "v3,f32,u64,b->", t[2], t[3], t[4], around, model, true)
        table.insert(S.unseen, { t[2], t[3], t[4], around, model })
    end
    local function show_all()
        for _, u in ipairs(S.unseen) do
            call("ENTITY::REMOVE_MODEL_HIDE", "v3,f32,u64,b->", u[1], u[2], u[3], u[4], u[5], false)
        end
        S.unseen = {}
    end
    -- Hides the map's drum kit. It can be felt from above, so that tells whether it is gone.
    function S.kit_of_the_map(k: any): boolean
        local function feel(): number
            local most = 0
            for _, d in ipairs({ { 0, 0 }, { 0.3, 0 }, { -0.3, 0 }, { 0, 0.3 }, { 0, -0.3 }, { 0.5, 0.5 }, { -0.5, 0.5 } }) do
                local g = ctx.ground(k.kit[1] + d[1], k.kit[2] + d[2], k.kit[3] + 1)
                most = math.max(most, if g and g - k.kit[3] < 1.6 then g - k.kit[3] else 0)
            end
            return most
        end
        local before = feel()
        hide({ "prop_am_drum_kit_01a", k.kit[1], k.kit[2], k.kit[3] }, 1.0)
        local after, t0 = before, clock()
        while before > 0.25 and after > 0.25 and clock() - t0 < 1.0 do
            vise.wait(50)
            after = feel()
        end
        say(string.format("the map's kit: %.2f m high before, %.2f after it was hidden", before, after))
        if after > 0.25 then
            show_all()
            return false
        end
        return true
    end
    -- What stands where the band is about to stand goes out of sight: gear, chairs, bottles
    function S.clear_things(list: { any })
        local p = S.spot
        local spots = { { MARKS.player, 0.8 }, { MARKS.partner, 0.8 }, { MARKS.drums, 0.7 }, { { 0, -1.3 }, 1.1 }, { p.mic or { 99, 99 }, 0.4 }, { MARKS.keys or { 99, 99 }, 0.7 }, { p.board or { 99, 99 }, 0.9 } }
        local close, gone = 0, 0
        for _, t in ipairs(list) do
            local r, f = S.where(t[2], t[3])
            local near = false
            for _, q in ipairs(spots) do
                near = near or (q[1][1] - r) ^ 2 + (q[1][2] - f) ^ 2 < q[2] ^ 2
            end
            -- all of the floor you play on, between the two of you as well; only a rug may stay
            near = near or (r > MARKS.player[1] - 0.7 and r < MARKS.partner[1] + 0.7 and f > MARKS.drums[2] and f < MARKS.player[2] + 0.9)
            if near and t[4] - p.top > -0.25 and t[1] ~= "prop_am_drum_kit_01a" and not string.find(t[1], "_rug_") then
                close += 1
                hide(t, 0.4)
                gone += 1
            end
        end
        -- The map's own guitars, wherever they lean: without their stand they would hang in the air. Ours are not touched.
        for _, name in ipairs({ "acoustic_01a", "electric_01a", "electric_02a", "bass_01a", "stand_01a", "stand_01b" }) do
            hide({ "prop_am_guitar_" .. name, p.x, p.y, p.top + 0.5 }, 9)
        end
        say(string.format("the map's own things: %d near, %d in the way, %d told to be out of sight for now", #list, close, gone))
    end

    local function delete(h: string)
        if ctx.exists(h) then
            call("ENTITY::SET_ENTITY_AS_MISSION_ENTITY", "h,b,b->", h, true, true)
            call("ENTITY::DETACH_ENTITY", "h,b,b->", h, false, false)
            call("OBJECT::DELETE_OBJECT", "buf->", buffer.fromstring(h))
        end
    end

    -- Nobody plays this one: away with it
    function S.put_away(key: string)
        local h = S.named[key]
        if h then
            S.named[key] = nil
            delete(h)
        end
    end

    local function came(q: any, h: string)
        table.insert(S.here, h)
        q.h = h
        table.insert(S.placed, q)
        if q.item.key then
            S.named[q.item.key] = h
        end
        call("ENTITY::SET_ENTITY_AS_MISSION_ENTITY", "h,b,b->", h, true, true)
        if q.hand then -- an instrument: in nobody's way
            call("ENTITY::SET_ENTITY_COLLISION", "h,b,b,b->", h, false, false, false)
        end
        call("ENTITY::SET_ENTITY_COORDS_NO_OFFSET", "h,v3,b,b,b,f32->", h, q.x, q.y, q.z, false, false, false, 0.0)
        call("ENTITY::SET_ENTITY_HEADING", "h,f32->", h, q.heading)
        call("ENTITY::FREEZE_ENTITY_POSITION", "h,b->", h, true)
    end

    -- Asks for every prop. They come over the next frames.
    function S.build()
        S.open, S.pinned, S.lost = true, 0, {}
        for _, e in ipairs(FOUNTAIN :: { any }) do
            call("STREAMING::REQUEST_NAMED_PTFX_ASSET", "u32->", vise.joaat(e[1]))
        end
        S.sparkers = {}
        local p = S.spot
        for _, item in ipairs(ITEMS) do
            local deck = item.key == "deck1" or item.key == "deck2"
            if p.real and ((item.r and not item.real) or (item.key == "kit" and not p.own_kit) or (item.key == "board" and not p.board) or (item.key == "mic" and not p.mic)) then
                continue
            end
            local model = nil
            for _, name in ipairs(item.names) do
                local ok, valid = call("STREAMING::IS_MODEL_VALID", "u64->b", vise.mm3_64(name))
                if ok and valid == true then
                    model = vise.mm3_64(name)
                    break
                end
            end
            if deck and not p.deck then
                continue
            elseif not model then
                table.insert(S.lost, item.names[1] .. " (unknown to the game)")
                continue
            end
            local q: any = { item = item, model = model, at = clock(), id = 0 }
            if deck then
                -- two of them side by side; their long side runs across the stage
                q.x, q.y = S.at(0, (if item.key == "deck1" then 1 else -1) * DECK_DEPTH / 4)
                q.z, q.heading = p.base, math.atan2(-p.fy, -p.fx)
            elseif item.r then
                local r, f = item.r :: number, item.f :: number
                local own = if p.real and item.key == "board" then p.board elseif p.real and item.key == "mic" then p.mic else nil
                r, f = if own then own[1] else r, if own then own[2] else f
                local side = SPARKERS[item.key or ""]
                if side and p.real and not p.big then
                    r, f = side * BESIDE_SMALL[1], BESIDE_SMALL[2]
                    if math.abs(S.floor(r, f) - p.top) > 1.2 then -- water, or a drop
                        r, f = side * FRONT_SMALL[1], FRONT_SMALL[2]
                    end
                end
                q.x, q.y = S.at(r, f)
                q.z = if item.ground then S.floor(r, f) else (if p.deck then p.top else S.floor(r, f))
                if side then
                    S.sparkers[item.key] = { q.x, q.y, q.z }
                end
                q.heading = S.heading(180 + (item.turn or 0)) -- its front is on -y
            else
                q.hand = true
                q.x, q.y = S.at(0, 0)
                q.z, q.heading = (if p.deck or p.real then p.top else p.base) + 0.3, 0.0
            end
            call("STREAMING::REQUEST_MODEL", "u64->", model)
            table.insert(S.asked, q)
        end
        return #S.asked
    end

    -- Every tick: asks for a few more, and takes in those that came.
    function S.poll()
        local starts = 0
        for i = #S.asked, 1, -1 do
            local q = S.asked[i]
            if q.id == 0 then
                if not S.open or clock() - q.at > WAIT then
                    table.insert(S.lost, q.item.names[1] .. " (never made)")
                    table.remove(S.asked, i)
                elseif starts < 2 then
                    starts += 1
                    local ok, id = call("VISE::_CREATE_OBJECT_TRACKED", "u64,v3,b->u32", q.model, q.x, q.y, q.z, false)
                    q.id = if ok and type(id) == "number" then id else 0 -- 0: the game is busy, again next tick
                end
            else
                local ok, state, h = call("VISE::_CREATE_RESULT", "u32->i32,h", q.id)
                if ok and state == 2 and ctx.exists(h) then
                    table.remove(S.asked, i)
                    call("VISE::_CREATE_RELEASE", "u32->b", q.id)
                    if S.open then
                        came(q, h)
                    else
                        delete(h)
                    end
                elseif not ok or state == 0 or state == 3 or clock() - q.at > GIVE_UP then
                    table.insert(S.lost, q.item.names[1] .. " (did not come)")
                    table.remove(S.asked, i)
                    call("VISE::_CREATE_RELEASE", "u32->b", q.id)
                end
            end
        end
    end
    -- Where the deck's boards really are, now that it stands: felt from above. What is on it goes up or down with that.
    function S.settle()
        local p = S.spot
        if not p.deck then
            return
        end
        local x, y = S.at(0, 0.9)
        local g = ctx.ground(x, y, p.top)
        if not g or math.abs(g - p.top) > 0.15 then
            say("the deck's boards could not be felt" .. (if g then string.format(" (%.2f m off)", g - p.top) else ""))
            return
        end
        local by = g - p.top
        say(string.format("the deck's boards are %+.1f cm from where they were meant", by * 100))
        p.top = g
        for _, q in ipairs(S.placed) do
            if q.item.r and not q.item.ground and math.abs(by) > 0.003 and ctx.exists(q.h) then
                call("ENTITY::SET_ENTITY_COORDS_NO_OFFSET", "h,v3,b,b,b,f32->", q.h, q.x, q.y, q.z + by, false, false, false, 0.0)
            end
        end
    end
    function S.waiting(): boolean
        return #S.asked > 0
    end

    function S.report()
        local worst = 0.0
        for _, key in ipairs({ "deck1", "deck2" }) do
            local h = S.named[key]
            local fr = h and S.frame(h)
            if fr then
                worst = math.max(worst, math.abs(fr.o[3] - S.spot.base), 1 - math.abs(fr.m[1][2] * S.spot.fy - fr.m[2][2] * S.spot.fx))
            end
        end
        say(string.format("stage: %d props came, %d on their way, %d missing; the deck is off by %.2f", #S.here, #S.asked, #S.lost, worst))
        if #S.lost > 0 then
            say("missing: " .. table.concat(S.lost, ", "))
        end
        if S.spot.deck and not (S.named.deck1 and S.named.deck2) then
            say("the deck did not come: everyone would stand in the air")
            return false
        end
        return true
    end

    -- ---------------------------------------------------------------------
    -- Instruments
    -- ---------------------------------------------------------------------

    function S.frame(e: string): any
        local p = {}
        for i, at in ipairs({ { 0, 0, 0 }, { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } }) do
            local ok, x, y, z = call("ENTITY::GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS", "h,v3->v3", e, at[1], at[2], at[3])
            if not ok or type(x) ~= "number" then
                return nil
            end
            p[i] = { x, y, z }
        end
        return { o = p[1], m = cols(sub(p[2], p[1]), sub(p[3], p[1]), sub(p[4], p[1])) }
    end
    function S.bone(ped: string, name: string): number?
        local ok, i = call("PED::GET_PED_BONE_INDEX", "h,u32->i32", ped, vise.joaat(name))
        return if ok and type(i) == "number" and i >= 0 then i else nil
    end
    function S.bone_at(ped: string, name: string): V?
        local i = S.bone(ped, name)
        if not i then
            return nil
        end
        local ok, x, y, z = call("ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE", "h,i32->v3", ped, i)
        return if ok and type(x) == "number" and x * x + y * y > 1 then { x, y, z } else nil
    end
    -- The frame three bones make: from the first towards the second is x, the third gives the plane
    local function body_frame(ped: string, bones: { string }): any
        local o, a, b = S.bone_at(ped, bones[1]), S.bone_at(ped, bones[2]), S.bone_at(ped, bones[3])
        if not o or not a or not b then
            return nil
        end
        local x = unit(sub(a, o))
        local z = unit(cross(x, sub(b, o)))
        return { o = o, m = cols(x, cross(z, x), z), size = length(sub(a, o)) }
    end
    local function target(ped: string, place: any): any
        local c = body_frame(ped, place.bones)
        if not c then
            return nil
        end
        local k = c.size / place.size
        return { o = add(c.o, apply(c.m, place.at), k), m = mul(c.m, place.axes), k = k, c = c }
    end

    -- Bodies differ from the one the movements were made on. The hands say where the guitar has to be:
    -- turned and moved so that both of them are where they should be on it.
    local function to_the_hands(ped: string, place: any): any
        local t = target(ped, place)
        local l, r = S.bone_at(ped, "SKEL_L_Hand"), S.bone_at(ped, "SKEL_R_Hand")
        if not t or not l or not r then
            return place
        end
        local want = apply(t.m, sub(place.left, place.right))
        local have = sub(l, r)
        local turn = math.acos(math.clamp(dot(unit(want), unit(have)), -1, 1))
        local m = t.m
        if turn > 0.002 and turn < 0.6 then
            m = mul(about(cross(want, have), turn), m)
        end
        -- The guitar has one size whatever the body: the fingertips on the neck say where it is
        local tips, n = { 0, 0, 0 }, 0
        for _, f in ipairs({ "SKEL_L_Finger13", "SKEL_L_Finger23", "SKEL_L_Finger33", "SKEL_L_Finger43" }) do
            local p = S.bone_at(ped, f)
            if p then
                tips, n = add(tips, p, 1), n + 1
            end
        end
        local o
        if n == 4 and place.tips then
            o = add({ tips[1] / 4, tips[2] / 4, tips[3] / 4 }, apply(m, place.tips), -1)
        else
            say("the fingers could not be found: the hands have to do")
            local mid = { (place.left[1] + place.right[1]) / 2, (place.left[2] + place.right[2]) / 2, (place.left[3] + place.right[3]) / 2 }
            o = add(add(r, have, 0.5), apply(m, mid), -t.k)
        end
        local moved = length(sub(o, t.o))
        say(string.format("the hands ask for the guitar %.1f cm away and %.0f degrees round; body size %.2f; hands %.1f cm apart, meant %.1f",
            moved * 100, math.deg(turn), t.k, length(have) * 100, length(want) * t.k * 100))
        if moved > 0.25 or turn >= 0.6 then -- something else is wrong: keep to the chest
            return place
        end
        local back = tr(t.c.m)
        local off = apply(back, sub(o, t.c.o))
        return { bones = place.bones, size = place.size, at = { off[1] / t.k, off[2] / t.k, off[3] / t.k }, axes = mul(back, m) }
    end

    -- Moves the keyboard and the drum kit to the hands that play them. Bodies differ by a few centimetres,
    -- and fingers in the air over the keys look wrong. The hands are watched for `seconds`: two beats of the movement.
    function S.fit(list: { any }, seconds: number)
        local n, sum = 0, {}
        for i = 1, #list do
            sum[i] = { 0, 0, 0 }
        end
        local finish = clock() + seconds
        while clock() < finish do
            local all = {}
            for i, q in ipairs(list) do
                local l, r = S.bone_at(q.h, "SKEL_L_Hand"), S.bone_at(q.h, "SKEL_R_Hand")
                if l and r then
                    all[i] = { (l[1] + r[1]) / 2, (l[2] + r[2]) / 2, (l[3] + r[3]) / 2 }
                end
            end
            for i, p in pairs(all) do
                sum[i] = add(sum[i], p, 1)
                list[i].n = (list[i].n or 0) + 1
            end
            n += 1
            vise.wait(0)
        end
        for i, q in ipairs(list) do
            local obj, meant = S.named[q.prop], (PLACES :: any)[q.key]
            if obj and meant and q.n and ctx.exists(obj) then
                local p, mx, my = S.spot, S.at(q.mark[1], q.mark[2])
                local floor = if p.deck then p.top else S.floor(q.mark[1], q.mark[2]) -- under the player, who was put there
                local dx, dy = sum[i][1] / q.n - mx, sum[i][2] / q.n - my
                -- to the right, ahead and up, from where the player's own mark is
                local off = { dx * p.fy - dy * p.fx - meant[1], dx * p.fx + dy * p.fy - meant[2], sum[i][3] / q.n - floor - meant[3] }
                local size = length(off)
                say(string.format("%s: the hands are %+.1f cm right, %+.1f ahead, %+.1f up from where they were meant (%d looks)", q.key, off[1] * 100, off[2] * 100, off[3] * 100, q.n))
                local f = S.frame(obj)
                if f and not (S.homes[q.prop] and S.homes[q.prop].obj == obj) then
                    S.homes[q.prop] = { obj = obj, o = f.o } -- where it was put up: every song moves it from there, not from where the song before left it
                end
                if f and size < 0.35 then
                    local o = S.homes[q.prop].o
                    local lift = math.clamp(off[3], -0.12, 0.12)
                    local r, a = math.clamp(off[1], -0.12, 0.12), math.clamp(off[2], -0.15, 0.15)
                    call("ENTITY::FREEZE_ENTITY_POSITION", "h,b->", obj, false)
                    call("ENTITY::SET_ENTITY_COORDS_NO_OFFSET", "h,v3,b,b,b,f32->", obj, o[1] + p.fy * r + p.fx * a, o[2] - p.fx * r + p.fy * a, floor + lift, false, false, false, 0.0)
                    call("ENTITY::FREEZE_ENTITY_POSITION", "h,b->", obj, true)
                end
            end
        end
    end

    -- The same again while the band plays: how the hands lie in "ready" is not how they play. The plugin says where the hands
    -- of this song's movement should be on average between two moments; what is missing on this body is added. `meant`: "female-keys:right/ahead/up,..."
    local watched: { any } = {}
    local ride: any = nil -- where the stick comes down on the big cymbal: only for the log
    local function look_at_ride(now: number)
        local q = ride
        if not q or now < q.from then
            return
        end
        if q.rides >= 6 or now > q.from + 90 or not ctx.exists(q.kit) or not ctx.exists(q.stick) then
            for _, h in ipairs(q.hits) do
                say(h)
            end
            say(string.format("big cymbal: %d hits seen", q.rides))
            ride = nil
            return
        end
        local k, f = S.frame(q.kit), S.frame(q.stick)
        if not k or not f then
            return
        end
        local back = tr(k.m)
        local a, b = apply(back, sub(add(f.o, apply(f.m, { 0, 0.203, 0.0064 }), 1), k.o)), apply(back, sub(add(f.o, apply(f.m, { 0, -0.203, 0.0064 }), 1), k.o))
        local tip = if a[2] < b[2] then a else b -- the end that is further from the drummer
        if tip[3] > 0.55 then
            if q.low and q.before and q.low[3] < q.before[3] and q.low[3] <= tip[3] then
                local on = math.abs(q.low[1] + 0.609) < 0.3 and math.abs(q.low[2]) < 0.3 and q.low[3] > 0.8
                if on or q.drums < 8 then
                    q.rides += if on then 1 else 0
                    q.drums += if on then 0 else 1
                    table.insert(q.hits, string.format("%s: the tip turns at %.3f %.3f %.3f, at %.2f s", if on then "big cymbal" else "another drum", q.low[1], q.low[2], q.low[3], now))
                end
            end
            q.before, q.low = q.low, tip
        else
            q.before, q.low = nil, nil
        end
    end
    S.WATCH_FROM = 0.1 -- seconds into the clips; moves.h counts the same pictures
    function S.watch(list: { any }, meant: string, from: number, to: number)
        table.clear(watched)
        ride = nil
        for _, q in ipairs(list) do
            local r, a, u = string.match(meant, string.gsub(q.key, "%-", "%%-") .. ":(%-?[%d%.]+)/(%-?[%d%.]+)/(%-?[%d%.]+)")
            local obj = S.named[q.prop]
            local home = S.homes[q.prop]
            local board = q.prop == "board"
            if r and obj and home and home.obj == obj then
                local bones = {}
                for _, name in ipairs(if not board then { "SKEL_L_Hand", "SKEL_R_Hand" } else { "SKEL_L_Finger13", "SKEL_L_Finger23", "SKEL_L_Finger33", "SKEL_L_Finger43", "SKEL_R_Finger13", "SKEL_R_Finger23", "SKEL_R_Finger33", "SKEL_R_Finger43" }) do
                    table.insert(bones, S.bone(q.h, name))
                end
                if #bones == (if board then 8 else 2) then
                    table.insert(watched, { h = q.h, key = q.key, obj = obj, home = home.o, mark = q.mark, bones = bones, meant = { tonumber(r), tonumber(a), tonumber(u) }, sum = { 0, 0, 0 }, n = 0, from = from, to = to })
                    for i, side in ipairs(if board then {} else { "left", "right" }) do -- each stick while it plays: only for the log
                        local hr, ha, hu, at = string.match(meant, string.gsub(q.key, "%-", "%%-") .. "%-" .. side .. ":(%-?[%d%.]+)/(%-?[%d%.]+)/(%-?[%d%.]+)@([%d%.]+)")
                        if hr and side == "right" and S.named["stick-R"] then
                            ride = { kit = obj, stick = S.named["stick-R"], from = from + 3, hits = {}, drums = 0, rides = 0 }
                        end
                        if hr then
                            local start = from - S.WATCH_FROM + tonumber(at)
                            table.insert(watched, { h = q.h, key = q.key .. " " .. side, obj = obj, mark = q.mark, bones = { bones[i] }, meant = { tonumber(hr), tonumber(ha), tonumber(hu) }, sum = { 0, 0, 0 }, n = 0, from = start, to = start + 1.5, only_look = true, home = home.o, kit_hand = q.key .. " right" })
                        end
                    end
                end
            end
        end
    end
    function S.watch_tick(now: number) -- seconds into the song, as the bodies are seen
        look_at_ride(now)
        for i = #watched, 1, -1 do
            local q = watched[i]
            if not ctx.exists(q.obj) or not ctx.exists(q.h) then
                table.remove(watched, i)
            elseif now >= q.from and now < q.to then
                local at, n = { 0, 0, 0 }, 0
                for _, b in ipairs(q.bones) do
                    local ok, x, y, z = call("ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE", "h,i32->v3", q.h, b)
                    if ok and type(x) == "number" and x * x + y * y > 1 then
                        at, n = add(at, { x, y, z }, 1), n + 1
                    end
                end
                if n == #q.bones then
                    q.sum, q.n = add(q.sum, at, 1 / n), q.n + 1
                end
            elseif now >= q.to and not q.go then
                local p, f = S.spot, S.frame(q.obj)
                if q.n < 6 or not f then
                    say(q.key .. ": the hands were not seen while playing")
                    table.remove(watched, i)
                    continue
                end
                local mx, my = S.at(q.mark[1], q.mark[2])
                local floor = if p.deck then p.top else S.floor(q.mark[1], q.mark[2])
                local dx, dy = q.sum[1] / q.n - mx, q.sum[2] / q.n - my
                local off = { dx * p.fy - dy * p.fx - q.meant[1], dx * p.fx + dy * p.fy - q.meant[2], q.sum[3] / q.n - floor - q.meant[3] }
                say(string.format("%s, playing: the hands are %+.1f cm right, %+.1f ahead, %+.1f up from where they were meant (%d looks)", q.key, off[1] * 100, off[2] * 100, off[3] * 100, q.n))
                if q.key == q.kit_hand and length(off) < 0.35 then -- the cymbal is steep: a hand 1 cm aside is half a centimetre over it, so the kit goes by the hand that plays it
                    local r, a = math.clamp(off[1], -0.12, 0.12), math.clamp(off[2], -0.15, 0.15)
                    local there = { q.home[1] + p.fy * r + p.fx * a, q.home[2] - p.fx * r + p.fy * a, floor + math.clamp(off[3], -0.12, 0.12) }
                    q.was, q.go = f.o, add(f.o, sub(there, f.o), 0.75) -- not all the way: the other hand has a cymbal too
                    say(string.format("%s: the kit moves %.1f cm", q.key, length(sub(q.go, q.was)) * 100))
                    continue
                end
                if q.only_look or length(off) > 0.35 then
                    table.remove(watched, i)
                    continue
                end
                local r, a = math.clamp(off[1], -0.12, 0.12), math.clamp(off[2], -0.15, 0.15)
                q.was, q.go = f.o, { q.home[1] + p.fy * r + p.fx * a, q.home[2] - p.fx * r + p.fy * a, floor + math.clamp(off[3], -0.12, 0.12) }
                say(string.format("%s: moves %.1f cm", q.key, length(sub(q.go, q.was)) * 100))
            elseif q.go then
                local w = math.clamp((now - q.to) / 0.35, 0, 1)
                w = w * w * (3 - 2 * w)
                call("ENTITY::FREEZE_ENTITY_POSITION", "h,b->", q.obj, false)
                call("ENTITY::SET_ENTITY_COORDS_NO_OFFSET", "h,v3,b,b,b,f32->", q.obj, q.was[1] + (q.go[1] - q.was[1]) * w, q.was[2] + (q.go[2] - q.was[2]) * w, q.was[3] + (q.go[3] - q.was[3]) * w, false, false, false, 0.0)
                call("ENTITY::FREEZE_ENTITY_POSITION", "h,b->", q.obj, true)
                if w >= 1 then
                    table.remove(watched, i)
                end
            end
        end
    end

    -- How the game takes the three angles. The first is GTA's usual one; the others are tried when it does not fit.
    local TURNS = { { 2, 1, 3 }, { 1, 2, 3 }, { 3, 1, 2 }, { 3, 2, 1 }, { 1, 3, 2 }, { 2, 3, 1 } }
    local fit = { turn = 1, inside = false }

    -- Puts a prop where `key` says on this body. The body must be in the "miss" or a resting pose.
    function S.pin(ped: string, prop: string, key: string): boolean
        local obj, place = S.named[prop], (PLACES :: any)[key]
        if not obj or not place or not ctx.exists(obj) then
            say("nothing to hold for " .. key)
            return false
        end
        local bone = S.bone(ped, if prop == "guitar" or prop == "bass" then PLACES.hangs_from else place.bones[1]) or S.bone(ped, place.bones[1])
        if not bone then
            say("no bone to hold " .. key)
            return false
        end
        local function attach(o: V, a: V)
            call("ENTITY::ATTACH_ENTITY_TO_ENTITY", "h,h,i32,v3,v3,b,b,b,b,i32->", obj, ped, bone, o[1], o[2], o[3], a[1], a[2], a[3], false, false, false, false, 2)
            vise.wait(0)
            vise.wait(0)
            vise.wait(0)
        end
        call("ENTITY::FREEZE_ENTITY_POSITION", "h,b->", obj, false)
        if place.left then
            place = to_the_hands(ped, place)
        end
        attach({ 0, 0, 0 }, { 0, 0, 0 }) -- lies along the bone now, so it shows the bone's own axes
        local b, t = S.frame(obj), target(ped, place)
        if not b or not t then
            say("could not measure " .. key)
            return false
        end
        local loc = mul(tr(b.m), t.m)
        local off = apply(tr(b.m), sub(t.o, b.o))
        local best, best_turn, best_inside, far, turned = 99, fit.turn, fit.inside, 9.0, 9.0
        local turn_now, inside_now = 0, false
        local function try(n: number, inside: boolean): number
            turn_now, inside_now = n, inside
            attach(if inside then apply(tr(loc), off) else off, angles(TURNS[n], loc))
            local now, want = S.frame(obj), target(ped, place)
            if not now or not want then
                return 99
            end
            far, turned = length(sub(now.o, want.o)), apart(now.m, want.m)
            return far + turned * 0.3
        end
        local order = { { fit.turn, fit.inside } }
        for _, inside in ipairs({ false, true }) do
            for n = 1, #TURNS do
                table.insert(order, { n, inside })
            end
        end
        for _, o in ipairs(order :: { any }) do
            local e = try(o[1], o[2])
            if e < best then
                best, best_turn, best_inside = e, o[1], o[2]
            end
            if best < 0.05 then
                break
            end
        end
        if best >= 0.05 then
            try(best_turn, best_inside)
        else
            fit.turn, fit.inside = best_turn, best_inside
            if best_turn ~= turn_now or best_inside ~= inside_now then
                try(best_turn, best_inside)
            end
            for _ = 1, 3 do -- the last centimetres: what is measured to be missing is added
                local now, want = S.frame(obj), target(ped, place)
                if far < 0.003 or not now or not want then
                    break
                end
                local was, old = far, off
                off = add(off, apply(tr(b.m), sub(want.o, now.o)), 1)
                try(best_turn, best_inside)
                if far > was then
                    off = old
                    try(best_turn, best_inside)
                    break
                end
            end
        end
        S.pinned += if best < 0.12 then 1 else 0
        say(string.format("%s: %.1f cm and %.0f degrees from its place (way %d%s)", key, far * 100, math.deg(turned), best_turn, if best_inside then "b" else ""))
        return best < 0.12
    end

    -- ---------------------------------------------------------------------
    -- Lights: they last one frame, so they are drawn on every one
    -- ---------------------------------------------------------------------

    function S.lights(beat: number, mult: number)
        local p = S.spot
        if not p or not S.open then
            return
        end
        local over = mult == 5
        S.fountains()
        beat = if over then beat * 2 else beat -- twice as fast in overdrive
        local set, hit = COLOURS[mult] or COLOURS[1], (1 - beat % 1) ^ 2
        local step = math.floor(beat)
        for i, l in ipairs(LAMPS) do
            local x, y = S.at(l[1] * (if p.real and not p.big then 0.65 else 1), l[2])
            local c = set[(l[4] + step // 4) % 3 + 1]
            local on = 0.45 + 0.55 * hit * (if (i + step) % 2 == 0 then 1 else 0.35)
            call("GRAPHICS::DRAW_LIGHT_WITH_RANGE", "v3,i32,i32,i32,f32,f32->", x, y, (if p.deck or p.real then p.top else p.base) + l[3], c[1], c[2], c[3], LAMP_RANGE, LAMP_POWER * on * (if over then 1.6 else 1))
        end
        for _, role in ipairs({ "player", "partner", "drums", "keys" }) do
            local m = MARKS[role]
            if m then
                local x, y = S.at(m[1], m[2] + FRONT.ahead)
                local c = FRONT.colour
                call("GRAPHICS::DRAW_LIGHT_WITH_RANGE", "v3,i32,i32,i32,f32,f32->", x, y, (if p.deck or p.real then p.top else p.base) + FRONT.up, c[1], c[2], c[3], FRONT.range, FRONT.power)
            end
        end
    end

    -- Fountains of sparks. Each burst is started, told to stop after a moment, and cleared away once its last sparks are down.
    local burning: { { fx: number, stop: number, gone: number, stopped: boolean } } = {}
    local lights: { { x: number, y: number, z: number, at: number, power: number } } = {}
    local told = {} :: { [string]: boolean }

    local function start(list: { any }, x: number, y: number, z: number, size: number, lasts: number): boolean
        for _, e in ipairs(list) do
            local file = vise.joaat(e[1])
            local ok, here = call("STREAMING::HAS_NAMED_PTFX_ASSET_LOADED", "u32->b", file)
            if ok and here == true then
                call("GRAPHICS::USE_PARTICLE_FX_ASSET", "u32->", file)
                local okf, fx = call("GRAPHICS::_START_PTFX_LOOPED_AT_COORD", "u32,v3,v3,f32,b,b,b,b,i32->i32", vise.joaat(e[2]), x, y, z, 0.0, 0.0, 0.0,
                    e[3] * size, false, false, false, false, 0)
                if okf and type(fx) == "number" and fx > 0 then
                    local t = ctx.clock()
                    table.insert(burning, { fx = fx, stop = t + lasts, gone = t + lasts + 2.5, stopped = false })
                    if not told[e[2]] then
                        told[e[2]] = true
                        say("pyro: " .. e[2] .. " started")
                    end
                    return true
                end
            end
            if not told[e[1]] then
                told[e[1]] = true
                say("pyro: " .. e[2] .. (if ok and here == true then " did not start" else " is not loaded"))
            end
        end
        return false
    end
    local function burst(size: number, lasts: number)
        for key, at in pairs(S.sparkers or {}) do
            if S.named[key] and start(FOUNTAIN, at[1], at[2], at[3] + MUZZLE, size, lasts) then -- never out of nothing
                table.insert(lights, { x = at[1], y = at[2], z = at[3] + SPARK_LIGHT.up, at = ctx.clock(), power = SPARK_LIGHT.power })
            end
        end
    end
    -- On every tick: the light the sparks throw, and the clearing up
    function S.fountains()
        local t = ctx.clock()
        for i = #burning, 1, -1 do
            local b = burning[i]
            if t >= b.stop and not b.stopped then
                b.stopped = true
                call("GRAPHICS::STOP_PARTICLE_FX_LOOPED", "i32,b->", b.fx, false)
            end
            if t >= b.gone then
                call("GRAPHICS::REMOVE_PARTICLE_FX", "i32,b->", b.fx, false)
                table.remove(burning, i)
            end
        end
        for i = #lights, 1, -1 do
            local l = lights[i]
            local age = (t - l.at) / SPARK_LIGHT.fades
            if age >= 1 then
                table.remove(lights, i)
            else
                local c = SPARK_LIGHT.colour
                local k = (1 - age) * (0.88 + 0.12 * math.sin(t * 41 + i * 2))
                call("GRAPHICS::DRAW_LIGHT_WITH_RANGE", "v3,i32,i32,i32,f32,f32->", l.x, l.y, l.z, c[1], c[2], c[3], SPARK_LIGHT.range, l.power * k)
            end
        end
    end
    -- true: the burst that opens the overdrive or the applause. false: the ones that burn go out by themselves.
    function S.pyro(on: boolean)
        if on and S.spot and S.open then
            burst(0.6, 1.2)
        elseif not on then
            for _, b in ipairs(burning) do
                b.stop = math.min(b.stop, ctx.clock())
            end
        end
    end
    function S.put_out() -- at once: behind a menu nothing would clear them away
        for _, b in ipairs(burning) do
            call("GRAPHICS::STOP_PARTICLE_FX_LOOPED", "i32,b->", b.fx, false)
            call("GRAPHICS::REMOVE_PARTICLE_FX", "i32,b->", b.fx, false)
        end
        burning, lights = {}, {}
    end
    function S.remove()
        S.put_out()
        S.open = false
        for _, h in ipairs(S.here) do
            delete(h)
        end
        S.here, S.named, S.placed, S.homes = {}, {}, {}, {}
        show_all()
    end
    -- When the script goes away: also those that are still on their way, if they are there already
    function S.drop()
        S.remove()
        for _, q in ipairs(S.asked) do
            local ok, state, h = call("VISE::_CREATE_RESULT", "u32->i32,h", q.id)
            if q.id ~= 0 and ok and state == 2 then
                delete(h)
            end
        end
    end
    return S
end

return Stage
