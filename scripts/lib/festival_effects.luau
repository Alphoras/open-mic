--!strict
-- What lights up on the road: hits, held notes and the overdrive. Only drawing, nothing here touches the play.
-- A spark is kept as where and when it began; where it is now follows from the clock, so uneven pictures do not matter.

local M = {}

type Spark = { at: number, life: number, x: number, y: number, vx: number, vy: number, size: number, c: { number } }

local GLOW, RING = 1, 2 -- pictures kept in memory: draw_image looks its file up on the disk at every call, which is far too slow here
local GOLD = { 1.0, 0.80, 0.34 }
local MOST = 70 -- sparks at once
local DRAG, FALL = 2.6, 1.15 -- per second; picture heights per second squared
local RISE_TIME, FADE_TIME = 0.25, 0.5 -- how the overdrive comes and goes
local LOW = 0.125 -- with this little left (four beats) it wavers

local sparks: { Spark } = {}
local seen = { -9, -9, -9, -9 }
local hits = {} :: { [number]: { at: number, perfect: boolean } }
local next_hold = { 0, 0, 0, 0 }
local next_edge, seen_over, seen_end = 0.0, -9.0, -9.0
local pictures, next_try = {} :: { [number]: number }, 0.0

local function between(a: number, b: number): number
    return a + (b - a) * math.random()
end

local function add(t: number, x: number, y: number, vx: number, vy: number, life: number, size: number, c: { number })
    if #sparks < MOST then
        table.insert(sparks, { at = t, life = life, x = x, y = y, vx = vx, vy = vy, size = size, c = c })
    end
end

local function make(n: number, f: (number) -> number): number?
    local id = vise.ui.canvas_create(n, n)
    if not id then
        return nil
    end
    local b = buffer.create(n * n * 4)
    for y = 0, n - 1 do
        for x = 0, n - 1 do
            local r = math.sqrt((x + 0.5 - n / 2) ^ 2 + (y + 0.5 - n / 2) ^ 2) / (n / 2)
            local at = (y * n + x) * 4
            buffer.writeu8(b, at, 255)
            buffer.writeu8(b, at + 1, 255)
            buffer.writeu8(b, at + 2, 255)
            buffer.writeu8(b, at + 3, math.floor(255 * math.clamp(if r < 1 then f(r) else 0, 0, 1) + 0.5))
        end
    end
    if not vise.ui.canvas_update(id, b) then
        vise.ui.canvas_destroy(id)
        return nil
    end
    return id
end
-- Makes the two pictures, before a song and not in it
function M.prepare()
    local t = vise.time.clock()
    if pictures[RING] or t < next_try or not vise.ui.canvas_create then
        return
    end
    next_try = t + 2
    pictures[GLOW] = pictures[GLOW] or make(64, function(r) return (1 - r) ^ 1.9 end)
    pictures[RING] = pictures[GLOW] and make(128, function(r)
        return math.exp(-((r - 0.84) / 0.055) ^ 2) * math.min(1, (1 - r) / 0.08) + (if r > 0.35 and r < 0.84 then 0.22 * (r - 0.35) else 0)
    end)
end
local function image(which: number, x: number, y: number, w: number, h: number, c: { number }, a: number)
    local id = pictures[which]
    if id and a > 0.004 and w > 0.5 and h > 0.5 then
        vise.ui.canvas_draw(id, x - w / 2, y - h / 2, w, h, c[1], c[2], c[3], math.min(1, a))
    end
end

-- 0 to 1: how far the overdrive is on. It comes quickly and leaves slowly.
function M.level(g: any, t: number): number
    if g.over then
        return math.clamp((t - g.over_at) / RISE_TIME, 0, 1)
    end
    return math.clamp(1 - (t - (g.over_end or -9)) / FADE_TIME, 0, 1)
end

function M.mix(a: { number }, b: { number }, k: number): { number }
    return { a[1] + (b[1] - a[1]) * k, a[2] + (b[2] - a[2]) * k, a[3] + (b[3] - a[3]) * k }
end

