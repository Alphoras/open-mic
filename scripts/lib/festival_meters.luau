-- What you read while you play, beside the notes: how far the song is, the way to the next star, accuracy, how early or
-- late you hit, and how you do against your own best. festival.luau feeds it; nothing here calls the game.
local Meters = {}
local tr = require("festival_locale")
local clock = vise.time.clock
local WHITE, SOFT, GOLD = { 1, 1, 1 }, { 0.82, 0.80, 0.92 }, { 1.0, 0.80, 0.25 }
local GREEN, RED, BLUE = { 0.45, 1.00, 0.55 }, { 1.0, 0.42, 0.42 }, { 0.30, 0.85, 1.00 }
local PARTS = 20 -- a run is remembered as the score after every twentieth of the song

function Meters.new(c: any): any
    local M = {}
    local rect, text, star, commas, windows, shares = c.rect, c.text, c.star, c.commas, c.windows, c.stars

    function M.time(s: number): string
        s = math.max(0, math.floor(s))
        return string.format("%d:%02d", s // 60, s % 60)
    end
    -- 0 to 1: what your hits were worth, of what they could have been. Nothing hit or missed yet: nil
    function M.accuracy(counts: { [string]: number }): number?
        local got, all = 0, counts.MISS
        for _, w in ipairs(windows) do
            got += counts[w[2]] * w[3] / windows[1][3]
            all += counts[w[2]]
        end
        return if all > 0 then got / all else nil
    end

    -- The score so far is written down as the song goes on; `rival` is the same list from your best run.
    function M.keep(g: any, share: number)
        for i = #g.run + 1, math.min(PARTS, math.floor(share * PARTS)) do
            g.run[i] = math.floor(g.score + 0.5)
        end
    end
    function M.read(list: any): { number }?
        local out = {}
        for v in string.gmatch(tostring(list or ""), "%d+") do
            table.insert(out, tonumber(v) :: number)
        end
        return if #out == PARTS then out else nil
    end
    function M.write(g: any): string
        M.keep(g, 1)
        return table.concat(g.run, ",")
    end
    function M.ahead(g: any, share: number): number? -- points more (or fewer) than your best run had here
        if not g.rival or share <= 0 or share > 1 then
            return nil
        end
        local at = share * PARTS
        local k = math.min(PARTS - 1, math.floor(at))
        local a, b = g.rival[k] or 0, g.rival[k + 1]
        return g.score - (a + (b - a) * (at - k))
    end

    -- At the very top, away from the stage: the song from start to end
    function M.song(cx: number, h: number, now: number, length: number, col: { number }, title: string)
        local bw, bh = h * 0.44, h * 0.008
        local x, y = cx - bw / 2, h * 0.060
        local share = math.clamp(now / length, 0, 1)
        text(cx, h * 0.022, if (utf8.len(title) or 0) > 60 then string.sub(title, 1, (utf8.offset(title, 59) :: number) - 1) .. ".." else title, h * 0.024, WHITE, 0.95, 2, 1)
        rect(x - 2, y - 2, bw + 4, bh + 4, 0, 0, 0, 0.55, bh / 2 + 2)
        rect(x, y, bw, bh, 1, 1, 1, 0.25, bh / 2)
        rect(x, y, math.max(bh, bw * share), bh, col[1], col[2], col[3], 1, bh / 2)
        local r = h * 0.008
        rect(x + bw * share - r, y + bh / 2 - r, r * 2, r * 2, 1, 1, 1, 1, r)
        text(x - h * 0.014, y - h * 0.010, M.time(now), h * 0.023, WHITE, 0.95, 2, 2)
        text(x + bw + h * 0.014, y - h * 0.010, M.time(length), h * 0.023, SOFT, 0.95, 1, 0)
    end

    local function bar(x: number, y: number, bw: number, bh: number, part: number, col: { number }, a: number)
        rect(x - 2, y - 2, bw + 4, bh + 4, 0, 0, 0, 0.55, bh / 2 + 2)
        rect(x, y, bw, bh, 1, 1, 1, 0.22, bh / 2)
        if part > 0.005 then
            rect(x, y, math.max(bh, bw * math.min(1, part)), bh, col[1], col[2], col[3], a, bh / 2)
        end
    end
    -- Left of the road, the mirror of the score: what points are multiplied by, and the overdrive. `right` is its right edge.
    function M.power(right: number, strike: number, h: number, g: any, p: any)
        local t = clock()
        local bw, bh, x = h * 0.190, h * 0.010, right - h * 0.190
        local pop = math.max(0, 1 - (t - g.mult_at) * 3)
        text(right, strike - h * (0.180 + 0.008 * pop), "x" .. p.worth, h * (0.050 + 0.016 * pop), p.colour, 1, 2, 2)
        bar(x, strike - h * 0.116, bw, bh, p.share, p.colour, 1)
        text(right, strike - h * 0.100, p.next, h * 0.023, WHITE, 0.9, 1, 2)
        local ready = g.energy >= p.from and not g.over
        local blink = if ready then 0.75 + 0.25 * math.sin(t * 8) else 1
        local gain = math.max(0, 1 - (t - g.gain_at) * 1.5)
        local y = strike - h * 0.046
        if gain > 0 then -- it was just charged
            rect(x - 5, y - 5, bw + 10, bh + 10, 1, 1, 1, 0.7 * gain, bh / 2 + 5)
        end
        bar(x, y, bw, bh, g.energy, p.over, blink)
        rect(x + bw * p.from - 1.5, y - h * 0.003, 3, bh + h * 0.006, 1, 1, 1, 0.9) -- from here on it can be started
        text(right, y + h * 0.016, if g.over then tr("OVERDRIVE") elseif ready then tr("Overdrive: press ") .. p.button else tr("Overdrive"), h * 0.023,
            if g.over or ready then p.over else WHITE, if g.over or ready then blink else 0.9, if g.over or ready then 2 else 1, 2)
    end

    -- Right of the road: score, accuracy and streak, the stars with the way to the next one, and your best
    function M.score(x: number, strike: number, h: number, g: any, got: number, most: number, share: number)
        local t = clock()
        text(x, strike - h * 0.180, commas(g.score), h * 0.050, WHITE, 1, 2, 0)
        local acc = M.accuracy(g.counts)
        text(x, strike - h * 0.122, (if acc then string.format("%.1f%%", acc * 100) else "") .. (if g.streak >= 2 then "     " .. g.streak .. tr(" in a row") else " "), h * 0.022, SOFT, 0.95, 1, 0)
        local pop = math.max(0, 1 - (t - g.star_at) * 2)
        for i = 1, 5 do
            star(x + h * (0.014 + 0.032 * (i - 1)), strike - h * 0.070, h * (0.013 + (if i == got then 0.010 * pop else 0)), if i <= got then GOLD else WHITE, if i <= got then 1 else 0.22)
        end
        local bw, bh, y = h * 0.190, h * 0.010, strike - h * 0.046
        local from, to = (shares[got] or 0) * most, (shares[got + 1] or 1) * most
        local part = if got >= #shares then 1 else math.clamp((g.score - from) / math.max(1, to - from), 0, 1)
        bar(x, y, bw, bh, part, GOLD, 1)
        text(x, y + h * 0.016, if got >= #shares then tr("All five stars") else string.format(tr("%s to star %d"), commas(math.ceil(to - g.score)), got + 1), h * 0.023, WHITE, 0.9, 1, 0)
        local ahead = M.ahead(g, share)
        if ahead then
            text(x, y + h * 0.046, (if ahead >= 0 then "+" else "-") .. commas(math.abs(ahead)) .. tr(" on your best"), h * 0.022, if ahead >= 0 then GREEN else RED, 0.9, 1, 0)
        end
    end

    -- Below the lanes: your last hits, left of the middle when they were early. The mark above is where they are on average.
    function M.timing(cx: number, y: number, h: number, g: any)
        local t, reach = clock(), windows[#windows][1] * 1000
        local half, bh = h * 0.115, h * 0.005
        for i = #windows, 1, -1 do
            local wide = half * windows[i][1] * 1000 / reach
            local col = ({ GOLD, BLUE, SOFT })[i]
            rect(cx - wide, y - bh / 2, wide * 2, bh, col[1] * 0.75, col[2] * 0.75, col[3] * 0.75, 0.9, 0)
        end
        rect(cx - 1, y - h * 0.008, 2, h * 0.016, 1, 1, 1, 0.9)
        local sum, n = 0, 0
        for _, m in ipairs(g.marks) do
            local age = (t - m.at) / 4
            sum += m.off
            n += 1
            if age < 1 then
                local col = if math.abs(m.off) <= windows[1][1] * 1000 then GOLD elseif math.abs(m.off) <= windows[2][1] * 1000 then BLUE else WHITE
                rect(cx + half * math.clamp(m.off / reach, -1, 1) - 1.5, y - h * 0.009, 3, h * 0.018, col[1], col[2], col[3], 1 - age)
            end
        end
        if n >= 4 then
            local s = h * 0.008
            rect(cx + half * math.clamp(sum / n / reach, -1, 1) - s / 2, y - h * 0.020, s, s, 1, 1, 1, 0.95, s / 2)
        end
        text(cx - half - h * 0.010, y - h * 0.012, tr("early"), h * 0.020, SOFT, 0.85, 1, 2)
        text(cx + half + h * 0.010, y - h * 0.012, tr("late"), h * 0.020, SOFT, 0.85, 1, 0)
    end
    function M.mark(g: any, off: number)
        table.insert(g.marks, { off = off, at = clock() })
        if #g.marks > 20 then
            table.remove(g.marks, 1)
        end
    end

    -- Seconds until notes come again, when there are none for a while
    function M.rest(g: any, notes: { any }, now: number, ahead: number): number?
        for i = math.max(1, g.first), #notes do
            local n = notes[i]
            if n[1] > now then
                local before = notes[i - 1]
                local free_from = if before then before[1] + before[3] else 0
                local left = n[1] - now
                return if n[1] - free_from >= 4 and now > free_from + 0.6 and left > ahead then left else nil
            end
        end
        return nil
    end

    -- A line that pops up over the road: a star, a long streak
    function M.cheer(g: any, words: string)
        g.banner, g.banner_at = words, clock()
    end
    function M.banner(cx: number, h: number, g: any)
        local age = clock() - g.banner_at
        if age < 1.5 then
            text(cx, h * 0.390 - math.min(age, 0.3) * h * 0.03, g.banner, h * (0.040 + 0.012 * math.max(0, 1 - age * 5)), GOLD, math.min(1, (1.5 - age) * 2.5), 2, 1)
        end
    end
    return M
end

return Meters
