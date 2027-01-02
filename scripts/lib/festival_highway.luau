-- ViceLuau drops draw_rect's radius and draw_image's tint. Keep the coloured
-- shapes in script-owned RGBA canvases and animate their size and opacity.
local H = {}
local ui = vise.ui
local function byte(v)
    return math.floor(255 * v + 0.5)
end

local function upload(w, h, pixels)
    local id = ui.canvas_create(w, h)
    if id and ui.canvas_update(id, pixels) then return id end
    if id then ui.canvas_destroy(id) end
    return false
end

-- Fill one symmetric scanline, including fractional coverage at the two edges.
local function row(pixels, w, y, inset, rgb, alpha)
    local left = math.floor(inset)
    local length = w - 2 * left
    if length < 2 then return end
    local offset = (y * w + left) * 4
    local edge = rgb .. string.char(byte(alpha * (1 - (inset - left))))
    buffer.writestring(pixels, offset, edge .. string.rep(rgb .. string.char(byte(alpha)), length - 2) .. edge)
end

local function capsule(w, h, rgb)
    local pixels = buffer.create(w * h * 4)
    local r = math.min(w, h) / 2
    for y = 0, h - 1 do
        local dy = math.max(0, r - math.min(y + 0.5, h - y - 0.5))
        row(pixels, w, y, r - math.sqrt(r * r - dy * dy), rgb, 1)
    end
    return upload(w, h, pixels)
end

local caps = {}
function H.rect(x, y, w, h, r, g, b, a, radius)
    if not radius or radius <= 0 then
        return ui.draw_rect(x, y, w, h, r, g, b, a)
    end
    if a <= 0 or w <= 0 or h <= 0 then return end
    -- Near and far notes share a shape. Bucket the continuously growing
    -- progress bars too, so there is no texture per pixel or resolution.
    local ratio = w / h
    local unit = if ratio > 5 then 16 else 64
    local aspect = if ratio > 5 then 2 ^ (math.round(math.log(ratio, 2) * 4) / 4) else math.round(ratio * 8) / 8
    local width = math.clamp(math.round(aspect * unit), 2, 1024)
    -- Numeric key to avoid allocating strings for every note on every frame.
    local red, green, blue = math.round(r * 255), math.round(g * 255), math.round(b * 255)
    local colour = (red * 256 + green) * 256 + blue
    local key = colour * 4096 + (if unit == 16 then 2048 else 0) + width
    local id = caps[key]
    if id == nil then
        id = capsule(width, unit, string.char(red, green, blue))
        caps[key] = id
    end
    if not id or not ui.canvas_draw(id, x, y, w, h, 1, 1, 1, a) then
        ui.draw_rect(x, y, w, h, r, g, b, a)
    end
end

-- Share one slightly lighter palette between the strike buttons, the native
-- note layer and its script fallback. Keep the white highlights at full intensity.
local palettes = {}
function H.lanes(source)
    if not palettes[source] then
        local palette = {}
        for lane, c in ipairs(source) do
            palette[lane] = { 0.06 + 0.94 * c[1], 0.06 + 0.94 * c[2], 0.06 + 0.94 * c[3] }
        end
        palettes[source] = palette
    end
    return palettes[source]
end

local road, stars = {}, {}
local function makeRoad(topScale, colour)
    local w, h = 384, 256
    local pixels = buffer.create(w * h * 4)
    local rgb = string.char(byte(colour[1]), byte(colour[2]), byte(colour[3]))
    for y = 0, h - 1 do
        local q = (y + 0.5) / h
        row(pixels, w, y, w * 0.5 * (1 - topScale) * (1 - q), rgb, 0.30 + 0.50 * q)
    end
    return upload(w, h, pixels)
end

local function makeStar(slices, gold)
    local pixels = buffer.create(40 * 18 * 4)
    local pixel = if gold then string.char(255, 204, 64, 255) else string.char(255, 255, 255, 255)
    for _, s in ipairs(slices) do
        local y = math.floor((s[2] + 1) * 18 / 1.81)
        local x = math.round((s[1] + 1) * 20)
        local right = math.round((s[1] + s[3] + 1) * 20)
        buffer.writestring(pixels, (y * 40 + x) * 4, string.rep(pixel, right - x))
    end
    return upload(40, 18, pixels)
end

-- Prepare a single layer per HUD update before a performance.
local layer = 0
function H.warm(topScale, colours, over, slices)
    layer += 1
    if layer == 1 then
        road.base = makeRoad(topScale, { 0.06, 0.05, 0.11 })
    elseif layer == 2 then
        road.red = makeRoad(topScale, { 1, 0, 0 })
    elseif layer <= #colours + 3 then
        local colour = colours[layer - 2] or over
        road[colour] = makeRoad(topScale, colour)
    else
        local gold = layer == #colours + 5
        stars[gold] = makeStar(slices, gold)
        if gold then H.warm = nil end
    end
end

function H.road(x, y, w, h, colour, over, level, pulse, hurt)
    -- The interpolated colour changes every frame. Blend the two cached endpoints.
    local normal, gold = pulse * (1 - level), pulse * level
    if not road.base or (normal > 0 and not road[colour]) or (gold > 0 and not road[over])
        or (hurt > 0 and not road.red) then return false end
    if not ui.canvas_draw(road.base, x, y, w, h) then return false end
    if normal > 0 then ui.canvas_draw(road[colour], x, y, w, h, 1, 1, 1, normal) end
    if gold > 0 then ui.canvas_draw(road[over], x, y, w, h, 1, 1, 1, gold) end
    if hurt > 0 then ui.canvas_draw(road.red, x, y, w, h, 1, 1, 1, hurt) end
    return true
end

function H.star(x, y, r, colour, alpha)
    local id = stars[colour[2] < 1]
    return id and ui.canvas_draw(id, x - r, y - r, r * 2, r * 1.81, 1, 1, 1, alpha)
end

return H
