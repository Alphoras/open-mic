-- Near a stage: a small floating microphone over the place where you play, and the gentle turn of the camera towards it
-- when you hold L2. Drawn and turned by us; the prompt itself is the game's (festival_native.luau).
local Focus = {}
local clock = vise.time.clock
local HEIGHT, SEEN_FROM, CLEAR_FROM = 1.75, 12, 9.5 -- metres above the boards; where it begins to show, and is fully there
local LOOK_AT = 1.2 -- what the camera turns to, as high as a microphone
local PI = math.pi
local GLIDE = 1.0 -- how the game goes to where it is told to look: 1 in about 0.8 s, 0 at once

function Focus.new(c: any): any
    local F = { x = 0.0, y = 0.0, a = 0.0, size = 1.0, turning = false, turns = 0 }
    local call, say = c.call, c.say
    local seen, seen_at, on_screen, last = true, 0.0, false, clock()
    local held_since = nil :: number?
    local turn = nil :: any
    local works, refused = true, 0
    -- Does the game say when it is looking at something of its own? Only trusted once it has said no while L2 was held.
    local tells = false
    local LOOK = { c.joaat("INPUT_LOOK_LR"), c.joaat("INPUT_LOOK_UD") }

    local function wrap(v: number): number
        return (v + PI) % (2 * PI) - PI
    end
    local function steering(): boolean -- you turn the camera yourself
        if math.abs(vise.input.pad_axis("RX")) > 0.3 or math.abs(vise.input.pad_axis("RY")) > 0.3 then
            return true
        end
        for _, h in ipairs(LOOK) do
            local ok, v = call("PAD::GET_CONTROL_NORMAL", "i32,u32->f32", 0, h)
            if ok and type(v) == "number" and math.abs(v) > 0.3 then
                return true
            end
        end
        return false
    end
    local function game_focus(): boolean
        local okp, p = call("PLAYER::PLAYER_ID", "->i32")
        local ok, r = call("PLAYER::_IS_PLAYER_INTERACTIVE_FOCUSING", "i32->b", if okp and type(p) == "number" then p else 0)
        return ok and r == true
    end
    -- How far to turn towards the stage, sideways and up. The camera goes round you, so sideways counts from where you are.
    local function missing(k: any, x: number, y: number): (number?, number, number, number)
        local okc, cx, cy, cz = call("CAMERA::GET_GAMEPLAY_CAM_COORD", "->v3")
        local okr, pitch, _, yaw = call("CAMERA::GET_GAMEPLAY_CAM_ROT", "i32->v3", 2)
        if not okc or not okr or type(cx) ~= "number" or type(yaw) ~= "number" then
            return nil, 0, 0, 0
        end
        local far = math.max(0.5, math.sqrt((k.x - cx) ^ 2 + (k.y - cy) ^ 2))
        local up = math.clamp(math.atan2(k.z + LOOK_AT - cz, far), -0.45, 0.35)
        return wrap(math.atan2(x - k.x, k.y - y) - yaw), up - pitch, yaw, pitch
    end
    local function stop(why: string)
        if turn then
            if F.turns < 8 or why == "the camera does not follow" then
                say(string.format("the camera turned towards the stage: %.0f degrees in %.2f s, %s", math.deg(math.abs(turn.first) - math.abs(turn.left)), clock() - turn.at, why))
            end
            F.turns += 1
        end
        turn, F.turning = nil, false
    end

    -- Every tick. k: the stage beside you, or nil. free: nothing of ours or the game's is in the way.
    -- holding: L2 is down. may: asked once when you press it: do you look roughly there, with nobody in front?
    function F.tick(me: string?, k: any, free: boolean, holding: boolean, prompted: boolean, may: () -> boolean)
        local now = clock()
        local dt = math.min(0.1, now - last)
        last = now
        -- the camera
        local pressed = holding and not held_since
        held_since = if holding then held_since or now else nil
        if held_since and not k and not tells and now - held_since > 0.5 and now - held_since < 1.5 then
            tells = not game_focus()
        end
        if turn and steering() then
            stop("you took over")
        elseif turn and (not holding or not k or not free) then -- the game lets it roll out
            stop("you let go")
        end
        local x, y, z
        if me and k and free then
            x, y, z = c.coords(me)
        end
        local away = if x then math.sqrt((k.x - x) ^ 2 + (k.y - y) ^ 2) else 99
        if pressed and x and works and away > 0.6 and away < 6.5 and not steering() then
            local oka, armed = call("WEAPON::IS_PED_ARMED", "h,i32->b", me, 7)
            if not (oka and armed == true) and not (tells and game_focus()) and may() then
                local left, up, yaw, pitch = missing(k, x, y)
                if left and math.abs(left) < 1.1 and (math.abs(left) > 0.10 or math.abs(up) > 0.16) then -- else you look there already
                    turn = { at = now, first = left, left = left, to = wrap(yaw + left), up = pitch + up }
                    F.turning = true
                end
            end
        end
        if turn then
            -- The game is told where to look in the end and glides there by itself. Never a step a frame with a rate of 0: each of
            -- them counts as a camera cut, and frame generation then shows nothing new until it is over.
            local left, up = nil, 0.0
            if x then
                left, up = missing(k, x, y)
            end
            if not left then
                stop("no camera")
            else
                turn.left = left
                if math.abs(left) < 0.02 and math.abs(up) < 0.05 then
                    stop("there")
                elseif now - turn.at > 0.5 and math.abs(left) > 0.9 * math.abs(turn.first) and math.abs(turn.first) > 0.10 then
                    refused += 1 -- something else holds the camera: never fight with it
                    works = refused < 2
                    stop("the camera does not follow")
                elseif now - turn.at > 1.3 then
                    stop("nearly there")
                else
                    call("CAMERA::_CAM_SET_GAMEPLAY_HEADING_AND_PITCH", "f32,f32,f32,b->", turn.to, turn.up, GLIDE, false)
                end
            end
        end
        -- the microphone in the air
        local want = 0.0
        on_screen = false
        if x and not prompted then
            local mx, my, mz = k.x, k.y, k.z + HEIGHT
            if now > seen_at then
                seen_at = now + 0.3
                local ok, r = call("ENTITY::HAS_ENTITY_CLEAR_LOS_TO_COORD", "h,v3,b,b->b", me, mx, my, mz, false, false)
                seen = not ok or r == true or away < 4
            end
            if seen then
                want = math.clamp((SEEN_FROM - away) / (SEEN_FROM - CLEAR_FROM), 0, 1)
            end
        end
        if x and (want > 0 or F.a > 0.01) then
            local bx, by = buffer.create(8), buffer.create(8)
            local ok, on = call("GRAPHICS::GET_SCREEN_COORD_FROM_WORLD_COORD", "v3,buf,buf->b", k.x, k.y, k.z + HEIGHT, bx, by)
            if ok and on == true then
                F.x, F.y, on_screen = buffer.readf32(bx, 0), buffer.readf32(by, 0), true
                F.size = math.clamp(1.25 - away * 0.045, 0.75, 1.1)
            end
        end
        F.a += math.clamp((if on_screen then want else 0) - F.a, -dt * 6, dt * 4)
        if not x then
            F.a = 0
        end
        if F.a > 0.5 and not F.said then
            F.said = true
            say(string.format("the floating microphone is there, %.1f m away, at %.2f, %.2f of the screen", away, F.x, F.y))
        end
    end

    function F.draw(w: number, h: number)
        if F.a <= 0.01 or not on_screen then
            return
        end
        local r = h * 0.0165 * F.size
        local x, y = w * F.x, h * F.y + math.sin(clock() * 2.2) * h * 0.0015
        local a = F.a
        c.rect(x - r - 2, y - r - 2, r * 2 + 4, r * 2 + 4, 1, 1, 1, 0.85 * a, r + 2)
        c.rect(x - r, y - r, r * 2, r * 2, 0.05, 0.04, 0.08, 0.92 * a, r)
        c.image("festival/ui/mic.png", x - r * 0.78, y - r * 0.78, r * 1.56, r * 1.56, 1, 1, 1, a)
    end
    return F
end

return Focus
