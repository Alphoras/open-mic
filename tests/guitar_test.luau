-- What a strum plays, tried without the game: the rig's mode "strum" runs it and looks for its lines in the log.
local Guitar = require("festival_guitar")
local G, R, Y, B = 1, 2, 3, 4
local failed, tried = 0, 0
-- steps: { time, "frets down", strum? }. Says what was hit, and "!" for a strum at nothing
local function play(notes: { any }, steps: { any }, streak: number?): string
    local out, game = {}, { done = {}, first = 1, streak = streak or 5, holding = {} }
    local M = Guitar.new({ notes = notes, beat = 0.5, window = 0.110, game = function() return game end,
        hit = function(i, t, exact)
            game.done[i] = "hit"
            game.streak += 1
            if notes[i][3] > 0 then game.holding[notes[i][2]] = true end
            table.insert(out, i .. (if exact then "=" else ""))
        end,
        slip = function() game.streak = 0 table.insert(out, "!") end,
        let_go = function(lane) game.holding[lane] = nil end })
    local before = ""
    for _, s in ipairs(steps) do
        local down = {}
        for l in string.gmatch(s[2], "%d") do down[tonumber(l)] = true end
        if s[2] ~= before then
            for l = 1, 4 do if not down[l] then game.holding[l] = nil end end
            M.fret(s[1], down)
            before = s[2]
        end
        if s[3] then M.strum(s[1], down) end
    end
    M.tick(99)
    return table.concat(out, " ")
end
local function check(got: string, want: string, what: string)
    tried += 1
    if got ~= want then
        failed += 1
        vise.log("[guitar test] FAIL " .. what .. ": " .. got .. ", not " .. want)
    end
end
local one, far = { { 1, G, 0 } }, { { 1, G, 0 }, { 1.5, R, 0 } }
local quick = { { 1, G, 0 }, { 1.125, R, 0 }, { 1.25, Y, 0 } }
check(play(one, { { 0.9, "1" }, { 1, "1", true }, { 1.06, "" } }), "1", "a strum plays its fret")
check(play(one, { { 1, "1" }, { 1.1, "" } }), "", "a fret alone plays nothing")
check(play(one, { { 1, "", true }, { 1.03, "1" } }), "1", "a fret just after the strum")
check(play(one, { { 1, "", true }, { 1.08, "1" } }), "!", "a fret long after the strum")
check(play({ { 1, R, 0 } }, { { 0.8, "1" }, { 1, "1", true }, { 1.02, "" }, { 1.021, "2" } }), "1", "a change of frets just after the strum")
check(play(far, { { 0.9, "1" }, { 1, "1", true }, { 1.5, "1", true }, { 1.52, "" }, { 1.521, "2" } }), "1 2", "the same after a note that was hit")
check(play({ { 1, R, 0 } }, { { 0.8, "3" }, { 1, "23", true }, { 1.03, "2" } }), "1", "a fret let go just after the strum")
check(play({ { 1, B, 0 } }, { { 0.8, "1" }, { 1, "14", true } }), "1", "lower frets may stay down")
check(play(one, { { 1, "12", true } }), "!", "a higher fret is wrong")
check(play(far, { { 1, "1234", true }, { 1.5, "1234", true } }), "! !", "all four frets do not play a song")
check(play({ { 1, G, 0 }, { 1, Y, 0 } }, { { 0.99, "1" }, { 1, "13", true } }), "1 2", "a chord")
check(play({ { 1, G, 0 }, { 1, Y, 0 } }, { { 1, "1", true }, { 1.02, "13" } }), "1 2", "a chord that comes together late")
check(play({ { 1, G, 0 }, { 1, Y, 0 } }, { { 1, "123", true } }), "!", "a chord with one fret too many")
check(play({ { 1, G, 2 }, { 2, R, 0 } }, { { 1, "1", true }, { 2, "12", true } }), "1 2", "another note under a long one")
check(play({ { 1, B, 1 }, { 2.1, G, 0 } }, { { 1, "4", true }, { 2.1, "14", true } }), "1 2", "a long note let go a little late")
check(play({ { 1, B, 2 }, { 2, G, 0 }, { 2, R, 0 } }, { { 1, "4", true }, { 2, "124", true } }), "1 2 3", "a chord under a long note")
check(play(one, { { 1, "1", true }, { 1.02, "1", true } }), "1", "the bar springs back")
check(play(one, { { 1, "1", true }, { 1.3, "1", true } }), "1 !", "a strum too many")
check(play(quick, { { 1, "1", true }, { 1.13, "12" }, { 1.26, "123" } }), "1 2 3", "quick notes by the frets alone")
check(play(quick, { { 1, "1", true }, { 1.08, "12" }, { 1.21, "123" } }), "1 2= 3=", "a quick fret that is a little early")
check(play(quick, { { 1, "1", true }, { 1.13, "2" }, { 1.135, "2", true }, { 1.25, "3" }, { 1.255, "3", true } }), "1 2 3", "quick notes strummed all the same")
check(play(quick, { { 1, "1", true }, { 1.10, "2" }, { 1.12, "2", true }, { 1.22, "3" }, { 1.24, "3", true } }), "1 2 3", "the same with the frets down first")
check(play(quick, { { 1.13, "12" }, { 1.26, "123" } }, 0), "", "not without a note before it")
check(play(far, { { 1, "1", true }, { 1.5, "12" } }), "1", "a slow note needs its strum")
check(play({ { 1, R, 0 }, { 1.125, G, 0 } }, { { 1, "12", true }, { 1.13, "1" } }), "1 2", "a fret let go plays the one below it")
check(play({ { 1, G, 0 }, { 1.125, G, 0 } }, { { 1, "1", true }, { 1.1, "" }, { 1.13, "1" } }), "1", "the same fret again needs a strum")
check(play({ { 1, G, 0 }, { 1.125, R, 0 }, { 1.125, Y, 0 } }, { { 1, "1", true }, { 1.13, "23" } }), "1", "a quick chord needs a strum")
check(play({ { 1, G, 0 }, { 1.125, G, 0 }, { 1.25, G, 0 } }, { { 1, "1", true }, { 1.125, "1", true }, { 1.25, "1", true } }), "1 2 3", "the same fret strummed quickly")
vise.log(string.format("[guitar test] %d of %d right", tried - failed, tried))
return true
