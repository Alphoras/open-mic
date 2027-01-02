-- Loaded only on ViceLuau. Keep the stage's request/poll/release protocol:
-- Kerosene creates models on its worker fiber, never inside the event handler.
local K = { chinese = true }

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
    ["PED::_CLEAR_PLAYER_FACIAL_MOOD"] = "0xCFD4D778F92C407C",
    ["PED::_IS_PED_USING_HAND_ITEM"] = "0x2F6EB4591092CCC0",
    ["PED::_SET_PLAYER_FACIAL_MOOD"] = "0x59791CA11BEAE9E6",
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
local notesBlocked, sentNotes = false, false

local function hideNotes()
    if sentNotes then
        pcall(vise.events.emit, "festival:cmd", { cmd = "hideNotes" })
        sentNotes = false
    end
end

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
    elseif msg.cmd == "notesOff" or msg.cmd == "notesOn" then
        notesBlocked = msg.cmd == "notesOff"
        if notesBlocked then hideNotes() end
    elseif msg.cmd == "markers" then
        show_stages = true
    elseif msg.cmd == "hide" then
        show_stages = false
    elseif msg.cmd == "alive" then
        last_reply = clock()
        K.chinese = msg.lang ~= "en"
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

if vise.ui.canvas_create and vise.ui.canvas_update and vise.ui.canvas_draw and buffer then
    K.highway = require("festival_highway")
end

-- Send a little more than the visible chart so notes can enter the road
-- during a slow frame. The native side reports readiness through the usual poll.
function K.scroll(engine, g, track, phraseOf, colours, now, beat, ahead, offset, wait)
    local state = engine.state
    if notesBlocked or not state or not state.playing or state.held or state.smooth == nil
        or clock() - engine.at > 0.55 then
        hideNotes()
        return false
    end
    local parts = { string.format("%.6f %.6f %.6f %.6f %.6f", track.first_beat, beat, ahead, offset, wait) }
    for lane = 1, 4 do
        local c = colours[lane]
        parts[lane + 1] = string.format("%.3f %.3f %.3f %.6f %d", c[1], c[2], c[3], g.burst[lane], if g.holding[lane] then 1 else 0)
    end
    local count = 0
    for i = g.first, #track.notes do
        local n = track.notes[i]
        if n[1] > now + ahead + 0.70 then break end
        local what, held = g.done[i], g.holding[n[2]]
        local phrase = g.phrases[phraseOf[i] or 0]
        local flags = if what == "hit" then 1 elseif what == "miss" then 2 else 0
        if g.dropped[i] then flags += 4 end
        if held and held.note == i then flags += 8 end
        if phrase and not phrase.lost and what ~= "miss" then flags += 16 end
        count += 1
        if count > 512 then
            hideNotes()
            return false
        end
        parts[6 + count] = string.format("%.6f %.6f %d %d %d", n[1], n[3], n[2], i, flags)
    end
    parts[6] = tostring(count)
    local ok = pcall(vise.events.emit, "festival:cmd", { cmd = "highway", data = table.concat(parts, " "), active = state.smooth })
    if not ok then
        hideNotes()
        return false
    end
    sentNotes = true
    return state.smooth
end

-- Count HUD updates, not the game's presented or generated frames.
local sample = nil
function K.resetHudStats()
    hideNotes()
    sample = nil
end

function K.hudStats(now, drawMs, state, say)
    if not sample then
        sample = { start = now, last = now, count = 0, longest = 0, slow = 0, draw = 0, noteGap = 0 }
        return
    end
    local gap = (now - sample.last) * 1000
    sample.last = now
    sample.longest = math.max(sample.longest, gap)
    if gap > 50 then sample.slow += 1 end
    sample.noteGap = math.max(sample.noteGap, state and state.noteGap or 0)
    sample.draw += drawMs
    sample.count += 1
    local elapsed = now - sample.start
    if elapsed >= 5 then
        say(string.format("HUD %.1f Hz, gap avg %.1f max %.1f ms, >50ms %d, draw prep %.2f ms, audio underruns %s, notes %s",
            sample.count / elapsed, elapsed * 1000 / sample.count, sample.longest, sample.slow,
            sample.draw / sample.count, tostring(state and state.underruns),
            if sentNotes and state and state.smooth then string.format("%d Hz max %d ms", state.noteHz or 0, sample.noteGap) else "script"))
        sample = nil
    end
end

return K