-- r, the road: cx, top, strike, bottom, half, far, near (its width at the far end and at the bottom, as shares), h, w, lane_w,
-- at(d), lane_x(lane, share), colours, beat
local function edge(r: any, side: number, up: number): (number, number, number)
    local s = r.near + (r.far - r.near) * up
    return r.cx + side * r.half * s, r.bottom + (r.top - r.bottom) * up, s
end

-- Under the notes
function M.under(r: any, g: any, t: number, level: number)
    local h = r.h
    M.prepare()
    if level <= 0 then
        return
    end
    local power = level
    if g.over and g.energy < LOW then
        power *= 0.7 + 0.3 * math.cos(r.beat * 2 * math.pi)
    end
    -- the edges glow: wide and faint to narrow and bright
    for _, l in ipairs({ { 0.034, 0.06 }, { 0.018, 0.12 }, { 0.008, 0.30 } }) do
        for side = -1, 1, 2 do
            local x0, y0 = edge(r, side, 0)
            local x1, y1 = edge(r, side, 1)
            vise.ui.draw_line(x0, y0, x1, y1, GOLD[1], GOLD[2], GOLD[3], l[2] * power, h * l[1])
        end
    end
    -- light runs up the lanes on every beat
    local d = r.beat % 1
    local y, s = r.at(d)
    for l = 1, 4 do
        image(GLOW, r.lane_x(l, s), y, r.lane_w * s * 1.5, h * 0.17 * s, M.mix(r.colours[l], GOLD, 0.35), 0.26 * power * (1 - d))
    end
    -- the wave that opens it
    local age = (t - g.over_at) / 0.45
    if g.over and age < 1 then
        local yw, sw = r.at(age)
        for back = 0, 1 do -- a band as wide as the road, and what it leaves behind
            local db = age - back * 0.11
            if db > 0 then
                local yb, sb = r.at(db)
                for l = 0, 4 do
                    image(GLOW, r.cx + (l / 4 - 0.5) * 2 * r.half * sb, yb, r.lane_w * 2.3 * sb, h * 0.19 * sb, GOLD, (0.70 - 0.30 * back) * (1 - age * 0.6))
                end
            end
        end
        vise.ui.draw_line(r.cx - r.half * sw, yw, r.cx + r.half * sw, yw, 1, 0.97, 0.85, 1 - age, math.max(2, h * 0.007 * sw))
    end
end

local function begin(r: any, g: any, t: number, level: number)
    local h = r.h
    for l = 1, 4 do
        if g.burst[l] ~= seen[l] then
            seen[l] = g.burst[l]
            if t - g.burst[l] < 0.2 then
                local perfect = g.word == "PERFECT"
                hits[l] = { at = t, perfect = perfect }
                local x = r.lane_x(l, 1)
                for i = 1, if perfect then 7 else 4 do
                    local c = if level > 0.5 and i % 2 == 0 then GOLD else r.colours[l]
                    add(t, x + between(-0.3, 0.3) * r.lane_w, r.strike, between(-0.32, 0.32) * h, between(-0.95, -0.35) * h, between(0.28, 0.55), between(0.7, 1.25), c)
                end
            end
        end
        if g.holding[l] and t >= next_hold[l] then
            next_hold[l] = t + 0.08
            add(t, r.lane_x(l, 1) + between(-0.22, 0.22) * r.lane_w, r.strike, between(-0.16, 0.16) * h, between(-0.60, -0.25) * h, between(0.22, 0.4), between(0.6, 1.0), r.colours[l])
        end
    end
    if g.over_at ~= seen_over then
        seen_over = g.over_at
        if t - g.over_at < 0.3 then
            for i = 1, 22 do
                local side = if i % 2 == 0 then 1 else -1
                local x, y, s = edge(r, side, between(0, 0.9))
                add(t, x, y, side * between(0.10, 0.65) * h * s, between(-0.95, -0.25) * h * s, between(0.45, 0.95), between(0.8, 1.7) * s, GOLD)
            end
        end
    end
    local over_end = g.over_end or -9
    if over_end ~= seen_end then
        seen_end = over_end
        if t - over_end < 0.3 then -- the last of it drops off the edges
            for i = 1, 12 do
                local side = if i % 2 == 0 then 1 else -1
                local x, y, s = edge(r, side, between(0, 0.8))
                add(t, x, y, side * between(0, 0.10) * h * s, between(-0.10, 0.05) * h * s, between(0.4, 0.8), between(0.7, 1.1) * s, GOLD)
            end
        end
    end
    if g.over and t >= next_edge then
        next_edge = t + 0.07
        local side = if math.random() < 0.5 then -1 else 1
        local x, y, s = edge(r, side, between(0, 0.85) ^ 1.4)
        add(t, x, y, side * between(0.01, 0.20) * h * s, between(-0.75, -0.25) * h * s, between(0.45, 0.85), between(0.6, 1.2) * s, GOLD)
    end
