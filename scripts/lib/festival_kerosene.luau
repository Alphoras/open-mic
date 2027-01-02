-- Loaded only on ViceLuau. Keep the stage's request/poll/release protocol:
-- Kerosene creates models on its worker fiber, never inside the event handler.
local K = {}

-- VISE 1.0.2.1 names missing from ViceLuau 0.40.0. Pass the full hex string
-- so a 64-bit native id never passes through a Luau number.
K.aliases = {
    ["AUDIO::_SET_SPEECH_DISABLED_FOR_PED"] = "0xEF70C8D858ADD389",
    ["AUDIO::_TURN_AMBIENT_EMITTER_RADIO_OFF"] = "0xAAF5D19F69153025",
    ["AUDIO::_TURN_AMBIENT_EMITTER_RADIO_ON"] = "0xAAC8A97B64B0F9E2",
    ["CAMERA::_CAM_SET_GAMEPLAY_HEADING_AND_PITCH"] = "0xE18B647351886512",
    ["GRAPHICS::_START_PTFX_LOOPED_AT_COORD"] = "0x98DF1D7AC33CD18C",
    ["HUD::_UI_PROMPT_ALLOW_PROMPT_TYPE"] = "0x81B7D300CAD6E34D",
    ["MISC::_GET_PAUSE_STATE_FLAGS"] = "0x720E1FEEB8C2F549",
    ["PED::_IS_PED_USING_HAND_ITEM"] = "0x2F6EB4591092CCC0",
    ["PLAYER::PLAYER_ID"] = "0xBE0F39BFDF49C015",
    ["PLAYER::SET_PLAYER_CONTROL"] = "0xD9EE36D7A7D55161",
    ["PLAYER::_GET_IS_BLOCKED_ENTITY_FOR_PLAYER_INTERACTION"] = "0xD77E69A98E3441C5",
    ["PLAYER::_GET_IS_BLOCKED_ENTITY_FOR_PLAYER_TARGETING"] = "0x17E941E849DD4541",
    ["PLAYER::_GET_PARTNER_PED"] = "0xDA47D31E9BE29968",
    ["PLAYER::_GET_PLAYER_CHARACTER_HASH"] = "0x6BB683FC651CCE47",
    ["PLAYER::_IS_PLAYER_INTERACTIVE_FOCUSING"] = "0xF8F71B7DE5AE4019",
    ["PLAYER::_SET_BLOCK_ENTITY_FOR_PLAYER_INTERACTION"] = "0xB75562FC1AFDD722",
    ["PLAYER::_SET_BLOCK_ENTITY_FOR_PLAYER_TARGETING"] = "0x4FBF328F0E1881D9",
}
local clock = vise.time.clock
local session = string.format("%.0f", clock() * 1000000)
local next_id = 0
local requests = {}
local peds = {}
local next_status, next_snapshot = 0, 0
local last_reply = -10
local action, show_stages = nil, false
local open_until = 0

local function send(msg)
    msg.session = session
    vise.events.emit("openmic.request", msg)
end

local function handle(s)
    if type(s) == "string" and #s == 32 and not string.find(s, "[^%x]") then
        return (string.gsub(s, "..", function(pair)
            return string.char(tonumber(pair, 16))
        end))
    end
    return nil
end

vise.events.on("openmic.control", function(msg)
    if type(msg) ~= "table" then return end
    if msg.cmd == "open" or msg.cmd == "stop" then
        action = msg.cmd
        open_until = clock() + 2
    elseif msg.cmd == "markers" then
        show_stages = true
    elseif msg.cmd == "hide" then
        show_stages = false
    elseif msg.cmd == "alive" then
        last_reply = clock()
    end
end)

vise.events.on("openmic.result", function(msg)
    if type(msg) ~= "table" or msg.session ~= session then return end
    local r = requests[msg.id]
    if r then
        r.h = handle(msg.handle)
        r.state = if r.h then 2 else 3
    end
end)

vise.events.on("openmic.peds", function(list)
    if type(list) ~= "table" then return end
    local snapshot = {}
    for _, value in ipairs(list) do
        local h = handle(value)
        if h then table.insert(snapshot, h) end
    end
    peds = snapshot
end)

function K.connected()
    return clock() - last_reply < 5
end

function K.tick(mode, stages, paused)
    local now = clock()
    if now >= next_status then
        next_status = now + 1
        send({ cmd = "status", mode = mode, stages = #stages })
    end
    if show_stages then
        show_stages = false
        for _, p in ipairs(stages) do
            send({ cmd = "marker", id = p.i, x = p.x, y = p.y, z = p.z })
        end
    end
    if action == "open" and paused() then
        if now >= open_until then action = nil end
        return nil
    end
    local command = action
    action = nil
    return command
end

function K.release(id, accepted)
    requests[id] = nil
    send({ cmd = "release", id = id, accepted = accepted })
end

function K.native(name, arg, x, y, z, heading)
    if name == "VISE::_POOL_SNAPSHOT" then
        if clock() >= next_snapshot then
            next_snapshot = clock() + 0.4
            send({ cmd = "snapshot" })
        end
        return #peds
    elseif name == "VISE::_POOL_SNAPSHOT_AT" then
        return peds[x + 1]
    elseif name == "VISE::_CREATE_RESULT" then
        local r = requests[arg]
        if not r then return 0 end
        return r.state, r.h
    end
    local ped = name == "VISE::_CREATE_PED_TRACKED"
    if not ped and name ~= "VISE::_CREATE_OBJECT_TRACKED" then error("Unknown request " .. name) end
    next_id += 1
    send({ cmd = if ped then "ped" else "object", id = next_id, model = arg,
        x = x, y = y, z = z, heading = if ped then heading else 0 })
    requests[next_id] = { state = 1 }
    return next_id
end

return K
