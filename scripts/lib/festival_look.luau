-- How the screens of Open Mic look: like the game's own shops and settings. Narrow capitals for titles, tabs and buttons, a round
-- plain letter for everything else, thin lines that fade out, the chosen row white, and the game itself behind a dark fade.
-- Everything is measured in units of a picture 720 high, as in `L.u`.
local L = { u = 1.0, ready = false }
local INK, LIGHT, GREY, GOLD = { 0.126, 0.114, 0.173 }, { 0.957, 0.949, 0.969 }, { 0.71, 0.70, 0.77 }, { 1.0, 0.80, 0.25 }
L.INK, L.LIGHT, L.GREY, L.GOLD = INK, LIGHT, GREY, GOLD
L.LEVELS = { { 0.45, 1.00, 0.45 }, { 0.20, 0.85, 1.00 }, { 1.00, 0.80, 0.20 }, { 1.00, 0.35, 0.75 }, { 0.80, 0.78, 0.92 } }

-- `tall`: how high a line of the letter is for a size of 1. Each size is a picture of its own, and VISE has room for 32 of all mods
-- together, so there are only these, asked for before anything is drawn.
local KINDS = {
    head = { file = "BarlowCondensed-SemiBold.ttf", tall = 1.2, sizes = { 8.5, 15, 17.2, 20, 34, 60 }, have = {} :: { any } },
    body = { file = "Lexend.ttf", tall = 1.25, sizes = { 13.5, 17 }, have = {} :: { any } },
}
local rect, image, plain
local vice = vise.version and vise.version().engine == "luau (ViceHook)"
local cache, cached = {} :: { [string]: any }, 0

function L.start(c: any)
    rect, image, plain = c.rect, c.image, c.plain
end
-- Asks VISE for the letters, for a picture this high. True when all of them came.
function L.load(h: number): boolean
    local all = true
    for _, k in pairs(KINDS) do
        k.have = {}
        for _, em in ipairs(k.sizes) do
            local ok, id = pcall(vise.ui.load_font, "festival/fonts/" .. k.file, math.clamp(math.floor(em * h / 720 * k.tall + 0.5), 8, 128))
            if ok and id then
                table.insert(k.have, { em = em, id = id, px = math.clamp(math.floor(em * h / 720 * k.tall + 0.5), 8, 128) })
            else
                all = false
            end
        end
    end
    L.ready = false -- until the first of them was measured
    cache, cached = {}, 0
    return all
end
function L.begin(h: number)
    if L.u ~= h / 720 then
        cache, cached, L.ready = {}, 0, false
        L.u = h / 720
    end
end

-- The size nearest to the one asked for
local function face(kind: string, em: number): any
    local best = nil
    for _, f in ipairs(KINDS[kind].have) do
        if not best or math.abs(f.em - em) < math.abs(best.em - em) then
            best = f
        end
    end
    return best
end
local function said(kind: string, s: string): string
    return if kind == "head" then string.upper(s) else s