end

-- Over the notes
function M.over(r: any, g: any, t: number, level: number)
    local h = r.h
    begin(r, g, t, level)
    for l = 1, 4 do
        if r.nativeHits then break end -- the overlay already draws the bursts and held glows
        local c, x = r.colours[l], r.lane_x(l, 1)
        if g.holding[l] then
            local k = 1 + 0.06 * math.sin(t * 24)
            image(GLOW, x, r.strike, r.lane_w * 1.5 * k, h * 0.125 * k, c, 0.75)
        end
        local hit = hits[l]
        local age = if hit then (t - hit.at) / 0.30 else 1
        if hit and age >= 0 and age < 1 then
            local out, left = 1 - (1 - age) ^ 3, (1 - age) ^ 1.5
            image(GLOW, x, r.strike, r.lane_w * (1.3 + 0.5 * out), h * (0.12 + 0.05 * out), M.mix(c, GOLD, 0.5 * level), 0.9 * left)
            image(GLOW, x, r.strike, r.lane_w * 0.75, h * 0.055, { 1, 1, 1 }, left)
            local wide = r.lane_w * (0.7 + (if hit.perfect then 0.95 else 0.6) * out)
            image(RING, x, r.strike, wide, wide * 0.42, if hit.perfect then M.mix(c, { 1, 1, 1 }, 0.45) else c, (if hit.perfect then 0.9 else 0.55) * left)
        end
    end
    local kept = 0
    for i = 1, #sparks do
        local p = sparks[i]
        local age = t - p.at
        if age >= 0 and age < p.life then
            kept += 1
            sparks[kept] = p
            local function where(a: number): (number, number)
                local k = (1 - math.exp(-DRAG * a)) / DRAG
                return p.x + p.vx * k, p.y + p.vy * k + 0.5 * FALL * h * a * a
            end
            local u = age / p.life
            local a, px = (1 - u) ^ 1.1, p.size * h / 1440
            local hot = math.max(0, 1 - u * 1.8) -- white at first, then its own colour
            local c = M.mix(p.c, { 1, 1, 1 }, hot * 0.85)
            local x1, y1 = where(age)
            image(GLOW, x1, y1, 46 * px, 46 * px, p.c, a * 0.7)
            for k = 1, 2 do -- the tail bends with its way, and gets thinner and fainter
                local x0, y0 = where(math.max(0, age - 0.034 * k))
                vise.ui.draw_line(x0, y0, x1, y1, c[1], c[2], c[3], a * (1.3 - 0.45 * k), math.max(1, (5.0 - 1.6 * k) * px))
                x1, y1 = x0, y0
            end
        end
    end
    for i = #sparks, kept + 1, -1 do
        sparks[i] = nil
    end
end

-- The moment it starts: gold from both sides of the picture, and a glow behind the word
function M.opening(w: number, h: number, since: number)
    local a = 0.16 * math.max(0, 1 - since / 0.6) ^ 2
    if a > 0.004 then
        vise.ui.draw_rect_gradient(0, 0, w * 0.28, h, 1, 0.78, 0.32, a, 1, 0.78, 0.32, 0, 0)
        vise.ui.draw_rect_gradient(w * 0.72, 0, w * 0.28, h, 1, 0.78, 0.32, 0, 1, 0.78, 0.32, a, 0)
    end
    image(GLOW, w / 2, h * 0.385, h * (0.72 + 0.25 * math.min(1, since)), h * 0.24, { 1, 0.62, 0.15 }, 0.40 * math.clamp((1.3 - since) * 1.6, 0, 1))
end

return M
