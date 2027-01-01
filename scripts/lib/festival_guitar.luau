-- Strumming on a guitar: which notes a strum plays, when a fret plays one by itself, and what a strum at nothing costs.
-- It knows the chart and the moments of the frets and the strum bar, and calls nothing of the game. Times are seconds into the song.
local Guitar = {}

local LATE_FRET = 0.050 -- the frets may come, go or change this long after the strum
local BOUNCE = 0.040 -- the bar springs back: a second strum this soon is the same one
local QUICK, QUICK_BEATS = 0.170, 0.35 -- s, or beats: a note this soon after the last one needs no strum (about a sixteenth)
local EARLY_FRET = 0.100 -- such a fret may be down this early; it then plays when its note comes
local STRUMMED_ANYWAY = 0.120 -- a note its fret has played already may still be strummed
local TOGETHER = 0.005 -- notes this close are one chord

type Group = { t: number, from: number, notes: { number }, lanes: { [number]: boolean }, many: number, top: number }

-- c: notes, beat, window, game() -> { done, first, streak, holding }, hit(note, t, exact), slip(t), let_go(lane, t)
function Guitar.new(c: any): any
    local M = {}
    local pending, waiting, hammered = nil :: number?, nil :: any, nil :: any
    local last_strum = -9.0
    local frets, free_until = {} :: { [number]: boolean }, {} :: { [number]: number }

    function M.reset()
        pending, waiting, hammered, last_strum, frets, free_until = nil, nil, nil, -9.0, {}, {}
    end

    local function group_at(i: number): (Group, number) -- and the first note after it
        local notes, done = c.notes, c.game().done
        local g: Group = { t = notes[i][1], from = i, notes = {}, lanes = {}, many = 0, top = 0 }
        while notes[i] and notes[i][1] - g.t < TOGETHER do
            if not done[i] then
                table.insert(g.notes, i)
                g.lanes[notes[i][2]] = true
                g.many += 1
                g.top = math.max(g.top, notes[i][2])
            end
            i += 1
        end
        return g, i
    end
    -- All of its frets and no others. Lower frets may stay down under a single note, as on a real neck, and a long note goes on.
    local function fits(g: Group, t: number): boolean
        for lane = 1, 4 do
            if g.lanes[lane] then
                if not frets[lane] then
                    return false
                end
            elseif frets[lane] and not c.game().holding[lane] and t > (free_until[lane] or -9) and not (g.many == 1 and lane < g.top) then
                return false
            end
        end
        return g.many > 0
    end
    local function find(t: number, window: number): Group?
        local best, i = nil :: Group?, c.game().first
        while c.notes[i] and c.notes[i][1] <= t + window do
            local g, after = group_at(i)
            if math.abs(g.t - t) <= window and fits(g, t) and (not best or math.abs(g.t - t) < math.abs(best.t - t)) then
                best = g
            end
            i = after
        end
        return best
    end
    local function play(g: Group, t: number, exact: boolean?)
        for _, i in ipairs(g.notes) do
            local lane = c.notes[i][2]
            c.hit(i, t, exact)
            free_until[lane] = c.notes[i][1] + c.notes[i][3] + 0.15 -- nobody lets go of a long note to the millisecond
            if not frets[lane] then
                c.let_go(lane, t)
            end
        end
    end

    -- A quick single note on another fret than the last one, which was hit
    local function by_fret_alone(g: Group): boolean
        local game, i = c.game(), g.from - 1
        if g.many ~= 1 or game.streak < 1 or i < 1 then
            return false
        end
        local before = c.notes[i][1]
        if g.t - before > math.max(QUICK, QUICK_BEATS * c.beat) then
            return false
        end
        while i >= 1 and before - c.notes[i][1] < TOGETHER do
            if game.done[i] ~= "hit" or g.lanes[c.notes[i][2]] then
                return false
            end
            i -= 1
        end
        return true
    end
    local function hammer(g: Group, t: number, exact: boolean?)
        waiting = nil
        if c.game().done[g.notes[1]] then
            return
        end
        hammered = g.t
        play(g, t, exact)
    end

    -- What is over by now
    function M.tick(t: number)
        if waiting and t >= waiting.group.t then
            hammer(waiting.group, waiting.group.t, true)
        end
        if pending and t > pending + LATE_FRET then
            local at = pending
            pending = nil
            c.slip(at)
        end
    end

    -- A fret went down or up; `now_down`: all that are down since
    function M.fret(t: number, now_down: { [number]: boolean })
        M.tick(t)
        frets = now_down
        if waiting and not fits(waiting.group, t) then -- it was there, only too early, and is gone again
            hammer(waiting.group, waiting.t)
        end
        if pending then
            local g = find(pending, c.window)
            if g then
                local at = pending
                pending, last_strum = nil, at
                play(g, at)
            end
            return
        end
        if waiting then
            return
        end
        local g = find(t, EARLY_FRET)
        if g and by_fret_alone(g) then
            if t >= g.t then
                hammer(g, t)
            else
                waiting = { group = g, t = t }
            end
        end
    end

    function M.strum(t: number, now_down: { [number]: boolean })
        M.tick(t)
        frets = now_down
        local g = find(t, c.window)
        if hammered and math.abs(t - hammered) < STRUMMED_ANYWAY and (not g or math.abs(g.t - t) >= math.abs(hammered - t)) then
            hammered, last_strum = nil, t
            return
        end
        if g then
            pending, waiting, last_strum = nil, nil, t
            play(g, t)
        elseif t - last_strum >= BOUNCE then
            pending = t
        end
    end
    return M
end

return Guitar