end
-- ViceLuau sizes system text in pixels, but its custom-font call always draws at 16 px.
-- Use the same DirectWrite face and size for layout and rendering, including CJK fallback.
local function metrics(kind: string, em: number, s: string)
    local key = kind .. em .. "|" .. s
    if cache[key] then return cache[key] end
    local px = em * L.u * (if kind == "head" then 0.92 else 1)
    local weight = if kind == "head" then 2 else 1
    local width, height = vise.ui.measure_text_px(s, px, weight)
    local m = { width = width, height = if height > 0 then height else px * 1.3, px = px, weight = weight }
    if width > 0 then
        if cached > 1500 then cache, cached = {}, 0 end
        cache[key], cached, L.ready = m, cached + 1, true
    else
        m.width = (utf8.len(s) or #s) * px
    end
    return m
end
function L.wide(kind: string, em: number, s: string): number
    if s == "" then return 0 end
    s = said(kind, s)
    if vice then return metrics(kind, em, s).width end
    local key = kind .. em .. "|" .. s
    local w = cache[key]
    if not w then
        local f = face(kind, em)
        local got = if f and not string.find(s, "[^ -~]") then vise.ui.measure_text(s, f.id) else nil
        if not got or got <= 0 then -- not made yet: a guess, and not kept
            local count = utf8.len(s) or #s
            return count * em * L.u * (if count < #s then 1 elseif kind == "head" then 0.43 else 0.58)
        end
        if cached > 1500 then
            cache, cached = {}, 0
        end
        cache[key], cached = got, cached + 1
        w, L.ready = got, true
    end
    return w
end
-- Writes `s` so that its capitals are centred on `cy`. `align`: 0 from x on, 1 around it, 2 up to it. Returns how wide it is.
function L.put(kind: string, em: number, x: number, cy: number, s: string, col: { number }, a: number, align: number?, shadow: boolean?): number
    if s == "" then return 0 end
    s = said(kind, s)
    if vice then
        local m = metrics(kind, em, s)
        x -= m.width * (align or 0) / 2
        local y = cy - m.height / 2
        if shadow then
            vise.ui.draw_text_px(x + L.u, y + L.u, s, m.px, 0, 0, 0, a * 0.8, m.weight, 0)
        end
        vise.ui.draw_text_px(x, y, s, m.px, col[1], col[2], col[3], a, m.weight, 0)
        return m.width
    end
    local f = face(kind, em)
    local w = L.wide(kind, em, s)
    x -= w * (align or 0) / 2
    local real = if f and not string.find(s, "[^ -~]") then vise.ui.measure_text(s, f.id) else nil
    if not real or real <= 0 then
        plain(x, cy - em * L.u * 0.66, s, em * L.u * 1.2, col, a, if kind == "head" then 2 else 1, 0)
        return w
    end
    local size = f.px / KINDS[kind].tall -- both letters stand on a line exactly one size below their top; capitals are 0.7 high
    local px, py = math.floor(x + 0.5), math.floor(cy + size * 0.35 - size + 0.5)
    if shadow then
        local d = math.max(1, math.floor(L.u + 0.5))
        vise.ui.draw_text(px + d, py + d, s, 0, 0, 0, a * 0.7, f.id)
        vise.ui.draw_text(px - d, py + d, s, 0, 0, 0, a * 0.35, f.id)
    end
    vise.ui.draw_text(px, py, s, col[1], col[2], col[3], a, f.id)
    return w
end
-- Find a whole-codepoint prefix. A long CJK sentence may have no spaces at all.
local function prefix(kind: string, em: number, s: string, room: number, suffix: string): string
    local lo, hi = 0, utf8.len(s) or 0
    while lo < hi do
        local mid = math.ceil((lo + hi) / 2)
        local part = string.sub(s, 1, (utf8.offset(s, mid + 1) or #s + 1) - 1)
        if L.wide(kind, em, part .. suffix) <= room then
            lo = mid
        else
            hi = mid - 1
        end
    end
    return string.sub(s, 1, (utf8.offset(s, lo + 1) or #s + 1) - 1)
end
function L.fit(kind: string, em: number, s: string, room: number): string
    if L.wide(kind, em, s) <= room then
        return s
    end
    if room < L.wide(kind, em, "..") then return "" end
    local key = "fit" .. kind .. em .. "|" .. math.floor(room) .. "|" .. s
    if cache[key] then
        return cache[key]
    end
    local out = string.gsub(prefix(kind, em, s, room, ".."), "[%s%-,]+$", "") .. ".."
    if L.ready then
        cache[key], cached = out, cached + 1
    end
    return out
end
function L.wrap(kind: string, em: number, s: string, room: number): { string }
    if L.wide(kind, em, s) <= room then
        return { s }
    end
    if string.find(s, "[\228-\233]") then
        local left = prefix(kind, em, s, room, "")
        return { left, L.fit(kind, em, string.sub(s, #left + 1), room) }
    end
    local line, rest = "", s
    for word in string.gmatch(s, "%S+%s*") do
        if line ~= "" and L.wide(kind, em, line .. word) > room then
            break
        end
        line ..= word
        rest = string.sub(s, #line + 1)
    end
    return if rest ~= "" then { L.fit(kind, em, line, room), L.fit(kind, em, rest, room) } else { L.fit(kind, em, line, room) }
end

-- ---------------------------------------------------------------------
-- Shapes
-- ---------------------------------------------------------------------
local function art(name: string, x: number, y: number, w: number, h: number, col: { number }, a: number): boolean
    return image("festival/ui/" .. name .. ".png", x, y, w, h, col[1], col[2], col[3], a) and true or false
end
function L.picture(name: string, x: number, y: number, s: number, col: { number }, a: number)
    -- ViceLuau applies opacity but ignores image tint. White artwork disappears on the selected row.
    if vice and (col == INK or col == GOLD) and (name == "star" or name == "heart") then
        L.put("body", s / L.u, x, y, if name == "star" then "★" else "♥", col, a, 1)
        return
    end
    art(name, x - s / 2, y - s / 2, s, s, col, a)
end
-- The dark fade over the game: nearly solid at the left, clearer where there is only a card
function L.shade(w: number, h: number, a: number)
    if not art("shade", 0, 0, w, h, LIGHT, a) then
        rect(0, 0, w, h, INK[1], INK[2], INK[3], 0.85 * a)
    end
end
function L.line(x: number, y: number, w: number, a: number)
    art("line", x, math.floor(y), w, math.max(1, math.floor(L.u + 0.5)), LIGHT, 0.34 * a)
end
function L.rule(x: number, y: number, w: number, a: number) -- one that does not fade
    rect(x, math.floor(y), w, math.max(1, math.floor(L.u + 0.5)), 1, 1, 1, 0.19 * a)
end
function L.card(x: number, y: number, w: number, h: number, a: number)
    rect(x, y, w, h, 0.149, 0.133, 0.20, 0.86 * a)
end
-- The chosen row: white, and clear towards its end
function L.chosen(x: number, y: number, w: number, h: number, a: number)
    local d = math.max(1, math.floor(L.u + 0.5))
    art("chosen", x, y, w, h, LIGHT, a)
    rect(x, y, w, d, 1, 1, 1, 0.42 * a)
    rect(x, y + h - d, w, d, 1, 1, 1, 0.42 * a)
    rect(x, y + d, d, h - 2 * d, 1, 1, 1, 0.42 * a)
    rect(x + w - d, y + d, d, h - 2 * d, 1, 1, 1, 0.42 * a)
end
function L.slanted(x: number, y: number, w: number, h: number, col: { number }, a: number)
    local s = h * 0.18 -- leans like the game's tabs
    if vice and col ~= LIGHT then
        for i = 0, math.ceil(h) - 1 do
            rect(x + s * (1 - i / h), y + i, w - s, 1, col[1], col[2], col[3], a)
        end
        return
    end
    art("slant_left", x, y, s, h, col, a)
    rect(x + s, y, w - 2 * s, h, col[1], col[2], col[3], a)
    art("slant_right", x + w - s, y, s, h, col, a)
end
function L.stars(right: number, cy: number, s: number, n: number, col: { number }, a: number)
    for q = 1, 5 do
        L.picture("star", right - s / 2 - (5 - q) * s * 1.16, cy, s, col, a * (if q <= n then 1 else 0.25))
    end
end

-- ---------------------------------------------------------------------
-- Buttons
-- ---------------------------------------------------------------------
local SHAPE = { CROSS = "A", CIRCLE = "B", SQUARE = "X", TRIANGLE = "Y" }
local XNAME = { L1 = "LB", R1 = "RB", L2 = "LT", R2 = "RT", SHARE = "BACK" }
local SAY = { PAGEUP = "PgUp", PAGEDOWN = "PgDn", ENTER = "Enter", DELETE = "Delete", SPACE = "Space", SEMICOLON = ";", COMMA = ",", PERIOD = ".",
    LEFT = "Left", RIGHT = "Right", UP = "Up", DOWN = "Down" }
local function drawn(b: string, pad: boolean): string? -- the picture there is for a button, if any
    if not pad then
        return nil
    elseif string.sub(b, 1, 5) == "DPAD_" then
        return "pad_" .. string.lower(string.sub(b, 6))
    end
    return if SHAPE[b] and vise.input.pad_type() ~= "xbox" then "pad_" .. string.lower(b) else nil
end
local function name_of(b: string, pad: boolean): string
    return if pad and vise.input.pad_type() == "xbox" then SHAPE[b] or XNAME[b] or b else SAY[b] or b
end
function L.key_wide(b: string, pad: boolean, s: number): number
    return if drawn(b, pad) then s else math.max(s, L.wide("head", s / L.u * 0.66, name_of(b, pad)) + s * 0.56)
end
-- A button or key, `s` high, from x on and centred on cy. Returns how wide it is.
function L.key(b: string, pad: boolean, x: number, cy: number, s: number, a: number): number
    local pic = drawn(b, pad)
    if pic then
        L.picture(pic, x + s / 2, cy, s, LIGHT, a)
        return s
    end
    local w = L.key_wide(b, pad, s)
    rect(x, cy - s * 0.43, w, s * 0.86, LIGHT[1], LIGHT[2], LIGHT[3], a, if pad and SHAPE[b] then s * 0.43 else s * 0.2)
    L.put("head", s / L.u * 0.66, x + w / 2, cy, name_of(b, pad), INK, a, 1)
    return w
end
-- Like the game's own prompts, measured from pictures of them: fat narrow capitals 12 high, set a little apart, with a thin dark
-- edge, and a small key beside them.
local LETTER, KEY, PICTURE = 17.2, 13, 18
local function letters(s: string, x: number, cy: number, a: number)
    local f = face("head", LETTER)
    local u = L.u
    local apart, fat, edge = 0.65 * u, 0.42 * u, 0.75 * u
    if not f or string.find(s, "[^ -~]") or (vise.ui.measure_text("E", f.id) or 0) <= 0 then
        L.put("head", LETTER, x, cy, s, LIGHT, a, 0, true)
        return
    end
    local size = f.px / KINDS.head.tall
    local y = cy + size * 0.35 - size
    local at = {}
    for i = 1, #s do
        at[i] = x
        x += L.wide("head", LETTER, string.sub(s, i, i)) + apart
    end
    for _, d in ipairs({ { -edge - fat, -edge }, { edge + fat, -edge }, { -edge - fat, edge }, { edge + fat, edge } }) do
        for i = 1, #s do
            local c = string.sub(s, i, i)
            if c ~= " " then
                vise.ui.draw_text(at[i] + d[1], y + d[2], c, 0, 0, 0, a * 0.9, f.id)
            end
        end
    end
    for i = 1, #s do
        local c = string.sub(s, i, i)
        if c ~= " " then
            vise.ui.draw_text(at[i] - fat, y, c, LIGHT[1], LIGHT[2], LIGHT[3], a, f.id)
            vise.ui.draw_text(at[i] + fat, y, c, LIGHT[1], LIGHT[2], LIGHT[3], a, f.id)
        end
    end
end
local function letters_wide(s: string): number
    if vice or string.find(s, "[^ -~]") then
        return L.wide("head", LETTER, s)
    end
    local w = 0
    for i = 1, #s do
        w += L.wide("head", LETTER, string.sub(s, i, i)) + 0.65 * L.u
    end
    return w
end
local function cap_wide(b: string, pad: boolean): number
    local u = L.u
    return if drawn(b, pad) then PICTURE * u else math.max(KEY * 1.2 * u, L.wide("head", 8.5, name_of(b, pad)) + 7 * u)
end
local function cap(b: string, pad: boolean, x: number, cy: number, a: number)
    local u = L.u
    local pic, w = drawn(b, pad), cap_wide(b, pad)
    if pic then
        L.picture(pic, x + w / 2, cy, PICTURE * u, LIGHT, a)
        return
    end
    local h = KEY * u
    rect(x, cy - h / 2, w, h, LIGHT[1], LIGHT[2], LIGHT[3], a, 2 * u)
    L.put("head", 8.5, x + w / 2, cy, name_of(b, pad), INK, a, 1)
end
-- At the bottom right, as in the game: what it does, then the button. `list`: { { "Play", "CROSS" }, { "Jump", "L2", "R2" } }, left to right.
-- `held`: how much of the time you have to hold the last button is over, 0 to 1
L.rows_below = 0 -- how many prompts of the game's own stand there already: ours go above them, as the game stacks its own
function L.prompts(right: number, cy: number, list: { any }, pad: boolean, a: number, held: number?): number
    local u = L.u
    cy -= L.rows_below * 34.7 * u
    for i = #list, 1, -1 do
        local one = list[i]
        for k = #one, 2, -1 do
            local w = cap_wide(one[k], pad)
            right -= w
            cap(one[k], pad, right, cy, a)
            if held and held > 0 and i == #list and k == #one then
                local y = cy + (if drawn(one[k], pad) then PICTURE else KEY) * u / 2 + 2.5 * u
                rect(right, y, w, 2 * u, 0, 0, 0, 0.55 * a)
                rect(right, y, w * math.min(1, held), 2 * u, LIGHT[1], LIGHT[2], LIGHT[3], a)
            end
            right -= 4 * u
        end
        right -= 4 * u
        local s = string.upper(one[1])
        right -= letters_wide(s)
        letters(s, right, cy, a)
        right -= 16 * u
    end
    return right
end
-- At the top left: where you are, as the game's shops say it
function L.path(x: number, cy: number, first: string, second: string?, a: number)
    if second then
        local w = L.put("head", 20, x, cy, first .. " /", GREY, a * 0.9)
        L.put("head", 20, x + w + 6 * L.u, cy, second, LIGHT, a)
    else
        L.put("head", 20, x, cy, first, LIGHT, a)
    end
end
return L
