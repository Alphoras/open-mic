-- The song page and the results of Open Mic. Drawn on the overlay, like the note highway: on every picture, not only on
-- the frames in which scripts run. `run` in festival.luau feeds it; nothing here talks to the game but `keys`.
local Page = {}
local clock = vise.time.clock

local L = require("festival_look")
local tr = require("festival_locale")
local INK, LIGHT, GREY = L.INK, L.LIGHT, L.GREY
local ROWS = 12

-- What each action is on the keyboard, on a controller, and (only when VISE sees no controller) among the game's menu actions
local KEYS = {
    up = { { "UP" }, { "DPAD_UP" }, { 0x911CB09E, 0x6319DB71 } },
    down = { { "DOWN" }, { "DPAD_DOWN" }, { 0x4403F97F, 0x05CA7C52 } },
    left = { { "LEFT" }, { "DPAD_LEFT" }, { 0xAD7FCC5B, 0xA65EBAB4 } },
    right = { { "RIGHT" }, { "DPAD_RIGHT" }, { 0x65F9EC5B, 0xDEB34313 } },
    prev = { { "Q" }, { "L1" }, { 0xCBD5B26E, 0xE885EF16 } },
    next = { { "E" }, { "R1" }, { 0x110AD1D2, 0x17BEC168 } },
    letter_up = { { "PAGEUP" }, { "L2" }, {} },
    letter_down = { { "PAGEDOWN" }, { "R2" }, {} },
    play = { { "ENTER" }, { "CROSS" }, { 0x43DBF61F, 0xC7B5340A } },
    back = { { "DELETE" }, { "CIRCLE" }, { 0x308588E6, 0x156F7119 } },
    favorite = { { "F" }, { "TRIANGLE" }, { 0xD596CFB0, 0x7C0162C0 } },
    random = { { "R" }, { "SQUARE" }, { 0xFBD7B3E6, 0x6DB8C62F } },
    buttons = { { "C" }, { "R3" }, {} },
}
local REPEAT = { up = true, down = true, letter_up = true, letter_down = true }

