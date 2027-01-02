-- The screens around a song: getting on stage, the menu in the middle of a song, and the page for buttons and sound.
-- Like the song page they are drawn on the overlay; festival.luau feeds them.
local Screens = {}
local clock = vise.time.clock
local L = require("festival_look")
local tr = require("festival_locale")
local INK, LIGHT, GREY = L.INK, L.LIGHT, L.GREY

-- What a lane can be put on. Left out are the buttons that do something else during a song: D-pad down (the menu),
-- B (VI Emotes' wheel, unless you moved it), L (hair), M and P (the map and the pause menu), 7 to 9 (our tools).
local FREE_PADS = { "L2", "L1", "R1", "R2", "CROSS", "CIRCLE", "SQUARE", "TRIANGLE", "DPAD_LEFT", "DPAD_UP", "DPAD_RIGHT" }
local FREE_KEYS = { "SPACE", "SEMICOLON", "COMMA", "PERIOD", "LEFT", "RIGHT", "UP", "DOWN" }
for k in string.gmatch("ACDEFGHIJKNOQRSTUVWXYZ0123456", ".") do
    table.insert(FREE_KEYS, k)
end
local TIPS = {
    "Glowing notes charge your overdrive. Use it for double points and a wilder show.",
    "Long notes pay for as long as you hold them.",
    "The longer your streak, the more each note is worth, and the louder the crowd.",
    "Notes feel early or late at first? The mod learns your timing while you play.",
    "Choose Watch as the difficulty to sit back and see the band play.",
    "Custom buttons and the speed of the notes: open Settings on the song page.",
    "Every stage has a microphone on the big map.",
}
local BREAK = { { "resume", "Resume" }, { "restart", "Start over" }, { "controls", "Settings" }, { "songs", "Another song" }, { "quit", "Leave the stage" } }
local ROWS = { "pad", "own_pad", "keys", "own_keys", "speed", "music", "crowd", "done" }
local GUITAR_ROWS = { "pad", "strum", "keys", "own_keys", "speed", "music", "crowd", "done" } -- its frets are where they are

function Screens.new(c: any): any
    local M = { kind = "break", at = 1, opened = 0.0, capture = nil :: any, progress = 0.0, tip = 1, back_to = nil :: string? }
    local rect, image, P, set = c.rect, c.image, c.page, c.set

    function M.open(kind: string)
        M.kind, M.at, M.opened, M.capture, M.back_to = kind, 1, clock(), nil, nil
        P.let_go()
    end

    -- ---------------------------------------------------------------------
    -- Choosing your own buttons, one lane after the other
    -- ---------------------------------------------------------------------
    local function anything(pad: boolean): string?
        for _, n in ipairs(if pad then FREE_PADS else FREE_KEYS) do
            if pad and (vise.input.pad_is_down(n) or vise.input.pad_just_pressed(n)) or not pad and (vise.input.is_down(n) or vise.input.just_pressed(n)) then
                return n
            end
        end
        return nil
    end
    local function capture()
        local q = M.capture
        local n = anything(q.pad)
        if clock() - q.at > 12 or vise.input.is_down("DELETE") then -- changed your mind
            M.capture = nil
            P.let_go()
        elseif not n then
            q.free = true
        elseif q.free and not table.find(q.list, n) then
            q.free, q.at = false, clock()
            table.insert(q.list, n)
            if #q.list == 5 then
                set.own(q.pad, q.list)
                M.capture = nil
                P.let_go()
            end
        end
    end

    -- Does what the buttons say. Returns what was chosen, once something is.
    function M.go(hit: { [string]: boolean }): string?
        if M.capture then
            capture()
            return nil
        end
        local list = if M.kind == "break" then BREAK else ROWS
        M.at = (M.at - 1 + (if hit.down then 1 else 0) - (if hit.up then 1 else 0)) % #list + 1
        if M.kind == "break" then
            if hit.back then
                return "resume"
            elseif hit.play then
                local what = BREAK[M.at][1]
                if what ~= "controls" then
                    return what
                end
                M.open("controls")
                M.back_to = "break"
            end
            return nil
        end
        local row = (if set.info().pad.guitar then GUITAR_ROWS else ROWS)[M.at]
        local by = (if hit.right then 1 else 0) - (if hit.left then 1 else 0)
        if hit.back or (hit.play and row == "done") then
            if M.back_to then
                M.open("break")
                M.at = 3
                return nil
            end
            return "done"
        elseif row == "own_pad" or row == "own_keys" then
            if hit.play then
                M.capture = { pad = row == "own_pad", list = {}, free = false, at = clock() }
            end
        elseif by ~= 0 or hit.play then
            set.change(row, if by == 0 then 1 else by)
        end
        return nil
    end

    -- ---------------------------------------------------------------------
    -- Drawing, in the style of the game's own settings (festival_look.luau)
    -- ---------------------------------------------------------------------
    -- Your buttons, each over the colour of its lane. `s`: how high a button is
    local function lanes(x: number, y: number, s: number, pad: boolean, names: { string }, a: number, colours: any?)
        for i = 1, 5 do
            local col = if i == 5 then c.over else (colours or c.colours(pad))[i]
            rect(x, y + s * 1.2, s * 1.5, s * 0.12, col[1], col[2], col[3], a)
            if names[i] then
                L.key(names[i], pad, x + s * 0.75 - L.key_wide(names[i], pad, s * 0.92) / 2, y + s * 0.55, s * 0.92, a)
            end
            x += s * (if i == 4 then 2.1 else 1.72)
        end
    end
    local function backdrop(w: number, h: number, a: number)
        if not image("festival/ui/back.png", 0, 0, w, h, 1, 1, 1, a) then
            rect(0, 0, w, h, INK[1], INK[2], INK[3], a)
        end
    end
    -- Rows to choose from, like the game's. `value`: draws what stands at the right of a row
    local function menu(x: number, y: number, w: number, names: { string }, a: number, value: any)
        local u = L.u
        local rh = 42 * u
        for i, n in ipairs(names) do
            local on, top = i == M.at, y + (i - 1) * rh
            if on then
                L.chosen(x, top, w, rh, a)
            elseif i + 1 ~= M.at then
                L.line(x, top + rh, w, a)
            end
            L.put("body", 17, x + 12 * u, top + rh / 2, n, if on then INK else LIGHT, a)
            if value then
                value(i, on, x + w - 12 * u, top + rh / 2)
            end
        end
    end

    -- At the bottom right during a song, where the game has its own prompts
    function M.draw_exit(w: number, h: number, pad: boolean, share: number, button: string)
        L.begin(h)
        L.prompts(w - 27 * L.u, 691 * L.u, { { tr("Hold to pause or exit"), if pad then button else "DELETE" } }, pad, 1, share)
    end

    local function draw_break(w: number, h: number)
        local a = math.clamp((clock() - M.opened) / 0.15, 0, 1)
        L.begin(h)
        local u = L.u
        L.shade(w, h, a)
        L.path(22 * u, 32 * u, tr("Open Mic"), tr("Paused"), a)
        local names = {}
        for i, r in ipairs(BREAK) do
            names[i] = tr(r[2])
        end
        menu(22 * u, 100 * u, 324 * u, names, a, nil)
        local now = c.now()
        local cw = math.min(466 * u, w * 0.364)
        P.draw_card(w - 27 * u - cw, 100 * u, cw, now.title, now.by, now.rows, a, 20 * u, function(x: number, y: number, room: number)
            rect(x, y + 2 * u, room, 3 * u, 1, 1, 1, 0.22 * a)
            rect(x, y + 2 * u, room * now.share, 3 * u, LIGHT[1], LIGHT[2], LIGHT[3], a)
        end)
        L.prompts(w - 27 * u, 691 * u, { { tr("Select"), P.button("play") }, { tr("Resume"), P.button("back") } }, P.pad, a)
    end

    local NAMES = { pad = "Controller buttons", own_pad = "Set custom buttons", strum = "Strumming", keys = "Keyboard keys", own_keys = "Set custom keys",
        speed = "Note speed", music = "Song volume", crowd = "Crowd volume", done = "Done" }
    local ABOUT = {
        pad = "For the four lanes and the overdrive. Controller and keyboard both work at any time.",
        guitar = "For Xbox-style guitars. Orange or tilt starts the overdrive. Hold Back for the menu.",
        strum = "On: hold the frets and strum. Off: just press the frets.", own_pad = "Press five buttons in a row: one for each lane, then the overdrive.",
        keys = "For the four lanes and the overdrive. Controller and keyboard both work at any time.", own_keys = "Press five keys in a row: one for each lane, then the overdrive.",
        speed = "How fast the notes come towards you. The song itself stays as fast as it is.", music = "How loud the song is.",
        crowd = "How loud the crowd is. You hear it when you change it.", done = "Everything here is saved already.",
    }
    local function draw_controls(w: number, h: number)
        local a = math.clamp((clock() - M.opened) / 0.15, 0, 1)
        L.begin(h)
        local u = L.u
        backdrop(w, h, a)
        L.path(22 * u, 32 * u, tr("Open Mic"), tr("Settings"), a)
        local cw = math.min(466 * u, w * 0.364)
        local cx = w - 27 * u - cw
        local q = M.capture
        if q then
            local n = #q.list + 1
            local col = if n == 5 then c.over else c.lanes[n]
            L.put("head", 34, 22 * u, 190 * u, if n == 5 then tr("Now the overdrive") else string.format(tr("Lane %d of 4, from the left"), n), col, a)
            L.put("body", 17, 22 * u, 228 * u, if q.pad then tr("Press the button you want for it.") else tr("Press the key you want for it."), LIGHT, a)
            lanes(22 * u, 270 * u, 52 * u, q.pad, q.list, a, c.lanes)
            L.put("body", 13.5, 22 * u, 374 * u, if q.pad then tr("D-pad down stays free, because it opens the pause menu. Delete or a short wait cancels.")
                else tr("Keys the game needs during a song are left out. Delete cancels."), GREY, a)
            return
        end
        local info = set.info()
        local rows, names = if info.pad.guitar then GUITAR_ROWS else ROWS, {}
        for i, r in ipairs(rows) do
            names[i] = tr(NAMES[r])
        end
        menu(22 * u, 100 * u, math.min(684 * u, w * 0.534), names, a, function(i: number, on: boolean, right: number, cy: number)
            local row = rows[i]
            if row == "done" or string.sub(row, 1, 3) == "own" then
                return
            end
            local col = if on then INK else LIGHT
            right -= L.put("body", 17, right, cy, "<   >", col, a, 2) + 14 * u
            if row == "pad" or row == "keys" then
                L.put("body", 17, right, cy, tr(info[row].name), col, a, 2)
            elseif row == "strum" then
                L.put("body", 17, right, cy, if info.strum then tr("On") else tr("Off"), col, a, 2)
            else
                right -= L.put("body", 13.5, right, cy, "/ 10", if on then INK else GREY, a, 2) + 7 * u
                L.put("body", 17, right, cy, if info[row] == 0 then tr("Off") else tostring(info[row]), col, a, 2)
            end
        end)
        local row = rows[M.at]
        L.put("head", 20, cx, 118 * u, tr(NAMES[row]), LIGHT, a)
        L.line(cx, 138 * u, cw, 2 * a)
        for i, l in ipairs(L.wrap("body", 17, tr(ABOUT[if row == "pad" and info.pad.guitar then "guitar" else row]), cw)) do
            L.put("body", 17, cx, (138 + 25 * i) * u, l, LIGHT, a)
        end
        if row == "pad" or row == "own_pad" or row == "strum" or row == "keys" or row == "own_keys" then
            local pad = row == "pad" or row == "own_pad" or row == "strum"
            lanes(cx, 222 * u, 46 * u, pad, info[if pad then "pad" else "keys"].list, a)
        end
        local list = { { tr("Back"), P.button("back") } }
        if string.sub(row, 1, 3) == "own" or row == "done" then
            table.insert(list, 1, { tr("Select"), P.button("play") })
        else
            table.insert(list, 1, { tr("Change"), P.button("left"), P.button("right") })
        end
        L.prompts(w - 27 * u, 691 * u, list, P.pad, a)
    end

    function M.draw(w: number, h: number)
        if M.kind == "break" then
            draw_break(w, h)
        else
            draw_controls(w, h)
        end
    end

    -- On the way to the stage. `a`: how far the curtain is down
    function M.begin()
        M.progress, M.tip = 0, math.random(1, #TIPS)
    end
    function M.draw_loading(w: number, h: number, a: number, pad: boolean)
        L.begin(h)
        local u = L.u
        local q = c.loading()
        backdrop(w, h, a)
        local x = 22 * u
        local room = w - 2 * x
        L.path(x, 32 * u, tr("Open Mic"), if q.place then tr(q.place) else nil, a)
        if q.travel then
            L.put("body", 17, x, 196 * u, tr("On the way to"), GREY, a)
            L.put("head", 60, x, 244 * u, L.fit("head", 60, tr(q.travel), room), LIGHT, a)
        else
            local y = 200 * u
            for _, l in ipairs(L.wrap("head", 60, q.title, room)) do
                L.put("head", 60, x, y, l, LIGHT, a)
                y += 60 * u
            end
            L.put("body", 17, x, y - 14 * u, L.fit("body", 17, q.by, room), GREY, a)
            local tw = math.min(466 * u, room)
            y += 24 * u
            for _, r in ipairs({ { tr("Station"), q.station }, { tr("Difficulty"), q.level, q.level_rgb }, { tr("Notes"), q.notes } }) do
                if r[2] then
                    L.rule(x, y, tw, a)
                    L.put("head", 20, x, y + 20.5 * u, r[1], LIGHT, a)
                    local vw = L.put("body", 17, x + tw, y + 20.5 * u, r[2], LIGHT, a, 2)
                    if r[3] then
                        L.slanted(x + tw - vw - 21 * u, y + 15.5 * u, 11 * u, 10 * u, r[3], a)
                    end
                    y += 40 * u
                end
            end
            if q.notes then
                lanes(x, y + 22 * u, 44 * u, pad, c.buttons(pad), a)
                L.put("body", 13.5, x + 44 * u * 7.26 + 33 * u, y + 92 * u, tr("Overdrive"), GREY, a, 1)
            end
        end
        -- How far it is: glides to what is really done
        M.progress += (q.progress - M.progress) * 0.08
        L.put("body", 17, x, 626 * u, tr(q.step), LIGHT, a)
        rect(x, 648 * u, room, 3 * u, 1, 1, 1, 0.20 * a)
        rect(x, 648 * u, math.max(3 * u, room * math.min(1, M.progress)), 3 * u, LIGHT[1], LIGHT[2], LIGHT[3], a)
        if not q.travel then
            L.put("body", 17, x, 691 * u, L.fit("body", 17, tr(TIPS[M.tip]), room), GREY, a)
        end
    end
    return M
end

return Screens
