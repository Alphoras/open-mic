-- The band's faces during a song. Nobody keeps one look for long, and no two change together; the better you play, the wilder they get.
-- The moods are the game's own. They move only the face, over whatever the body does.
local Faces = {}

local NONE = "" -- the face they came with
local BY_LEVEL = { -- by multiplier; what stands twice comes twice as often
    { "MoodDancingLowCool", "MoodDancingLowCool", "MoodConcentration", "MoodExcited", NONE },
    { "MoodDancingLowCool", "MoodDancingMedium", "MoodExcited", "MoodConcentration" },
    { "MoodExcited", "MoodDancingHeadbanging", "MoodDancingHigh", "MoodDancingLowCool" },
    { "MoodExcited", "MoodExcited", "MoodDancingHeadbanging", "MoodDancingHeadbanging", "MoodDancingHigh" },
}
local AFTER = { win = "MoodExcited", lose = "MoodFrustrated", stumble = "MoodFrustrated" }

function Faces.new(call: any, say: (string) -> ())
    local clock = vise.time.clock
    local F = { worn = {} :: { [string]: { mood: string, till: number } }, failed = false, changes = 0 }

    function F.wear(h: string, mood: string, seconds: number)
        local now = F.worn[h]
        if F.failed then
            return
        end
        if now and now.mood == mood then
            now.till = clock() + seconds
            return
        end
        if now and now.mood ~= NONE then
            call("PED::_CLEAR_PLAYER_FACIAL_MOOD", "h->", h)
        end
        if mood ~= NONE then
            local ok, why = call("PED::_SET_PLAYER_FACIAL_MOOD", "h,u32,u32->", h, vise.joaat(mood), 6)
            if not ok then
                F.failed = true
                say("faces stay as they are: " .. tostring(why))
            end
        end
        F.worn[h] = { mood = mood, till = clock() + seconds }
        F.changes += 1
    end

    -- On every tick of a song. `level`: 1 to 4. `who`: those who play, by handle; the crowd has faces of its own.
    function F.tick(who: { string }, level: number)
        local one = false -- a tick changes one face at most
        for _, h in ipairs(who) do
            local now = F.worn[h]
            if not one and (not now or clock() >= now.till) then
                local list = BY_LEVEL[math.clamp(level, 1, #BY_LEVEL)]
                local mood = list[math.random(#list)]
                if now and mood == now.mood then
                    mood = list[math.random(#list)]
                end
                F.wear(h, mood, 2.5 + 4.5 * math.random())
                one = true
            end
        end
    end
    -- All at once: "win", "lose" or "stumble"
    function F.all(who: { string }, what: string, seconds: number)
        for _, h in ipairs(who) do
            F.wear(h, AFTER[what], seconds * (0.8 + 0.4 * math.random()))
        end
    end
    -- Jason and Lucia must leave the stage with their own faces
    function F.clear(h: string)
        local now = F.worn[h]
        F.worn[h] = nil
        if now and now.mood ~= NONE then
            call("PED::_CLEAR_PLAYER_FACIAL_MOOD", "h->", h)
        end
    end
    return F
end

return Faces