function Page.new(c: any): any
    local P = { tabs = {} :: { any }, tab = 1, top = 1, pad = false, level = 2, bar = 0.0, opened = 0.0, note = "", bars = {} :: { [number]: number }, bars_at = 0.0, place = nil :: string? }
    local rect, SONGS = c.rect, c.songs
    local station = c.station or tr
    local held: { [string]: any } = {}

    -- ---------------------------------------------------------------------
    -- Buttons: held ones are followed here, so that a press between two ticks or seen by two readers counts once
    -- ---------------------------------------------------------------------
    local function down_now(name: string): boolean
        local k, input = KEYS[name], vise.input
        for _, key in ipairs(k[1]) do
            local a, b = input.is_down(key), input.just_pressed(key)
            if a or b then
                P.pad = false
                return true
            end
        end
        for _, b in ipairs(k[2]) do
            local a, j = input.pad_is_down(b), input.pad_just_pressed(b)
            if a or j then
                P.pad = true
                return true
            end
        end
        if not input.pad_connected() then
            for _, h in ipairs(k[3]) do
                local ok, r = pcall(vise.native.call, "PAD::IS_CONTROL_PRESSED", "i32,u32->b", 0, h)
                if ok and r == true then
                    return true
                end
            end
        end
        return false
    end
    -- Buttons that are down when the page opens count only after they were let go
    function P.let_go()
        for name in pairs(KEYS) do
            held[name] = { on = true, since = math.huge, next = math.huge }
        end
    end
    function P.keys(): { [string]: boolean }
        local hit, t = {}, clock()
        for name in pairs(KEYS) do
            local q, on = held[name], down_now(name)
            if on and not q.on then
                hit[name] = true
                q.since, q.next = t, t + 0.36
            elseif on and REPEAT[name] and t >= q.next then
                hit[name] = true
                q.next = t + (if string.sub(name, 1, 6) == "letter" then 0.22 elseif t - q.since > 1.6 then 0.04 else 0.085)
            end
            q.on = on
        end
        return hit
    end

    -- ---------------------------------------------------------------------
    -- Where you are
    -- ---------------------------------------------------------------------
    function P.open(tabs: { any }, tab: number, level: number, place: string?)
        P.tabs, P.tab, P.level, P.place, P.opened, P.top, P.bar = tabs, tab, level, place, clock(), 1, -1
        P.pad = vise.input.pad_connected()
        P.let_go()
        P.seen()
    end
    function P.song(): number?
        local g = P.tabs[P.tab]
        return g and g.songs[g.at]
    end
    function P.seen() -- keeps the chosen song in view
        local g = P.tabs[P.tab]
        g.at = math.clamp(g.at, 1, math.max(1, #g.songs))
        P.top = math.clamp(P.top, math.max(1, math.min(g.at + 2, #g.songs) - ROWS + 1), math.max(1, g.at - 2))
    end
    -- Does what the buttons say. Returns true when another song is chosen now.
    function P.go(hit: { [string]: boolean }): boolean
        local before = P.song()
        local g = P.tabs[P.tab]
        local n = #g.songs
        local by = (if hit.next then 1 else 0) - (if hit.prev then 1 else 0)
        if by ~= 0 then
            P.tab = (P.tab - 1 + by) % #P.tabs + 1
            P.top, P.bar = 1, -1
        elseif n > 0 then
            local step = (if hit.down then 1 else 0) - (if hit.up then 1 else 0)
            g.at = (g.at - 1 + step) % n + 1
            local jump = (if hit.letter_down then 1 else 0) - (if hit.letter_up then 1 else 0)
            if jump ~= 0 then
                local function first(k: number): string
                    local title = SONGS[g.songs[k]].title
                    return string.upper(string.sub(title, 1, (utf8.offset(title, 2) or #title + 1) - 1))
                end
                local at, was = g.at, first(g.at)
                for _ = 1, n do
                    at = (at - 1 + jump) % n + 1
                    if first(at) ~= was then
                        break
                    end
                end
                if jump < 0 then -- to the first one of that letter
                    was = first(at)
                    while at > 1 and first(at - 1) == was do
                        at -= 1
                    end
                end
                g.at = at
            end
            if hit.random and n > 1 then
                g.at = (g.at - 1 + math.random(1, n - 1)) % n + 1
            end
        end
        local harder = (if hit.right then 1 else 0) - (if hit.left then 1 else 0)
        P.level = (P.level - 1 + harder) % #c.levels + 1
        P.seen()
        return P.song() ~= before
    end

    -- ---------------------------------------------------------------------
    -- Drawing, in the style of the game's own shops (festival_look.luau)
    -- ---------------------------------------------------------------------
    local function button(name: string): string -- what an action of ours is on what you hold
        local k = KEYS[name]
        return if P.pad then k[2][1] else k[1][1]
    end
    P.button = button
    local RH = 42 -- a row

    local function draw_tabs(x0: number, room: number, cy: number, a: number)
        local u = L.u
        local lw, rw = L.key_wide(button("prev"), P.pad, 19 * u), L.key_wide(button("next"), P.pad, 19 * u)
        room -= lw + rw + 26 * u
        local gap = 3 * u
        local widths = {}
        for i, q in ipairs(P.tabs) do
            widths[i] = L.wide("head", 20, station(q.name)) + 24 * u
        end
        local from, to, used = P.tab, P.tab, widths[P.tab] -- as many as fit around the one you are on
        while true do
            local more = false
            if to < #P.tabs and used + widths[to + 1] + gap <= room then
                to += 1
                used += widths[to] + gap
                more = true
            end
            if from > 1 and used + widths[from - 1] + gap <= room then
                from -= 1
                used += widths[from] + gap
                more = true
            end
            if not more then
                break
            end
        end
        L.key(button("prev"), P.pad, x0, cy, 19 * u, a)
        local x, th = x0 + lw + 13 * u, 25 * u
        for i = from, to do
            local on = i == P.tab
            L.slanted(x, cy - th / 2, widths[i], th, LIGHT, a * (if on then 1 else 0.13))
            L.put("head", 20, x + widths[i] / 2, cy, station(P.tabs[i].name), if on then INK else LIGHT, a, 1)
            x += widths[i] + gap
        end
        L.key(button("next"), P.pad, x + 10 * u, cy, 19 * u, a)
    end

    local function draw_list(g: any, x: number, y: number, w: number, a: number)
        local u = L.u
        local rh, n = RH * u, #g.songs
        if n == 0 then
            L.put("head", 34, x + 12 * u, y + 34 * u, tr(g.empty or "Nothing here yet"), LIGHT, a)
            local how = if type(g.how) == "function" then g.how() else tr(g.how or "")
            for i, line in ipairs(L.wrap("body", 17, how, w - 24 * u)) do
                L.put("body", 17, x + 12 * u, y + (74 + (i - 1) * 24) * u, line, GREY, a)
            end
            return
        end
        local goal = g.at - P.top
        P.bar = if P.bar < 0 or math.abs(P.bar - goal) > 4 then goal else P.bar + (goal - P.bar) * 0.35 -- glides
        L.chosen(x, y + P.bar * rh, w, rh, a)
        local level = c.levels[P.level]
        local last = math.min(n, P.top + ROWS - 1)
        for k = P.top, last do
            local s, on = SONGS[g.songs[k]], k == g.at
            local cy = y + (k - P.top + 0.5) * rh
            local more = (k == last and last < n) or (k == P.top and P.top > 1) -- the list goes on there
            local b = a * (if more and not on then 0.45 else 1)
            if not on and k + 1 ~= g.at then
                L.line(x, cy + rh / 2, w, b)
            end
            local got = c.best(s.id)
            local stars = if got and got[level.id] then got[level.id][2] else 0
            if stars > 0 then
                L.stars(x + w - 12 * u, cy, 12 * u, stars, if on then INK else LIGHT, b)
            end
            local left, right = x + 12 * u, x + w - 100 * u
            local heart = if c.favorite[s.id] then 24 * u else 0
            local by = if g.mixed and s.station then station(s.station) else s.by or ""
            by = L.fit("body", 13.5, by, (right - left) * 0.42)
            local bw = L.wide("body", 13.5, by)
            local tw = L.put("body", 17, left, cy, L.fit("body", 17, s.title, right - left - bw - heart - 18 * u), if on then INK else LIGHT, b)
            if heart > 0 then
                L.picture("heart", left + tw + 17 * u, cy, 14 * u, if on then INK else LIGHT, b)
            end
            L.put("body", 13.5, right, cy, by, if on then INK else GREY, b, 2)
        end
        if n > ROWS then
            local full = rh * ROWS
            rect(x + w + 6 * u, y + full * (P.top - 1) / n, 5 * u, full * ROWS / n, 1, 1, 1, 0.55 * a, 2 * u)
        end
        local w1 = L.put("body", 17, x, y + rh * ROWS + 24 * u, tostring(g.at), LIGHT, a)
        L.put("body", 17, x + w1 + 7 * u, y + rh * ROWS + 24 * u, "/ " .. n, GREY, a)
    end

    -- A card with a name and what there is to say about it. `rows`: { { name, draw(right, cy) or words } }. Returns where it ends.
    function P.draw_card(x: number, y: number, w: number, title: string, under: string, rows: { any }, a: number, extra: number?, draw_extra: any): number
        local u = L.u
        local ix, right = x + 20 * u, x + w - 20 * u
        local lines = L.wrap("head", 34, title, right - ix)
        local head = (18 + 36 * #lines + 32) * u + (extra or 0)
        local full = head + #rows * 40 * u + 8 * u
        L.card(x, y, w, full, a)
        for i, l in ipairs(lines) do
            L.put("head", 34, ix, y + (18 + 36 * i - 18) * u, l, LIGHT, a)
        end
        L.put("body", 17, ix, y + (18 + 36 * #lines + 12) * u, L.fit("body", 17, under, right - ix), GREY, a)
        if draw_extra then
            draw_extra(ix, y + (18 + 36 * #lines + 32) * u, right - ix)
        end
        for i, r in ipairs(rows) do
            local top = y + head + (i - 1) * 40 * u
            L.rule(ix, top, right - ix, a)
            L.put("head", 20, ix, top + 20.5 * u, r[1], LIGHT, a)
            if type(r[2]) == "function" then
                r[2](right, top + 20.5 * u)
            else
                L.put("body", 17, right, top + 20.5 * u, r[2], LIGHT, a, 2)
            end
        end
        return y + full
    end

    function P.draw(w: number, h: number)
        local t = clock()
        local a = math.clamp((t - P.opened) / 0.18, 0, 1)
        L.begin(h)
        local u = L.u
        L.shade(w, h, a)
        local g = P.tabs[P.tab]
        if not g then
            return
        end
        local x0, lw, cw = 22 * u, math.min(684 * u, w * 0.534), math.min(466 * u, w * 0.364)
        L.path(x0, 32 * u, tr("Open Mic"), if P.place then tr(P.place) else nil, a)
        draw_tabs(x0, lw + 11 * u, 63 * u, a)
        draw_list(g, x0, 100 * u, lw, a)

        local level = c.levels[P.level]
        local i = P.song()
        local tip = ""
        if i then
            local s = SONGS[i]
            local live = c.live()
            local mine = live and live.id == s.id
            local beat = if mine and live.pos then true else false
            local got = c.best(s.id)
            local best = if got and got[level.id] then got[level.id] else { 0, 0 }
            local rows = { { tr("Difficulty"), function(right: number, cy: number)
                right -= L.put("body", 17, right, cy, "<   >", LIGHT, a, 2) + 14 * u
                right -= L.put("body", 13.5, right, cy, string.format("%d / %d", P.level, #c.levels), GREY, a, 2) + 12 * u
                right -= L.put("body", 17, right, cy, tr(level.name), LIGHT, a, 2) + 10 * u
                L.slanted(right - 11 * u, cy - 5 * u, 11 * u, 10 * u, L.LEVELS[P.level], a)
            end } } :: { any }
            if level.id ~= "watch" then
                table.insert(rows, { tr("Your best"), if best[1] > 0 then function(right: number, cy: number)
                    L.stars(right, cy, 13 * u, best[2], LIGHT, a)
                    L.put("body", 17, right - 86 * u, cy, c.commas(best[1]), LIGHT, a, 2)
                end else tr("Not played yet") })
                table.insert(rows, { tr("Notes"), if mine then tostring(live.notes) else "" })
            end
            table.insert(rows, { tr("Length"), string.format("%d:%02d", s.length // 60, s.length % 60) })
            table.insert(rows, { tr("Tempo"), string.format("%.0f BPM", s.bpm) })
            if g.mixed and s.station then
                table.insert(rows, { tr("Station"), station(s.station) })
            end
            P.draw_card(w - 27 * u - cw, 100 * u, cw, s.title, s.by or "", rows, a, 62 * u, function(x: number, y: number, room: number)
                -- The preview: what sounds at this moment, low notes at the left (festival.asi measures it)
                local n = 32
                local gone = math.clamp(t - P.bars_at, 0, 0.1)
                P.bars_at = t
                for b = 0, n - 1 do
                    local code = if beat and live.bands then string.byte(live.bands, b + 1) else nil
                    local want, v = if code then (code - 93) / 33 else 0, P.bars[b] or 0
                    v = if want > v then v + (want - v) * math.min(1, gone * 45) else math.max(want, v - gone * 2.6) -- up at once, down slowly
                    P.bars[b] = v
                    local bh = 40 * u * math.clamp(v, 0.05, 1)
                    rect(x + b * (room + 4 * u) / n, y + 46 * u - bh, (room + 4 * u) / n - 4 * u, bh, LIGHT[1], LIGHT[2], LIGHT[3], a * (if beat then 0.95 else 0.35))
                end
            end)
            tip = if level.id == "watch" then tr("The band plays by itself. No notes, no score.") elseif mine and live.failed then tr("This song could not be read from the game.") elseif beat then tr("Preview playing") else tr("Loading preview")
        end

        local about = c.about() -- why songs are missing
        if about and not g.why then
            L.put("body", 17, x0, 657 * u, L.fit("body", 17, about, w - 46 * u), LIGHT, a)
        end

        -- What the buttons do
        local list = {}
        if i then
            table.insert(list, { tr("Jump A-Z"), button("letter_up"), button("letter_down") })
        end
        table.insert(list, { tr("Settings"), button("buttons") })
        if i then
            table.insert(list, { tr("Random"), button("random") })
            table.insert(list, { if c.favorite[SONGS[i].id] then tr("Remove favorite") else tr("Favorite"), button("favorite") })
            table.insert(list, { if level.id == "watch" then tr("Watch") else tr("Play"), button("play") })
        end
        table.insert(list, { tr("Exit"), button("back") })
        local left = L.prompts(w - 27 * u, 691 * u, list, P.pad, a)
        L.put("body", 17, x0, 691 * u, L.fit("body", 17, tip, left - x0), LIGHT, a)
    end

    -- The results: a card at the left, the band stays in view
    function P.draw_results(w: number, h: number, r: any, title: string, busy: boolean)
        L.begin(h)
        local u, t = L.u, clock() - r.at
        local a = math.min(1, t * 4)
        local x, cw = 22 * u - (1 - a) * 24 * u, 372 * u
        local rows = {} :: { any }
        for _, q in ipairs({ { tr("Perfect"), r.counts.PERFECT }, { tr("Great"), r.counts.GREAT }, { tr("Good"), r.counts.GOOD }, { tr("Missed"), r.counts.MISS },
            { tr("Accuracy"), string.format("%.1f%%", r.accuracy * 100) }, { tr("Timing"), r.timing or "" }, { tr("Best streak"), r.best }, { tr("Overdrives"), r.overs } }) do
            table.insert(rows, { q[1], tostring(q[2]) })
        end
        P.draw_card(x, 66 * u, cw, if r.full then tr("Full combo") elseif r.stars >= 3 then tr("Great show") else tr("Show's over"), title .. "  /  " .. tr(r.level), rows, a, 138 * u, function(ix: number, y: number, room: number)
            for i = 1, 5 do -- one after another
                local on = i <= r.stars and t > 0.35 + i * 0.22
                local pop = if on then math.max(0, 1 - (t - 0.35 - i * 0.22) * 4) else 0
                L.picture("star", ix + (17 + (i - 1) * 42) * u, y + 24 * u, (34 + 16 * pop) * u, if on then L.GOLD else LIGHT, a * (if on then 1 else 0.2))
            end
            local count = math.clamp((t - 0.3) / 1.2, 0, 1)
            L.put("head", 60, ix, y + 78 * u, c.commas(r.score * (1 - (1 - count) ^ 3)), LIGHT, a)
            L.put("body", 17, ix, y + 118 * u, if r.is_record then tr("New best") else tr("Your best: ") .. c.commas(r.record), if r.is_record then L.GOLD else GREY, a)
        end)
    end
    return P
end

return Page
