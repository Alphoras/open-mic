-- Open Mic (files and storage are still called festival): play a song with Jason and Lucia on stage, a band behind them
-- and a crowd in front. At one of your stages the game's own prompt opens the songs.
--
--   Delete or D-pad down, held during a song: the menu with resume, start over, settings, leave
--   The number row has tools for making this mod, as long as lib/festival_debug.luau is there.
--
-- Lanes: see LAYOUTS and KEY_SETS below; "Settings" on the song page changes them.
--
-- Natives run only in the tick handlers. The HUD callback only reads what they left behind.

-- The radio's songs are played straight out of the game's own audio.rpf ("radio:<id>", see plugin/src/radio_songs.h); the
-- list and the charts come with the mod.
local has_songs, SONGS = pcall(require, "festival_songs")
if not has_songs or type(SONGS) ~= "table" or #SONGS == 0 then
    SONGS = {}
end
local STAGE = require("festival_stage")

local KEY_CODE = { SPACE = 0x20, LEFT = 0x25, UP = 0x26, RIGHT = 0x27, DOWN = 0x28, SEMICOLON = 0xBA, COMMA = 0xBC, PERIOD = 0xBE }
local FACES = "CROSS|CIRCLE|SQUARE|TRIANGLE"
-- Every lane needs a finger of its own: left and right of one D-pad cannot be pressed together. The first is the way
-- Fortnite Festival players recommend: four fingers on the four shoulder buttons, a thumb for the overdrive.
local LAYOUTS = {
    { name = "Shoulder buttons", pads = { "L2", "L1", "R1", "R2", FACES }, labels = { "L2", "L1", "R1", "R2", "X" } },
    { name = "D-pad, L1, R1, face buttons", pads = { "DPAD_LEFT|DPAD_UP|DPAD_RIGHT", "L1", "R1", "CIRCLE|CROSS|SQUARE|TRIANGLE", "L2|R2" },
        labels = { "D-PAD", "L1", "R1", "O", "L2 or R2" } },
    { name = "D-pad left and right, Square, Circle", pads = { "DPAD_LEFT", "DPAD_RIGHT", "SQUARE", "CIRCLE", "L1|R1|L2|R2" },
        labels = { "LEFT", "RIGHT", "SQ", "O", "L1 or R1" } },
    -- Guitars that Windows shows as an Xbox controller: green is A, red B, yellow Y, blue X, orange LB; the strum bar is the D-pad
    { name = "Guitar", say = "Guitar (experimental)", guitar = true, pads = { "CROSS", "CIRCLE", "TRIANGLE", "SQUARE", "L1" }, labels = { "GREEN", "RED", "YELLOW", "BLUE", "ORANGE" } },
} :: { any }
-- D F J K is what most rhythm games use
local KEY_SETS = {
    { name = "D F J K", keys = { "D", "F", "J", "K", "SPACE" } },
    { name = "Hands apart", keys = { "D", "F", "K", "SEMICOLON", "SPACE" } },
    { name = "Wide apart", keys = { "A", "S", "K", "SEMICOLON", "SPACE" } },
    { name = "Number row", keys = { "1", "2", "5", "6", "SPACE" } },
}
local XBOX = { L1 = "LB", R1 = "RB", L2 = "LT", R2 = "RT", O = "B", X = "A", SQ = "X", TRI = "Y", ["L2 or R2"] = "LT or RT", ["L1 or R1"] = "LB or RB" }
local KEY_SAY = { SEMICOLON = ";", COMMA = ",", PERIOD = "." }
do -- the ones you chose yourself come last
    local SAY = { CROSS = "X", CIRCLE = "O", SQUARE = "SQ", TRIANGLE = "TRI", DPAD_LEFT = "LEFT", DPAD_RIGHT = "RIGHT", DPAD_UP = "UP" }
    local function five(key: string): { string }?
        local list = string.split(tostring(vise.storage.get(key) or ""), ",")
        return if #list == 5 then list else nil
    end
    local pads, keys = five("own_pads"), five("own_keys")
    if pads then
        local said = {}
        for i, n in ipairs(pads) do
            said[i] = SAY[n] or n
        end
        table.insert(LAYOUTS, { name = "Custom", pads = pads, labels = said, own = true } :: any)
    end
    if keys then
        table.insert(KEY_SETS, { name = "Custom", keys = keys, own = true } :: any)
    end
end
-- Kept by name: a number would mean another layout as soon as one is added. 1.0.0 kept a number, and there the fourth was your own.
local layout = tonumber(vise.storage.get("buttons")) or 1
if layout > 3 then
    layout = if LAYOUTS[#LAYOUTS].own then #LAYOUTS else 1
end
layout = math.max(1, layout)
for i, l in ipairs(LAYOUTS) do
    layout = if l.name == vise.storage.get("buttons_name") then i else layout
end
local key_set = math.clamp(tonumber(vise.storage.get("key_set")) or 1, 1, #KEY_SETS)
local LANE_RGB = { { 0.20, 0.85, 1.00 }, { 1.00, 0.35, 0.75 }, { 1.00, 0.80, 0.20 }, { 0.45, 1.00, 0.45 } }
local MULT_RGB = { { 0.75, 0.75, 0.85 }, { 0.30, 0.85, 1.00 }, { 1.00, 0.45, 0.85 }, { 1.00, 0.75, 0.20 } }
local OVER_RGB = { 1.0, 0.92, 0.55 }
-- `ahead`: seconds from the far end of the highway to the strike line
local LEVELS = {
    { id = "easy", name = "Easy", ahead = 1.9 },
    { id = "medium", name = "Medium", ahead = 1.6 },
    { id = "hard", name = "Hard", ahead = 1.35 },
    { id = "expert", name = "Expert", ahead = 1.15 },
    { id = "watch", name = "Watch", ahead = 1.35 }, -- the band plays by itself: a show, without notes or score
}
-- The song in use: its chart is copied into TRACK, which everything here reads
local TRACK: any = {}
local SONG, SONG_ID, BEAT, LEVEL = "", "", 0.5, LEVELS[2]
local LOOKAHEAD = 1.6
-- Glowing notes: two bars in every eight. Hit all of one such phrase and it charges the overdrive.
local PHRASE_OF: { [number]: number } = {} -- note index -> phrase
local PHRASES: { [number]: number } = {} -- phrase -> how many notes
local function use_song(id: any, level: any)
    local s = SONGS[1] or { id = "", title = "", wav = "", chart = function() return { bpm = 120, first_beat = 1, length = 0, lanes = 4, notes = {} } end }
    if id == "test_track" then -- its beat is known exactly: only for measuring the timing, never in the list
        s = { id = id, title = "Test Track", wav = "festival/songs/test_track/song.wav", chart = function() return require("festival_test_track") end }
    end
    for _, one in ipairs(SONGS) do
        if one.id == id then
            s = one
        end
    end
    for _, l in ipairs(LEVELS) do
        if l.id == level then
            LEVEL = l
        end
    end
    TRACK = table.clone(s.chart()) -- read from its file only now: all of them at once would hold the game up
    TRACK.where = if s.id == "test_track" then "" else (s.station or "Radio") .. ": "
    TRACK.title = (s.title or TRACK.title) .. (if s.by then " - " .. s.by else "")
    if TRACK.levels then -- the test track has a single chart
        TRACK.notes = {}
        for t, lane, held in string.gmatch(TRACK.levels[if LEVEL.id == "watch" then "hard" else LEVEL.id], "{ ([%d%.]+), (%d), ([%d%.]+) }") do
            table.insert(TRACK.notes, { tonumber(t), tonumber(lane), tonumber(held) })
        end
    end
    SONG, SONG_ID, BEAT, LOOKAHEAD = s.wav, s.id, 60.0 / TRACK.bpm, LEVEL.ahead
    PHRASE_OF, PHRASES = {}, {}
    for i, n in ipairs(TRACK.notes) do
        local bar = math.floor((n[1] - TRACK.first_beat) / (4 * BEAT) + 0.01)
        if bar % 8 == 4 or bar % 8 == 5 then
            local p = bar // 8 + 1
            PHRASE_OF[i], PHRASES[p] = p, (PHRASES[p] or 0) + 1
        end
    end
end
use_song(vise.storage.get("song"), vise.storage.get("level"))
local VOLUME, VOLUME_MISSED = 0.62, 0.48 -- of what you set in the settings (real.music, 5 is normal)

-- PLAYER::_GET_PLAYER_CHARACTER_HASH answers (VISE's protagonist_switcher example)
local JASON, LUCIA = 0x072B3FF4, 0xD058819F
local IDLE_FLAGS = { 739, 903 } -- the idle stances VI Emotes turns off while posing

local clock = vise.time.clock
local tr = require("festival_locale")
local kero = if vise.version and vise.version().engine == "luau (ViceHook)" then require("festival_kerosene") else nil

local ui = {
    mode = "off", -- off | menu | loading | timing | song | results
    title = "",
    caption = "",
    lines = {} :: { string },
    note_until = 0.0,
    curtain = false, -- a black picture while things are put up and taken away
    curtain_at = -9.0,
    travel = nil :: string?, -- on the way to this stage
    pad = false, -- the last press came from a controller
}
local engine = { seen = false, state = nil :: any, at = 0.0, events = {} :: { any } }
local function label(lane: number): string -- what a lane is called on what you play with
    if not ui.pad then
        local k = KEY_SETS[key_set].keys[lane]
        return KEY_SAY[k] or k
    end
    local name = LAYOUTS[layout].labels[lane]
    return if engine.state and engine.state.pad == "xinput" then XBOX[name] or name else name
end
local real = { kept = {} :: { any }, near = nil :: any, at = 1, go = false, since = 0.0, left = 0 }
real.strum = vise.storage.get("strumming") ~= false -- on a guitar: the strum bar plays the frets, or they play by themselves
real.FRET_RGB = { { 0.25, 0.95, 0.35 }, { 1.00, 0.28, 0.28 }, { 1.00, 0.86, 0.20 }, { 0.28, 0.58, 1.00 } }
function real.lane_rgb(pad: boolean): { { number } } -- the frets' own colours on a guitar
    return if pad and LAYOUTS[layout].guitar then real.FRET_RGB else LANE_RGB
end
function real.break_button(): string -- strumming is D-pad down, so a guitar has its menu on Back
    return if LAYOUTS[layout].guitar then "SHARE" else "DPAD_DOWN"
end
local stop_asked = false
local wanted: string? = nil

local function say(text: string)
    vise.log(string.sub("[Festival] " .. text, 1, 250))
end
local function show(text: string)
    say(text)
    table.insert(ui.lines, text)
    while #ui.lines > 12 do
        table.remove(ui.lines, 1)
    end
end

local function curtain(down: boolean)
    if ui.curtain ~= down then
        ui.curtain, ui.curtain_at = down, clock()
    end
end

local function call(name: string, sig: string, ...: any): (boolean, any, any, any)
    if kero then
        if string.sub(name, 1, 6) == "VISE::" then
            return pcall(kero.native, name, ...)
        end
        name = kero.aliases[name] or name
    end
    local ok, a, b, c = pcall(vise.native.call, name, sig, ...)
    return ok, a, b, c
end
local function yes(name: string, h: string): boolean
    local ok, r = call(name, "h->b", h)
    return ok and r == true
end

-- ---------------------------------------------------------------------------
-- festival.asi
-- ---------------------------------------------------------------------------

real.debug = pcall(require, "festival_debug")
real.music = math.clamp(tonumber(vise.storage.get("music")) or 5, 0, 10)
local function send(msg: { [string]: any })
    if msg.cmd == "volume" then
        real.volume = msg.v
        msg.v *= real.music / 8
    end
    if kero and (msg.cmd == "play" or msg.cmd == "load" or msg.cmd == "moves" or msg.cmd == "hello") then
        engine.since = clock()
        if msg.cmd == "play" then
            engine.state.playing, engine.state.held = false, false
            engine.state.smooth = nil
        elseif msg.cmd == "load" then
            engine.state.load = "loading"
        elseif msg.cmd == "moves" then
            engine.state.moves = "making"
        end
    end
    pcall(vise.events.emit, "festival:cmd", msg)
end

vise.events.on("festival:state", function(msg: any)
    if type(msg) ~= "table" then
        return
    end
    -- ViceLuau queues replies. On Windows its clock and the plugin both use QPC.
    if kero and engine.since and msg.sampled and msg.sampled < engine.since then return end
    engine.at = if kero then msg.sampled or clock() else clock()
    engine.state = msg
    engine.seen = true
    for _, e in ipairs(msg.events or {}) do
        table.insert(engine.events, e)
    end
end)

-- The song position now, or at another moment of clock(). Fine on the HUD thread: the clock runs on between polls.
local function song_now(at: number?): number?
    local s = engine.state
    if not s or not s.playing then
        return nil
    end
    return s.pos + ((at or clock()) - engine.at)
end

function real.bind()
    for i = 1, 5 do -- the fifth is the overdrive
        local k = KEY_SETS[key_set].keys[i]
        send({ cmd = "bind", lane = i, vk = KEY_CODE[k] or string.byte(k), pad = LAYOUTS[layout].pads[i] })
    end
    local guitar = LAYOUTS[layout].guitar == true
    for i, button in ipairs({ "DPAD_UP", "DPAD_DOWN", "TILT" }) do -- 6 and 7 are the strum bar, 8 starts the overdrive too
        send({ cmd = "bind", lane = 5 + i, vk = 0, pad = if guitar and (i == 3 or real.strum) then button else "" })
    end
end
-- The crowd's own sound, from festival.asi: `level` is how excited they are, 0 to 1
-- 5 is the balance with the song at 5. (Before 2027 the same loudness was called 2, and kept as "crowd".)
real.loud, real.crowd_is = math.clamp(tonumber(vise.storage.get("crowd_volume")) or math.floor((tonumber(vise.storage.get("crowd")) or 2) * 2.5 + 0.5), 0, 10), 0
function real.crowd(level: number)
    if math.abs(level - real.crowd_is) > 0.01 or level == 0 then
        real.crowd_is = level
        send({ cmd = "crowd", v = level * real.loud / 25 })
    end
end
function real.cheer(which: number, v: number)
    real.cheered = clock()
    send({ cmd = "cheer", n = which, v = v * real.loud / 30 })
end
-- How fast the notes come: 1 to 10, 5 is what the difficulty is made for
real.speed = math.clamp(tonumber(vise.storage.get("speed")) or 5, 1, 10)
function real.set_speed()
    LOOKAHEAD = LEVEL.ahead * 1.11 ^ (5 - real.speed)
end
-- The songs in the game's audio file: festival.asi looks for them on its own, this only asks how it stands
real.radio = { state = "looking", why = "", gone = {} :: { [string]: boolean }, found = 1, all = 0, done = 0, n = 0, at = -9 }
vise.events.on("festival:radio", function(msg: any)
    if type(msg) ~= "table" then
        return
    end
    local R = real.radio
    local was = R.state
    if msg.state == "looking" and was == "missing" then -- another look: as before until it is over
        return
    end
    R.state, R.why, R.found, R.all, R.done = msg.state, msg.why, msg.found, msg.all, msg.done
    if R.state ~= was then
        R.gone = {}
        for _, part in ipairs(msg.gone or {}) do
            for id in string.gmatch(part, "%S+") do
                R.gone[id] = true
            end
        end
        R.n += 1 -- the song page makes its list again
        say(string.format("radio songs: %s, %d of %d%s", R.state, R.found, R.all, if R.why ~= "" then " (" .. R.why .. ")" else ""))
    end
end)
function real.ask_radio(again: boolean?)
    real.radio.at = clock()
    send({ cmd = "radio", again = again or false })
end
function real.usable(i: number): boolean -- may this song be in the list now?
    local s, R = SONGS[i], real.radio
    if string.sub(s.wav, 1, 6) ~= "radio:" then
        return true
    end
    return R.state == "looking" or R.state ~= "missing" and not R.gone[s.id]
end
function real.radio_note(): string? -- what the song page says about them
    local R = real.radio
    if #SONGS == 0 then
        return tr("No radio songs: ") .. tr("a file of Open Mic is missing. Install it again.")
    elseif R.all == 0 and R.why ~= "list" then
        return nil
    elseif R.state == "looking" and clock() - real.asked > 4 then
        return tr("Looking for the radio songs in your game's files.")
    elseif R.state == "searching" then
        return string.format(tr("Your game has another version. Looking for its radio songs: %d%%. This happens only once, and you can keep playing."), math.floor(R.done * 100))
    elseif R.state == "missing" then
        return tr("No radio songs: ") .. (if R.why == "file" then tr("the game's audio file (audio.rpf) was not found.")
            elseif R.why == "read" then tr("the game's audio file (audio.rpf) could not be opened.")
            elseif R.why == "version" then tr("your version of the game does not have them where Open Mic looks.")
            elseif R.why == "list" then tr("a file of Open Mic is missing. Install it again.")
            else tr("something went wrong. The details are in ") .. (if kero then "ViceHook.log." else "vise.log."))
    elseif R.state == "ready" and R.found < R.all then
        return string.format(tr("%d of %d radio songs are not in your version of the game."), R.all - R.found, R.all)
    end
    return nil
end
-- What the loading screen says is being done
real.step = { 0, "" }
real.song_at = -9
function real.now(progress: number, what: string)
    real.step = { progress, what }
end
function real.hello(): boolean
    engine.seen = false
    send({ cmd = "hello" })
    if kero then
        local deadline = clock() + 2
        while not engine.seen and clock() < deadline do
            vise.wait(0)
        end
    end
    return engine.seen
end
local function start_engine(): boolean
    if not real.hello() then
        show(tr("festival.asi did not answer. Install Open Mic again."))
        return false
    end
    real.bind()
    for _ = 1, 300 do -- the menu may have asked for one just now
        if engine.state.load ~= "loading" then
            break
        end
        vise.wait(50)
        send({ cmd = "poll" })
    end
    if engine.state.path ~= SONG or engine.state.load ~= "ready" then
        send({ cmd = "load", path = SONG })
        for _ = 1, 300 do
            vise.wait(50)
            send({ cmd = "poll" })
            if engine.state.load ~= "loading" then
                break
            end
        end
    end
    if engine.state.load ~= "ready" or engine.state.path ~= SONG then
        show(tr("This song could not be loaded: ") .. tostring(engine.state.error))
        return false
    end
    if not engine.state.device then
        show(tr("No sound device was found."))
        return false
    end
    return true
end

-- ---------------------------------------------------------------------------
-- Keeping your presses out of the game
-- ---------------------------------------------------------------------------
-- SET_PLAYER_CONTROL alone does not do it (seen in game 2026-12-31). As the menus here do, every action is
-- switched off by name, again on every frame. Pause and the menu actions are left alone on purpose.

local ACTIONS = [[
LOOK_LR LOOK_UD LOOK_UP_ONLY LOOK_DOWN_ONLY LOOK_LEFT_ONLY LOOK_RIGHT_ONLY LOOK_BEHIND NEXT_CAMERA
MOVE_LR MOVE_UD MOVE_UP_ONLY MOVE_DOWN_ONLY MOVE_LEFT_ONLY MOVE_RIGHT_ONLY SPRINT JUMP DUCK DIVE COVER ENTER
ATTACK ATTACK2 AIM RELOAD MELEE_ATTACK MELEE_ATTACK_LIGHT MELEE_ATTACK_HEAVY MELEE_BLOCK MELEE_GRAPPLE
MELEE_GRAPPLE_ATTACK MELEE_MODIFIER DETONATE THROW_GRENADE AIM_IN_AIR SNIPER_ZOOM SPECIAL_ABILITY
SPECIAL_ABILITY_PRIMARY SPECIAL_ABILITY_SECONDARY SPECIAL_ABILITY_ACTION
OPEN_WHEEL_MENU TOGGLE_HOLSTER SELECT_WEAPON SELECT_NEXT_WEAPON SELECT_PREV_WEAPON NEXT_WEAPON PREV_WEAPON
QUICK_SELECT_WEAPON QUICK_EQUIP_ITEM WEAPON_WHEEL_NEXT WEAPON_WHEEL_PREV WEAPON_WHEEL_UD WEAPON_WHEEL_LR
WEAPON_SPECIAL WEAPON_SPECIAL_TWO WHEEL_NEXT WHEEL_PREV OPEN_SATCHEL_MENU OPEN_JOURNAL
CONTEXT CONTEXT_A CONTEXT_B CONTEXT_X CONTEXT_Y CONTEXT_LT CONTEXT_RT CONTEXT_ACTION CONTEXT_SECONDARY PICKUP LOOT
LOOT2 LOOT3 INTERACT_LOCKON INTERACT_LOCKON_POS INTERACT_LOCKON_NEG INTERACT_POS INTERACT_NEG INTERACT_OPTION1
INTERACT_OPTION2 SURRENDER TALK ARREST HOGTIE WHISTLE EMOTE_ACTION EMOTE_GREET EMOTE_TAUNT EMOTE_DANCE EMOTE_COMM
PHONE PHONE_UP PHONE_DOWN PHONE_LEFT PHONE_RIGHT CELLPHONE_UP CELLPHONE_DOWN CELLPHONE_LEFT CELLPHONE_RIGHT
CELLPHONE_SELECT CELLPHONE_CANCEL CELLPHONE_OPTION HUD_SPECIAL REVEAL_HUD SELECT_RADAR_MODE CHARACTER_WHEEL
MULTIPLAYER_INFO PLAYER_MENU MAP EXPAND_RADAR
VEH_EXIT VEH_HORN VEH_HANDBRAKE VEH_ACCELERATE VEH_BRAKE VEH_MOVE_LR VEH_MOVE_UD VEH_ATTACK VEH_AIM VEH_HEADLIGHT
]]
-- Actions the other mods here switch off by number, whose names are not all known
local ACTION_NUMBERS = {
    0x4CF871D0, 0x0F39B3D4, 0x972F8D1E, 0xE8342FF2, 0x580C4473, 0xF1301666, 0xAC4BD4F1, 0xD9D0E1C0, 0x8FFC75D6,
    0xCEFD9220, 0x07CE1E61, 0xF84FA74F, 0xB2F377E8, 0xE30CD707, 0xDE794E3E, 0xDB096B85, 0x06052D11, 0x7DCA9C75,
    0xB73BCA77, 0xF19BE385, 0x9469BE68, 0xCEE12B50, 0xD0842EDF, 0xF78D7337, 0x7F8D09B8, 0x9959A6F0, 0xF8982F00,
    0xF63A17F9, 0x26A18F47, 0x09A92B8B, 0xF6BB7378, 0x424BD2D2, 0xFEFAB9B4, 0x63A0D258, 0x65D24C98, 0x22E0F7E7,
    0x9785CE13, 0x889A626F, 0x4D8FB4C1, 0xFDA83190, 0xB238FE0B, 0x080B8809, 0x6070D032, 0xCE303F91, 0xFD0F0C2C,
    0xCC1075A7, 0xC70843F0, 0x8601EC91, 0xDD1F39CD, 0xD14898A0, 0x2A6D2983, 0x197ACAA2, 0x4CC0E2FE,
    -- the sticks
    0x1F8EEF84, 0xFB56DD5B, 0x5418D8AB, 0x091178D0, 0xA6B769E9, 0x3D23549A, 0xA987235F, 0x27A5EBC0, 0xEB4130DF, 0xD2047988,
    -- Read in the game on 2027-01-01: R2 still began a fight with the bass player (their hair and clothes jumped every 5 s).
    -- The close-combat actions next to MELEE_ATTACK in the game's own table, then what L1, L2 and R1 still reached
    0xD5D78128, 0x80C76958, 0xC64F875D, 0xB5EEEFB7, 0xEF3A81B7, 0x2277FAE9, 0xDC348A49, 0x931F4D4D, 0x8440EEED, 0xADEAF48C, 0x4D437B2C,
    0x098C0832, 0x16B3B441, 0x293BF09C, 0x69E6224A, 0xC2159568, 0x37D1E1CC, 0xA09D7E9B,
    0x970EED9E, 0x36423803, 0x2BECBDEC, 0x31219490, 0xB3F388BC, 0x0EA7F792, 0x84B63514, 0x7E29E406,
}
local function joaat(s: string): number
    local h = 0
    for i = 1, #s do
        h = bit32.band(h + string.byte(string.lower(string.sub(s, i, i))), 0xFFFFFFFF)
        h = bit32.band(h + bit32.lshift(h, 10), 0xFFFFFFFF)
        h = bit32.bxor(h, bit32.rshift(h, 6))
    end
    h = bit32.band(h + bit32.lshift(h, 3), 0xFFFFFFFF)
    h = bit32.bxor(h, bit32.rshift(h, 11))
    return bit32.band(h + bit32.lshift(h, 15), 0xFFFFFFFF)
end
local blocked: { number } = {}
do
    local have = {}
    local function add(h: number)
        if not have[h] then
            have[h] = true
            table.insert(blocked, h)
        end
    end
    for _, h in ipairs(ACTION_NUMBERS) do
        add(h)
    end
    for name in string.gmatch(ACTIONS, "%S+") do
        add(joaat("INPUT_" .. name))
    end
end

local control_taken = false
local function block_actions()
    for _, h in ipairs(blocked) do
        call("PAD::DISABLE_CONTROL_ACTION", "i32,u32,b->", 0, h, true)
    end
end
local function take_control(on: boolean)
    if control_taken == on then
        return
    end
    control_taken = on
    call("PLAYER::SET_PLAYER_CONTROL", "i32,b,i32->", 0, not on, 0)
    if on then
        block_actions()
    end
end

-- ---------------------------------------------------------------------------
-- The band and the crowd
-- ---------------------------------------------------------------------------

local pose = { ready = false, version = "?", trouble = {} :: { string } }
-- One of our movements, asked for before every show on behalf of nobody: the plugin reads the file first and then finds nobody to move.
-- VI Emotes before 2.0 (plugin 1.0.59) cannot read our files, and the band would only stand there.
real.TRIAL = { clip = "fest-lucia-guitar-ready", ped = string.rep("0", 32) }
-- What someone does: "player", "partner", "drums", "keys", "clap" (a movement of ours) or "cheer" (the game's own).
-- `extra`: spawned by this script, so deleted afterwards. `body`: the first part of their movements' names.
type Actor = { h: string, weapon: number?, role: string, extra: boolean, body: string, flags: { [number]: boolean }, since: number, checked: boolean, playing: boolean?, sole: number?, feet_at: number?, tries: number? }
local actors: { Actor } = {}

-- Is the game paused? The menu can stand open while scripts run on, so several signs are asked. Each of them counts
-- only if it said "running" when the song began (or, for the game's timer, was seen moving).
local pausing = { plugin = false, flag_ok = false, still_ok = false, timer = 0, moved_at = 0.0, moves = 0 }
local function pause_signs(): (boolean, boolean)
    local okf, flag = call("MISC::_GET_PAUSE_STATE_FLAGS", "->i32")
    local okt, dt = call("MISC::GET_FRAME_TIME", "->f32")
    return okf and type(flag) == "number" and flag ~= 0, okt and type(dt) == "number" and dt <= 0.0001
end
local function watch_pause()
    local flag, still = pause_signs()
    pausing.plugin, pausing.flag_ok, pausing.still_ok, pausing.moves, pausing.moved_at = false, not flag, not still, 0, clock()
end
local function paused(): string?
    local ok, timer = call("MISC::GET_GAME_TIMER", "->i32")
    if ok and timer ~= pausing.timer then
        pausing.timer, pausing.moved_at = timer, clock()
        pausing.moves += 1
    end
    local flag, still = pause_signs()
    return if pausing.plugin then "VI Emotes' watcher" elseif flag and pausing.flag_ok then "the pause flag"
        elseif still and pausing.still_ok then "no frame time" elseif pausing.moves > 3 and clock() - pausing.moved_at > 0.2 then "the game's timer" else nil
end

vise.events.on("vi_emotes:pose_status", function(msg: any)
    if type(msg) ~= "table" then
        return
    end
    if msg.cmd == "paused" then
        pausing.plugin = msg.value == "1"
        return
    end
    if msg.cmd == "ready" then
        pose.ready = true
        pose.version = tostring(msg.version)
    elseif msg.ped == real.TRIAL.ped then
        real.unread = msg.cmd == "prepared" and msg.ok == "0" and (msg.reason or "") == "" -- with a reason the file was fine
    elseif (msg.cmd == "lost" or (msg.cmd == "prepared" and msg.ok == "0")) and #pose.trouble < 6 then
        table.insert(pose.trouble, msg.cmd .. " " .. tostring(msg.clip or "") .. " " .. tostring(msg.reason or ""))
    end
end)

local function hex(h: string): string
    return (string.gsub(h, ".", function(c)
        return string.format("%02x", string.byte(c))
    end))
end
local function pose_cmd(msg: { [string]: string })
    pcall(vise.events.emit, "vi_emotes:pose", msg)
end

-- Our own movements. During a song everybody has one clip as long as the song and in time with it: festival.asi puts them together from short
-- pieces when the song is chosen (plugin/src/moves.h, clips/make_moves.py). The others are ready made (clips/make_clips.py): "ready" stands
-- still with both hands on the instrument, to put it there; "groove" is for when there is nothing better.
local MOOD_OF = { groove = "groove", miss = "ready", win = "groove", lose = "ready", ready = "ready" } -- for the two at the back
real.clips = nil :: { name: string, from: number, who: { [string]: boolean } }? -- this song's own, and where in the song they begin
real.due = false -- they are made, and wait for that moment
local function part_of(a: Actor): string -- "jason-guitar", "male-clap"
    return string.sub(a.body, 6) .. (if a.role == "clap" then "-clap" else "")
end
local function clip_of(a: Actor, mood: string): string
    if mood == "song" and real.clips and real.clips.who[part_of(a)] then
        return "fest-now-" .. real.clips.name .. "-" .. part_of(a)
    elseif a.role == "clap" then
        return a.body .. "-clap"
    end
    mood = if mood == "song" then "groove" else mood
    return a.body .. "-" .. (if a.role == "player" or a.role == "partner" then mood else MOOD_OF[mood])
end
-- While VI Emotes fades from one movement into another, a body can jump back to the game's own pose for a picture or two. So nobody is
-- seen changing: everybody changes at once, behind the curtain or together with the camera (`real.hard`).
function real.move(a: Actor, mood: string)
    local song = mood == "groove" or mood == "song" or mood == "win"
    if mood ~= "song" and song and a.playing and real.at_it[a.h] and (a.role == "drums" or a.role == "keys") then
        return -- they play on
    end
    real.at_it[a.h] = song
    a.playing = true
    local blend = if real.hard then "0.05" else "0.30"
    if a.role == "player" then
        pose_cmd({ cmd = "play", clip = clip_of(a, mood), ped = hex(a.h), blend = blend })
    else
        -- "sync" gives everyone a place of their own. Without it they all take the player's, and only the last one moves.
        -- No "sync_clip": each keeps its own time.
        pose_cmd({ cmd = "play", clip = clip_of(a, mood), ped = hex(a.h), sync = "1", fixed_facing = "1", blend = blend })
    end
end
-- `new`: just those who do nothing yet
real.CLIPS_AFTER = 0.30 -- seconds from the first sound to the beginning of the clips: time for a tick to see it coming
real.faces = require("festival_faces").new(call, say)
real.at_it = {} :: { [string]: boolean } -- who is playing a song, by handle
local function play_all(mood: string, new: boolean?)
    for _, a in ipairs(actors) do
        if a.role ~= "cheer" and not (a.playing and (new or (a.role == "clap" and mood ~= "song"))) then
            real.move(a, mood)
        end
    end
end
function real.players(): { string } -- by handle, without the crowd
    local who = {}
    for _, a in ipairs(actors) do
        if a.role ~= "cheer" and a.role ~= "clap" then
            table.insert(who, a.h)
        end
    end
    return who
end
-- Has the clips for this song made, from `from` seconds into it on. They begin when the song gets there (`direct`).
function real.ask_moves(from: number)
    real.clips, real.due = nil, true -- without them the band plays "groove"
    local who, list, notes = {}, {}, {}
    for _, a in ipairs(actors) do
        if a.role ~= "cheer" and not who[part_of(a)] then
            who[part_of(a)] = true
            table.insert(list, part_of(a))
        end
    end
    local function note(t: any, held: any)
        local at, beats = math.round((tonumber(t) - TRACK.first_beat) / BEAT * 4), tonumber(held) / BEAT
        table.insert(notes, if beats > 0.05 then string.format("%d/%.1f", at, beats) else tostring(at))
    end
    if TRACK.levels then -- always the same strokes, however hard you play
        for t, held in string.gmatch(TRACK.levels.hard, "{ ([%d%.]+), %d, ([%d%.]+) }") do
            note(t, held)
        end
    else
        for _, n in ipairs(TRACK.notes) do
            note(n[1], n[3])
        end
    end
    local began, text = clock(), table.concat(notes, ",")
    send({ cmd = "moves", who = table.concat(list, ","), bpm = TRACK.bpm, first = TRACK.first_beat, from = from, to = math.max(TRACK.length, from) + 12,
        notes = string.sub(text, 1, 30000), seed = SONG_ID })
    repeat
        send({ cmd = "poll" })
        if engine.state.moves ~= "making" then
            break
        end
        vise.wait(0)
    until clock() > began + 6 or stop_asked
    if engine.state.moves ~= "ready" then
        say("the band plays without this song's own movements: " .. tostring(engine.state.moves_error or engine.state.moves))
        return
    end
    real.clips = { name = engine.state.moves_name, from = from, who = who }
    local files = {}
    for _, w in ipairs(list) do
        table.insert(files, "fest-now-" .. real.clips.name .. "-" .. w)
    end
    pose_cmd({ cmd = "preload", clips = table.concat(files, ",") })
    vise.wait(250)
    say(string.format("movements for %s are ready after %.2f s", table.concat(list, ", "), clock() - began))
end

local function exists(h: any): boolean
    return vise.native.handle_valid(h) and yes("ENTITY::DOES_ENTITY_EXIST", h)
end
local function coords(h: string): (number?, number, number)
    local ok, x, y, z = call("ENTITY::GET_ENTITY_COORDS", "h,b->v3", h, true)
    if ok and type(x) == "number" then
        return x, y, z
    end
    return nil, 0, 0
end
-- Why this one cannot dance (any more). The second half only matters before a song: posing may upset it.
local function trouble_of(h: string, before: boolean): string?
    if yes("ENTITY::IS_ENTITY_DEAD", h) then
        return "dead"
    end
    local ok, r = call("PED::IS_PED_IN_ANY_VEHICLE", "h,b,b,b->b", h, false, false, false)
    if ok and r == true then
        return "in a vehicle"
    end
    if yes("PED::IS_PED_RAGDOLL", h) then
        return "knocked down"
    end
    if before then
        for name, why in pairs({
            ["PED::IS_PED_SWIMMING"] = "swimming",
            ["PED::IS_PED_FALLING"] = "falling",
            ["PED::IS_PED_CLIMBING"] = "climbing",
        }) do
            if yes(name, h) then
                return why
            end
        end
    end
    return nil
end

-- Is somebody really there to look at? The game can keep a person in the world without showing them: your partner, while
-- you go alone. Only asked, never changed: who is shown and when is the game's own business.
function real.in_sight(h: string): boolean
    local okv, v = call("ENTITY::IS_ENTITY_VISIBLE", "h->b", h)
    local oka, a = call("ENTITY::GET_ENTITY_ALPHA", "h->i32", h)
    return not (okv and v == false) and not (oka and type(a) == "number" and a < 200)
end
-- One of the story's own people (Jason and Lucia among them): never copied, hidden or moved out of the way
function real.of_the_story(h: string): boolean
    local okp, p = call("PLAYER::_GET_PARTNER_PED", "->h")
    if okp and p == h then
        return true
    end
    local okc, pc = call("PERSCHAR::_GET_PERSCHAR_INDEX_FROM_PED_INDEX", "h->h", h)
    return okc and vise.native.handle_valid(pc)
end
-- Your partner plays when they are with you. They are not called, brought here or shown: otherwise a local takes the bass.
local function partner_beside(x: number, y: number, z: number): string?
    local ok, h = call("PLAYER::_GET_PARTNER_PED", "->h")
    local why = nil :: string?
    if not ok or not exists(h) then
        why = "not in the world"
    else
        local px, py, pz = coords(h)
        if not real.in_sight(h) then
            why = "out of sight"
        elseif not px or (px - x) ^ 2 + (py - y) ^ 2 > 25 ^ 2 or math.abs(pz - z) > 6 then
            why = "somewhere else"
        else
            why = trouble_of(h, true)
        end
    end
    if why then
        say("your partner is " .. why .. " and is left alone: you play without them")
        return nil
    end
    return h
end

-- These bits last one frame, so they are set every frame, as VI Emotes does.
local function set_actor(h: string, on: boolean)
    for _, n in ipairs({ "PED::SET_PED_CAN_ARM_IK", "PED::SET_PED_CAN_HEAD_IK", "PED::SET_PED_CAN_USE_AUTO_CONVERSATION_LOOKAT",
        "PED::SET_PED_CAN_PLAY_AMBIENT_ANIMS", "PED::SET_PED_CAN_PLAY_AMBIENT_BASE_ANIMS", "PED::SET_PED_CAN_PLAY_GESTURE_ANIMS" }) do
        call(n, "h,b->", h, not on)
    end
end
-- You and your partner do not chat while you play. `on` = false gives them their voices back.
local chatter = 0
local function hush(h: string, on: boolean)
    call("AUDIO::STOP_PED_SPEAKING", "h,b->", h, on)
    call("AUDIO::_SET_SPEECH_DISABLED_FOR_PED", "h,b->", h, on)
    call("AUDIO::SET_IS_SCRIPTED_SPEECH_DISABLED", "h,b->", h, on)
end
local function keep_quiet() -- a few times a second: whoever starts a line anyway is cut short
    for _, a in ipairs(actors) do
        if not a.extra and yes("AUDIO::IS_ANY_SPEECH_PLAYING", a.h) then
            chatter += 1
            call("AUDIO::STOP_CURRENT_PLAYING_SPEECH", "h,i32->", a.h, 0)
            call("AUDIO::STOP_CURRENT_PLAYING_AMBIENT_SPEECH", "h,i32->", a.h, 0)
            hush(a.h, true)
        end
    end
end
-- While you two play, the game must not offer "hold hands" and the like: your partner is left out of what you can do things with,
-- only for the show. What it was before is asked first and put back as soon as the partner is let go.
real.aside = nil :: any
function real.leave_aside(h: string?)
    if h and not real.aside then
        local was, held = {}, {}
        for _, what in ipairs({ "INTERACTION", "TARGETING" }) do
            local ok, v = call("PLAYER::_GET_IS_BLOCKED_ENTITY_FOR_PLAYER_" .. what, "i32,h->b", 0, h)
            if ok and v == false then
                was[what] = true
                call("PLAYER::_SET_BLOCK_ENTITY_FOR_PLAYER_" .. what, "i32,h,b->", 0, h, true)
                local ok2, now = call("PLAYER::_GET_IS_BLOCKED_ENTITY_FOR_PLAYER_" .. what, "i32,h->b", 0, h)
                table.insert(held, string.lower(what) .. (if ok2 and now == true then " off" else " not confirmed"))
            end
        end
        real.aside = { h = h, was = was }
        say("your partner on stage: " .. (if #held > 0 then table.concat(held, ", ") else "left as it is"))
    elseif not h and real.aside then
        local a = real.aside
        real.aside = nil
        if exists(a.h) then
            for what in pairs(a.was) do
                call("PLAYER::_SET_BLOCK_ENTITY_FOR_PLAYER_" .. what, "i32,h,b->", 0, a.h, false)
            end
        end
    end
end
local UNARMED = 0xA2719263
-- What you had in your hand before the show is put away for it, and given back afterwards
function real.holds(h: string): number?
    local ok, w = call("WEAPON::GET_SELECTED_PED_WEAPON", "h->u32", h)
    return if ok and type(w) == "number" and w ~= 0 and w ~= UNARMED then w else nil
end
function real.hold(h: string, weapon: number?)
    if weapon then
        local ok, has = call("WEAPON::IS_PED_CARRYING_WEAPON", "h,u32->b", h, weapon)
        if not ok or has ~= false then
            call("WEAPON::SET_CURRENT_PED_WEAPON", "h,u32,b,i32,b,b,i32->", h, weapon, true, 0, false, false, 0)
        end
    end
end
local function add_actor(h: string, role: string, extra: boolean, body: string)
    local a: Actor = { h = h, role = role, extra = extra, body = body, flags = {}, since = clock(), checked = false }
    table.insert(actors, a)
    if role ~= "player" then
        call("PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS", "h,b->", h, true)
        call("PED::SET_PED_KEEP_TASK", "h,b->", h, true)
    end
    a.weapon = if extra then nil else real.holds(h)
    call("TASK::CLEAR_PED_TASKS_IMMEDIATELY", "h,b,b->", h, false, false)
    if role == "cheer" then
        return
    end
    call("WEAPON::SET_CURRENT_PED_WEAPON", "h,u32,b,i32,b,b,i32->", h, UNARMED, true, 0, false, false, 0)
    call("TASK::TASK_STAND_STILL", "h,i32->", h, -1)
    for _, id in ipairs(IDLE_FLAGS) do
        local ok, v = call("PED::GET_PED_CONFIG_FLAG", "h,i32->b", h, id)
        a.flags[id] = ok and v == true
        call("PED::SET_PED_CONFIG_FLAG", "h,i32,b->", h, id, true)
    end
    set_actor(h, true)
    if not extra then
        hush(h, true)
    end
    if role == "partner" then
        real.leave_aside(h)
    end
end
local function put(h: string, x: number, y: number, z: number, heading: number)
    call("ENTITY::SET_ENTITY_COORDS_NO_OFFSET", "h,v3,b,b,b,f32->", h, x, y, z, false, false, false, 0.0)
    call("ENTITY::SET_ENTITY_HEADING", "h,f32->", h, heading)
end

local home: any = nil -- where you stood, to go back to afterwards

-- ---------------------------------------------------------------------------
-- The crowd and the two at the back of the band: people of our own, made to look like whoever is near.
-- They are deleted afterwards. Whoever already was where the stage goes is out of sight until it is gone again.
-- ---------------------------------------------------------------------------

-- to the band's right, towards the crowd; the barrier is at 4.15
local SPOTS = {
    { -0.6, 5.0 }, { 0.7, 5.1 }, { -1.9, 5.1 }, { 2.0, 5.0 }, { -3.2, 5.0 }, { 3.3, 5.2 },
    { 0.1, 6.0 }, { -1.3, 6.1 }, { 1.4, 6.0 }, { -2.7, 6.0 }, { 2.8, 6.2 },
    { -0.6, 7.0 }, { 0.9, 7.1 }, { -2.1, 7.1 }, { 2.3, 7.0 },
}
-- The game's own motion-captured cheering. One of them claps along in time instead (a movement of ours).
local CHEERS = { joaat("stand_cheer"), joaat("stand_cheer"), joaat("stand_cheer"), joaat("stand_cheer_drink") }
local stage: any -- made below, once `ground` and `exists` are there
local ground_to_middle = 1.0 -- from the ground to the point a person stands by
type Request = { id: number, spot: { number }, role: string, n: number, at: number, wanted: boolean }
local requests: { Request } = {}
local leaving: { { h: string, at: number } } = {} -- to delete once their pose is let go
local crowd_count = { asked = 0, came = 0, failed = 0 }
local cheering = { yes = 0, no = 0 }

local function delete_ped(h: string)
    if not exists(h) then
        return
    end
    call("ENTITY::SET_ENTITY_AS_MISSION_ENTITY", "h,b,b->", h, true, true)
    local cell = buffer.fromstring(h)
    call("PED::DELETE_PED", "buf->", cell)
    if exists(h) then
        call("ENTITY::DELETE_ENTITY", "buf->", buffer.fromstring(h))
    end
end

local function ground(x: number, y: number, z: number): number?
    local out, normal = buffer.create(16), buffer.create(16)
    local ok, hit = call("MISC::GET_GROUND_Z_AND_NORMAL_FOR_3D_COORD", "v3,buf,buf->b", x, y, z + 1.0, out, normal)
    return if ok and hit == true then buffer.readf32(out, 0) else nil
end

-- Everybody in the world near here, but for the two of you and our own people
local couple: { string } = {}
local function bystanders(): { { h: string, x: number, y: number, z: number } }
    local out = {}
    local ok, count = call("VISE::_POOL_SNAPSHOT", "i32->i32", 0)
    for i = 0, math.min(if ok and type(count) == "number" then count else 0, 200) - 1 do
        local okh, h = call("VISE::_POOL_SNAPSHOT_AT", "i32,i32->h", 0, i)
        if okh and exists(h) and not yes("PED::IS_PED_A_PLAYER", h) then
            local ours = table.find(couple, h) ~= nil
            for _, a in ipairs(actors) do
                ours = ours or a.h == h
            end
            for _, l in ipairs(leaving) do
                ours = ours or l.h == h
            end
            local x, y, z = coords(h)
            if x and not ours and real.in_sight(h) and not real.of_the_story(h) then
                table.insert(out, { h = h, x = x, y = y, z = z })
            end
        end
    end
    return out
end

function real.release(id: number, accepted: boolean)
    if kero then
        kero.release(id, accepted)
    else
        call("VISE::_CREATE_RELEASE", "u32->b", id)
    end
end

stage = STAGE.new({ call = call, release = real.release, exists = exists, say = say, ground = ground, clock = clock, bystanders = bystanders, coords = coords })

-- Whoever sits, lies or walks where the stage stands: not deleted, only unseen and out of the way until it is gone
local hidden: { string } = {}
local function clear_stage()
    for _, p in ipairs(bystanders()) do
        local r, f = stage.where(p.x, p.y)
        if math.abs(r) < 6.2 and f > -4.6 and f < 4.4 and math.abs(p.z - stage.spot.base) < 3.0 and not table.find(hidden, p.h) and #hidden < 40 then
            table.insert(hidden, p.h)
            call("ENTITY::SET_ENTITY_VISIBLE", "h,b->", p.h, false)
            call("ENTITY::SET_ENTITY_COLLISION", "h,b,b,b->", p.h, false, false, false)
            call("ENTITY::FREEZE_ENTITY_POSITION", "h,b->", p.h, true)
            hush(p.h, true)
        end
    end
end
local function bring_back()
    if #hidden > 0 then
        say(string.format("%d people who were where the stage stood are back", #hidden))
    end
    for _, h in ipairs(hidden) do
        if exists(h) then
            hush(h, false)
            call("ENTITY::FREEZE_ENTITY_POSITION", "h,b->", h, false)
            call("ENTITY::SET_ENTITY_COLLISION", "h,b,b,b->", h, true, true, false)
            call("ENTITY::SET_ENTITY_VISIBLE", "h,b->", h, true)
        end
    end
    hidden = {}
end

real.NIGHT = {}
for n in string.gmatch("x_aa_hiphop_nightlife_mixed x_aa_tourist_nightlife_mixed y_aa_hipsterarty_casual_mixed y_aa_localnightlife_casual_mixed y_aa_nightlife_casual_mixed y_aa_raver_nightlife_mixed y_aa_skatewear_casual_mixed y_aa_streetwear_casual_mixed y_aa_genpop_casual_mixed x_aa_genpop_casual_mixed", "%S+") do
    table.insert(real.NIGHT, "a_f_" .. n .. "_mid_00")
    table.insert(real.NIGHT, "a_m_" .. n .. "_mid_00")
end
-- What a model is known to lack: "naked", "swim" (swimwear), or nil for dressed. The names are in festival_undressed.luau.
function real.bare(model: any): (string?, string?)
    if not real.undressed then
        real.undressed = {}
        for kind, names in pairs(require("festival_undressed")) do
            for _, name in ipairs(names) do
                if name ~= "" then
                    real.undressed[tostring(vise.mm3_64(name))] = { kind, name }
                end
            end
        end
    end
    local b = real.undressed[tostring(model)]
    return b and b[1], b and b[2]
end
local function ask_people(me: string, cx: number, cy: number, z: number, furniture: { any }?)
    crowd_count = { asked = 0, came = 0, failed = 0 }
    local ok, count = call("VISE::_POOL_SNAPSHOT", "i32->i32", 0)
    local looks, seen, standing = {} :: { any }, {}, {} :: { { number } }
    local bare = {} :: { string }
    for i = 0, math.min(if ok and type(count) == "number" then count else 0, 160) - 1 do
        local okh, h = call("VISE::_POOL_SNAPSHOT_AT", "i32,i32->h", 0, i)
        if okh and exists(h) then
            local x, y, hz = coords(h)
            local d = if x then math.sqrt((x - cx) ^ 2 + (y - cy) ^ 2 + (hz - z) ^ 2) else 999
            if x and d < 12 and not table.find(hidden, h) then
                table.insert(standing, { x, y })
            end
            local ours = false
            for _, a in ipairs(actors) do
                ours = ours or a.h == h
            end
            if d < 80 and not ours and yes("PED::IS_PED_HUMAN", h) and not yes("PED::IS_PED_A_PLAYER", h) and not trouble_of(h, false) and real.in_sight(h) and not real.of_the_story(h) then
                local okm, model = call("ENTITY::GET_ENTITY_MODEL", "h->u64", h)
                if okm and model and not seen[tostring(model)] then
                    seen[tostring(model)] = true
                    local kind, name = real.bare(model)
                    if kind == "naked" then
                        table.insert(bare, name or "")
                    else
                        table.insert(looks, { model, d })
                    end
                end
            end
        end
    end
    table.sort(looks, function(a, b)
        return a[2] < b[2]
    end)
    -- Too few different people around: some of the game's own who go out at night
    local near = #looks
    local from = math.random(0, #real.NIGHT - 1)
    local fit = 0 -- for the band
    for _, l in ipairs(looks) do
        fit += if real.bare(l[1]) then 0 else 1
    end
    for i = 1, #real.NIGHT do
        if #looks >= 10 and fit >= 3 then
            break
        end
        local model = vise.mm3_64(real.NIGHT[(from + i) % #real.NIGHT + 1])
        local okm, valid = call("STREAMING::IS_MODEL_VALID", "u64->b", model)
        if okm and valid == true and not seen[tostring(model)] then
            seen[tostring(model)] = true
            table.insert(looks, { model, 999 })
            fit += 1
        end
    end
    if #looks == 0 then
        say("nobody to make a crowd of")
        return
    end
    local dressed = {} :: { any } -- who may be in the band
    for _, l in ipairs(looks) do
        if not real.bare(l[1]) then
            table.insert(dressed, l)
        end
    end
    -- The band itself: three in everyday street clothes. Somebody who passed by may wear a uniform, or gloves from the
    -- laboratory, and some who go out at night wear next to nothing.
    local band, names = {} :: { any }, {} :: { string }
    for i = 1, #real.NIGHT do
        local name = real.NIGHT[(from + i * 7) % #real.NIGHT + 1] -- 7: neighbours in the list look alike
        if #band < 3 and (string.find(name, "wear") or string.find(name, "genpop")) then
            local model = vise.mm3_64(name)
            local okm, valid = call("STREAMING::IS_MODEL_VALID", "u64->b", model)
            if okm and valid == true then
                table.insert(band, { model, 999 })
                table.insert(names, name)
            end
        end
    end
    say("the band: " .. table.concat(names, ", "))
    if #band == 0 then
        band = dressed
    end
    real.near_look = if #dressed > 0 then dressed[1][1] else nil
    for _, t in ipairs(furniture or {}) do -- nobody stands in a table or a chair
        if string.find(t[1], "_table_") and not string.find(t[1], "_menu_") then -- the long ones reach a metre from their middle
            table.insert(standing, { t[2], t[3], if string.find(t[1], "barrel") then 0.64 else 1.56 })
        elseif string.find(t[1], "_chair_") then
            table.insert(standing, { t[2], t[3] })
        end
    end
    local n, skipped = 0, 0
    local function ask(role: string, r: number, f: number)
        local x, y = stage.at(r, f)
        local g = stage.floor(r, f)
        local back = role == "drums" or role == "keys" or role == "partner" -- one of the band
        local function room(): boolean
            local ok = back or math.abs(g - stage.spot.base) < (if stage.spot.real then 0.35 else 1.2)
            for _, p in ipairs(standing) do
                ok = ok and (back or (p[1] - x) ^ 2 + (p[2] - y) ^ 2 > (p[3] or 0.3))
            end
            return ok
        end
        local free = room()
        if stage.spot.real and not back then -- tables, steps, water: a little to the side or further back
            for _, d in ipairs({ { 0.7, 0 }, { -0.7, 0 }, { 0, 0.8 }, { 1.3, 0 }, { -1.3, 0 }, { 0, 1.7 }, { 1.3, 0.9 }, { -1.3, 0.9 }, { 0.8, 2.6 }, { -0.8, 2.6 }, { 0, 3.4 }, { 0.5, 4.2 } }) do
                if not free then
                    x, y = stage.at(r + d[1], f + d[2])
                    g = stage.floor(r + d[1], f + d[2])
                    free = room()
                end
            end
            table.insert(standing, { x, y })
        end
        if not free then
            skipped += 1
            return
        end
        -- the band looks at the crowd, the crowd at the middle of the band, no two quite the same way
        local heading = if back then stage.heading() else math.atan2(-(cx - x), cy - y) + ((n * 7) % 5 - 2) * 0.05
        local from_ = if back then band else looks
        if #from_ == 0 then
            skipped += 1
            return
        end
        local model = from_[n % math.min(#from_, 12) + 1][1]
        local okc, id = call("VISE::_CREATE_PED_TRACKED", "u64,v3,f32->u32", model, x, y, g + ground_to_middle, heading)
        if okc and type(id) == "number" and id ~= 0 then
            crowd_count.asked += 1
            table.insert(requests, { id = id, spot = { x, y, g + ground_to_middle, heading }, role = role, n = n, at = clock(), wanted = true, model = model, band = back })
        else
            crowd_count.failed += 1
        end
        n += 1
        vise.wait(0) -- one a frame
    end
    ask("drums", STAGE.MARKS.drums[1], STAGE.MARKS.drums[2])
    if home and not home.partner then
        ask("partner", STAGE.MARKS.partner[1], STAGE.MARKS.partner[2])
    end
    if STAGE.MARKS.keys then
        ask("keys", STAGE.MARKS.keys[1], STAGE.MARKS.keys[2])
    end
    for i, spot in ipairs(SPOTS) do
        ask(if i == 9 then "clap" else "cheer", spot[1], spot[2])
    end
    if #bare > 0 then
        say("not copied, naked: " .. string.sub(table.concat(bare, ", "), 1, 600))
    end
    local who = {}
    for i = 1, math.min(#looks, 12) do -- to find out who it was if somebody looks out of place
        table.insert(who, tostring(looks[i][1]))
    end
    say("looks by model: " .. table.concat(who, ", "))
    say(string.format("people: %d asked for, %d places taken, %d looks: %d from around here, %d from the list", crowd_count.asked, skipped, #looks, near, #looks - near))
end

-- Every tick: those who arrive take their place, or go again if the song is already over.
local function poll_crowd()
    for i = #requests, 1, -1 do
        local q = requests[i]
        local ok, state, h = call("VISE::_CREATE_RESULT", "u32->i32,h", q.id)
        local late = clock() - q.at > 15
        if not ok or state == 3 or state == 0 or late then
            table.remove(requests, i)
            real.release(q.id, false)
            local again = 0
            if q.band and q.wanted and not late then -- the band is needed: once more
                local okc, id = call("VISE::_CREATE_PED_TRACKED", "u64,v3,f32->u32", real.near_look or q.model, q.spot[1], q.spot[2], q.spot[3], q.spot[4])
                again = if okc and type(id) == "number" then id else 0
            end
            if again ~= 0 then
                table.insert(requests, { id = again, spot = q.spot, role = q.role, n = q.n, at = q.at, wanted = true })
            else
                crowd_count.failed += 1
            end
        elseif state == 2 and exists(h) then
            table.remove(requests, i)
            real.release(q.id, true)
            if q.wanted then
                crowd_count.came += 1
                call("ENTITY::SET_ENTITY_AS_MISSION_ENTITY", "h,b,b->", h, true, true)
                local sex = if yes("PED::IS_PED_MALE", h) then "male" else "female"
                add_actor(h, q.role, true, if q.role == "partner" then (if sex == "male" then "fest-jason-bass" else "fest-lucia-bass")
                    else "fest-" .. sex .. (if q.role == "drums" or q.role == "keys" then "-" .. q.role else ""))
                put(h, q.spot[1], q.spot[2], q.spot[3], q.spot[4])
                call("ENTITY::SET_ENTITY_VISIBLE", "h,b->", h, true)
                call("ENTITY::SET_ENTITY_ALPHA", "h,i32,b->", h, 255, false)
                call("ENTITY::FREEZE_ENTITY_POSITION", "h,b->", h, true)
                if q.role == "cheer" then
                    call("TASK::TASK_START_SCENARIO_IN_PLACE_HASH", "h,u32,i32,b,u32,f32,b->", h, CHEERS[q.n % #CHEERS + 1], -1, true, 0, 0.0, false)
                end
            else
                delete_ped(h)
            end
        end
    end
    -- Whoever does not cheer after a while claps along from the next bar line
    for _, a in ipairs(actors) do
        if a.role == "cheer" and not a.checked and clock() - a.since > 5 then
            a.checked = true
            if yes("PED::IS_PED_USING_ANY_SCENARIO", a.h) then
                cheering.yes += 1
            elseif (a.tries or 0) < 2 then -- not begun: asked again
                a.checked, a.since, a.tries = false, clock() - 2, (a.tries or 0) + 1
                call("TASK::CLEAR_PED_TASKS_IMMEDIATELY", "h,b,b->", a.h, false, false)
                call("TASK::TASK_START_SCENARIO_IN_PLACE_HASH", "h,u32,i32,b,u32,f32,b->", a.h, CHEERS[1], -1, true, 0, 0.0, false)
            else
                cheering.no += 1
                call("TASK::CLEAR_PED_TASKS_IMMEDIATELY", "h,b,b->", a.h, false, false)
                a.role, a.feet_at = "clap", 0
                call("TASK::TASK_STAND_STILL", "h,i32->", a.h, -1)
                set_actor(a.h, true)
            end
        end
    end
    for _, a in ipairs(actors) do -- and gets their soles on the ground once they do, like everyone else at the start
        if a.feet_at and a.playing then
            if a.feet_at == 0 then
                a.feet_at = clock() + 0.9
            elseif clock() > a.feet_at then
                a.feet_at = nil
                local l, r = stage.bone_at(a.h, "SKEL_L_Foot"), stage.bone_at(a.h, "SKEL_R_Foot")
                local x, y, z = coords(a.h)
                if l and r and x then
                    local d = math.min(l[3], r[3]) - stage.floor(stage.where(x, y)) - 0.09
                    call("ENTITY::SET_ENTITY_COORDS_NO_OFFSET", "h,v3,b,b,b,f32->", a.h, x, y, z - math.clamp(d, -0.3, 0.3), false, false, false, 0.0)
                end
            end
        end
    end
    for i = #leaving, 1, -1 do
        if clock() >= leaving[i].at then
            delete_ped(leaving[i].h)
            table.remove(leaving, i)
        end
    end
end

local function release_actors(now: boolean?)
    real.leave_aside(nil)
    local list = actors
    actors = {}
    for _, q in ipairs(requests) do
        q.wanted = false
    end
    for _, a in ipairs(list) do
        if a.role ~= "cheer" then
            pose_cmd({ cmd = "stop", ped = hex(a.h) })
        end
        real.faces.clear(a.h)
        if a.extra then
            if now then
                delete_ped(a.h)
            else
                table.insert(leaving, { h = a.h, at = clock() + 0.5 })
            end
        elseif exists(a.h) then
            hush(a.h, false)
            call("ENTITY::FREEZE_ENTITY_POSITION", "h,b->", a.h, false)
            for id, v in pairs(a.flags) do
                call("PED::SET_PED_CONFIG_FLAG", "h,i32,b->", a.h, id, v)
            end
            set_actor(a.h, false)
            if a.role ~= "player" then
                call("PED::SET_PED_KEEP_TASK", "h,b->", a.h, false)
                call("PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS", "h,b->", a.h, false)
            end
            call("TASK::CLEAR_PED_TASKS", "h,b->", a.h, false)
            real.hold(a.h, a.weapon)
        end
    end
    if now then
        for _, l in ipairs(leaving) do
            delete_ped(l.h)
        end
        leaving = {}
    end
end

-- ---------------------------------------------------------------------------
-- The cameras. A camera of ours also keeps VI Emotes' wheel shut.
-- ---------------------------------------------------------------------------

local CAMERA = joaat("DEFAULT_SCRIPTED_CAMERA")
type Shot = { name: string, cam: number, x: number, y: number, z: number, dx: number, dy: number }
local shots: { Shot } = {}
local shot = { now = nil :: Shot?, n = 0, at = 0.0, cuts = 0 }

local function clear_view(me: string, x: number, y: number, z: number): boolean
    local ok, r = call("ENTITY::HAS_ENTITY_CLEAR_LOS_TO_COORD", "h,v3,b,b->b", me, x, y, z, false, false)
    return ok and r == true
end
-- A camera at a place, looking at another, drifting towards it by `drift` metres a second
local function add_shot(name: string, x: number, y: number, z: number, tx: number, ty: number, tz: number, drift: number): boolean
    local dx, dy = tx - x, ty - y
    local d = math.max(0.1, math.sqrt(dx * dx + dy * dy))
    local ok, cam = call("CAMERA::CREATE_CAMERA_WITH_PARAMS", "u32,v3,v3,f32,b,i32->i32",
        CAMERA, x, y, z, math.atan2(tz - z, d), 0.0, math.atan2(-dx, dy), 45.0, #shots == 0, 2) -- yaw 0 looks along +y
    if not ok or type(cam) ~= "number" or cam == 0 then
        return false
    end
    table.insert(shots, { name = name, cam = cam, x = x, y = y, z = z, dx = dx / d * drift, dy = dy / d * drift })
    return true
end
local function cut_to(n: number)
    local to, from = shots[n], shot.now
    if not to or to == from then
        return
    end
    call("CAMERA::SET_CAM_COORD", "i32,v3,b->", to.cam, to.x, to.y, to.z, false)
    call("CAMERA::SET_CAM_ACTIVE", "i32,b->", to.cam, true)
    if from then
        call("CAMERA::SET_CAM_ACTIVE", "i32,b->", from.cam, false)
        shot.cuts += 1
    end
    shot.now, shot.n, shot.at = to, n, clock()
end
local function cut_to_name(name: string)
    for i, s in ipairs(shots) do
        if s.name == name then
            cut_to(i)
        end
    end
end
-- Everybody changes at once, and the camera with them: to `name`, or to the next one if that is on already
function real.cut_move(mood: string, name: string)
    if shot.now and shot.now.name == name and #shots > 1 then
        cut_to(shot.n % #shots + 1)
    else
        cut_to_name(name)
    end
    real.hard = true
    play_all(mood)
    real.hard = false
end
function real.shot_of(name: string): number?
    for i, s in ipairs(shots) do
        if s.name == name then
            return i
        end
    end
    return nil
end
local function move_camera() -- every tick
    local s = shot.now
    if s then
        local t = math.min(clock() - shot.at, 10)
        call("CAMERA::SET_CAM_COORD", "i32,v3,b->", s.cam, s.x + s.dx * t, s.y + s.dy * t, s.z, false)
    end
end

-- r, f and height over the stage floor of the camera; the same of what it looks at; how fast it drifts.
-- All look low, so the band stands above the highway.
local SHOTS: { any } = {
    { "wide", 0.0, 8.7, 2.5, 0.0, 0.0, 0.30, 0.08 },
    { "left", -3.6, 3.9, 0.9, 0.2, 0.0, 0.55, 0.10 },
    { "drums", 0.45, 0.85, 1.35, 0.0, -2.0, 0.50, 0.05 }, -- past the head of the bass, which would hang before it
    { "you", -0.75, 3.95, 1.35, -1.25, 0.9, 0.76, 0.08 },
    { "high", 2.6, 7.6, 3.4, 0.0, -0.6, 0.55, 0.15 },
    { "partner", 0.75, 3.95, 1.35, 1.25, 0.9, 0.76, 0.08 },
    { "crowd", 2.35, -2.3, 2.1, -2.2, 6.0, 0.1, 0.05 },
    { "right", 3.9, 3.9, 0.9, 0.4, 0.0, 0.55, 0.10 },
}
local function moved(name: string): number -- on a small stage the two of you may stand elsewhere: their cameras go along
    return if name == "you" then STAGE.MARKS.player[1] + 1.30 elseif name == "partner" then STAGE.MARKS.partner[1] - 1.30 else 0
end
-- The drums are seen through the gap between the two of you. Where you stand closer together than usual, the neck of the bass
-- and a shoulder fill that gap: then the camera stands behind you both, nearer to the drums, and nobody can be in front of it.
function real.shots(): { any }
    local close = STAGE.MARKS.partner[1] - STAGE.MARKS.player[1] <= 2.5
    local list = table.clone(SHOTS)
    for i, w in ipairs(list) do
        local own = stage.spot.cameras and stage.spot.cameras[w[1]]
        if own then -- this stage has its own place for it
            list[i] = { w[1], table.unpack(own) }
        elseif w[1] == "drums" and close then
            local middle = (STAGE.MARKS.partner[1] + STAGE.MARKS.player[1]) / 2
            list[i] = { "drums", middle, STAGE.MARKS.player[2] - 0.40, 1.35, 0.0, -2.0, 0.70, 0.02 }
        elseif w[1] == "partner" and close then -- from further out, or the picture's edge cuts through you
            list[i] = { "partner", 1.95, 3.95, 1.35, 1.20, 0.9, 0.76, 0.08 }
        end
    end
    return list
end
-- Is there something of the map between two places? Nil if the game does not say. People do not count.
function real.between(me: string, a: { number }, b: { number }): boolean?
    local ok, id = call("SHAPETEST::START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE", "v3,v3,i32,h,i32->i32",
        a[1], a[2], a[3], b[1], b[2], b[3], 1 + 16, me, 4) -- the map and objects
    if not ok or type(id) ~= "number" or id == 0 then
        return nil
    end
    local hit, at, normal, what = buffer.create(16), buffer.create(16), buffer.create(16), buffer.create(16)
    local okr, state = call("SHAPETEST::GET_SHAPE_TEST_RESULT", "i32,buf,buf,buf,buf,b->i32", id, hit, at, normal, what, false)
    return if okr and state == 2 then buffer.readi32(hit, 0) ~= 0 else nil
end
-- How many of the people a camera is there for are behind something: the drummer and both of you, or the one it is about.
-- Two lines to each, half a metre apart: a pole in front of somebody does not count, a roof or an awning does.
function real.hidden_from(me: string, w: any, floor_z: number): number
    local who = { STAGE.MARKS.drums, STAGE.MARKS.player, STAGE.MARKS.partner }
    who = if w[1] == "drums" then { who[1] } elseif w[1] == "you" then { who[2] } elseif w[1] == "partner" then { who[3] }
        elseif w[1] == "crowd" then { { w[5], w[6] - 2.5 } } else who
    local r, f = w[2] + moved(w[1]), w[3]
    local x, y = stage.at(r, f)
    local n = 0
    for _, m in ipairs(who) do
        local dr, df = m[1] - r, m[2] - f
        local l = math.max(0.1, math.sqrt(dr * dr + df * df))
        local blocked = 0
        for _, side in ipairs({ -0.25, 0.25 }) do
            local tx, ty = stage.at(m[1] - df / l * side, m[2] + dr / l * side)
            local cam, them = { x, y, floor_z + w[4] }, { tx, ty, floor_z + 1.25 } -- and back: a camera inside something sees out of it
            blocked += if real.between(me, cam, them) or real.between(me, them, cam) then 1 else 0
        end
        n += if blocked == 2 then 1 else 0
    end
    return n
end
-- Which of them have a clear view: asked while the stage is still empty, or its own props would count
local function views(me: string, floor_z: number): any
    local clear: any = {}
    for _, w in ipairs(real.shots()) do
        local x, y = stage.at(w[2] + moved(w[1]), w[3])
        clear[w[1]] = clear_view(me, x, y, floor_z + w[4])
    end
    -- That one line from you to the camera came out differently from song to song at the same stage (somebody walks by, a palm
    -- moves), and it says nothing about the others. So the people a camera is for are looked for from there, and only that
    -- counts, if the test can be trusted here: it has to find the floor, and nothing in the air over it.
    local fx, fy = stage.at(0, 1.0)
    local trusted = real.between(me, { fx, fy, floor_z + 1.0 }, { fx, fy, floor_z - 1.5 }) == true
        and real.between(me, { fx, fy, floor_z + 1.5 }, { fx, fy, floor_z + 1.0 }) == false
    local left, out = 1, {} :: { any } -- the wide one is always there
    for _, w in ipairs(real.shots()) do
        local name = w[1]
        if name ~= "wide" then
            local n = if trusted then real.hidden_from(me, w, floor_z) elseif clear[name] then 0 else 1
            clear[name] = true
            if n > 0 then
                clear[name] = false
                table.insert(out, { name, n })
            else
                left += 1
            end
        end
    end
    table.sort(out, function(a, b)
        return a[2] < b[2]
    end)
    local gone = {}
    for _, o in ipairs(out) do -- three cameras at least: the best of the others come back
        if left < 3 then
            clear[o[1]] = true
            left += 1
        else
            table.insert(gone, string.format("%s (%d hidden)", o[1], o[2]))
        end
    end
    for name in string.gmatch(stage.spot.no_cameras or "", "%a+") do -- seen to be no good at this stage
        clear[name] = false
        table.insert(gone, name .. " (switched off here)")
    end
    say("cameras left out: " .. (if #gone > 0 then table.concat(gone, ", ") else "none") .. (if trusted then "" else "; the lines could not be checked"))
    if stage.spot.real and not clear.wide then -- a small room: as far back as there is a view
        clear.wide_at = 4.4
        for _, f in ipairs({ 4.8, 5.4, 6.0, 6.8, 7.7 }) do
            local x, y = stage.at(0, f)
            clear.wide_at = if clear_view(me, x, y, floor_z + 2.5) then f else clear.wide_at
        end
    end
    return clear
end
local function start_camera(clear: { [string]: boolean }, floor_z: number, alone: boolean)
    shots, shot = {}, { now = nil, n = 0, at = 0.0, cuts = 0 }
    for _, w in ipairs(real.shots()) do
        local r, f = w[2] + moved(w[1]), w[3]
        if w[1] == "wide" and not clear.wide then
            f = clear.wide_at or 7.0 -- nearer; it always exists
        end
        local x, y = stage.at(r, f)
        local tx, ty = stage.at(w[5] + moved(w[1]), w[6])
        if w[1] == "wide" or (clear[w[1]] and not (alone and w[1] == "partner")) then
            if not add_shot(w[1], x, y, floor_z + w[4], tx, ty, floor_z + w[7], w[8]) and w[1] == "wide" then
                say("no stage camera: keeping the game's")
                return
            end
        end
    end
    cut_to(1)
    call("CAMERA::RENDER_SCRIPT_CAMS", "b,b,i32,b,b,i32->", true, false, 0, true, false, 0)
    local names = {}
    for _, s in ipairs(shots) do
        table.insert(names, s.name)
    end
    say("cameras: " .. table.concat(names, ", ") .. (if clear.wide then "" else " (the wide view is blocked: nearer)"))
end
local function stop_camera()
    local list = shots
    shots, shot.now = {}, nil
    if #list > 0 then
        call("CAMERA::RENDER_SCRIPT_CAMS", "b,b,i32,b,b,i32->", false, false, 0, true, false, 0)
        for _, s in ipairs(list) do
            call("CAMERA::SET_CAM_ACTIVE", "i32,b->", s.cam, false)
            call("CAMERA::DESTROY_CAM", "i32,b->", s.cam, false)
        end
    end
end


-- Soles on the floor. How high the ankles are over the ground when somebody just stands says how thick their shoes are;
-- once they hold their first pose, everyone goes up or down until the ankles are that high again. The drummer's hips
-- have to be over the stool instead.
local SEAT_HIP = 0.571
local function low_bones(seconds: number): { [string]: number }
    local sum, n = {}, {}
    local finish = clock() + seconds
    repeat
        for _, a in ipairs(actors) do
            local low = nil
            if a.role == "drums" and a.sole then
                local hip = stage.bone_at(a.h, "SKEL_Pelvis")
                low = hip and hip[3]
            elseif a.role ~= "cheer" then
                local l, r = stage.bone_at(a.h, "SKEL_L_Foot"), stage.bone_at(a.h, "SKEL_R_Foot")
                low = if l and r then math.min(l[3], r[3]) else nil
            end
            if low then
                sum[a.h], n[a.h] = (sum[a.h] or 0) + low, (n[a.h] or 0) + 1
            end
        end
        vise.wait(0)
    until clock() >= finish
    for h, v in pairs(sum) do
        sum[h] = v / n[h]
    end
    return sum
end
local function measure_shoes()
    local low = low_bones(0.2)
    for _, a in ipairs(actors) do
        if a.role ~= "cheer" then
            local _, _, z = coords(a.h)
            local over = if low[a.h] and z then low[a.h] - (z - ground_to_middle) else 0.09
            a.sole = if over > 0.05 and over < 0.17 then over else 0.09
        end
    end
end
local function feet_down()
    local function off(): ({ [string]: number }, number, number)
        local low, by, least, most = low_bones(0.2), {}, math.huge, -math.huge
        for _, a in ipairs(actors) do
            local x, y = coords(a.h)
            if low[a.h] and x and a.sole then
                local d = low[a.h] - stage.floor(stage.where(x, y)) - (if a.role == "drums" then SEAT_HIP else a.sole)
                by[a.h], least, most = d, math.min(least, d), math.max(most, d)
            end
        end
        return by, least, most
    end
    local by, least, most = off()
    if least > most then
        say("nobody's feet could be found")
        return
    end
    for _, a in ipairs(actors) do
        local d, x, y, z = by[a.h], coords(a.h)
        if d and x and math.abs(d) > 0.004 then
            call("ENTITY::SET_ENTITY_COORDS_NO_OFFSET", "h,v3,b,b,b,f32->", a.h, x, y, z - math.clamp(d, -0.3, 0.3), false, false, false, 0.0)
        end
    end
    vise.wait(250)
    local _, least2, most2 = off()
    say(string.format("feet and seat: %+.1f to %+.1f cm from the floor before, %+.1f to %+.1f after", least * 100, most * 100, least2 * 100, most2 * 100))
end

-- The stages of the map that you kept on the tour
local PLACES: { any } = require("festival_places")
local ON_STAGE: { [number]: { any } } = require("festival_stage_things")
-- The stage at a place: what the tour saved here, or else what comes with the mod. "no" is a place without one.
function real.stage_at(i: number): string?
    local own = vise.storage.get("stage_" .. i)
    return own or not vise.storage.get("own_stages") and (PLACES[i].stage or "no") or nil -- own_stages: a tour from the very beginning
end
function real.read()
    real.kept = {}
    for i, p in ipairs(PLACES) do
        local n = {}
        for v in string.gmatch(tostring(real.stage_at(i) or ""), "%-?[%d%.]+") do
            table.insert(n, tonumber(v))
        end
        if #n == 5 and not p.closed then
            local kx, ky = p.x - p.lx, p.y - p.ly -- the way the kit there looks
            local l = math.max(0.01, math.sqrt(kx * kx + ky * ky))
            table.insert(real.kept, { i = i, name = p.name, x = n[1], y = n[2], z = n[3], fx = n[4], fy = n[5], kit = p.kit, shift = p.shift, big = p.big, no_cameras = p.no_cameras, cameras = p.cameras, dance = p.dance, apart = p.apart, kx = kx / l, ky = ky / l })
        end
    end
    real.left = 0 -- places the tour has not shown yet
    for i = 1, #PLACES do
        local v = real.stage_at(i)
        real.left += if (v and v ~= "no ground") or PLACES[i].closed then 0 else 1
    end
    real.at = math.clamp(real.at, 1, math.max(1, #real.kept))
end
real.read()
function real.here(x: number, y: number, z: number, within: number?): any
    for _, k in ipairs(real.kept) do
        if (k.x - x) ^ 2 + (k.y - y) ^ 2 < (within or 12) ^ 2 and math.abs(k.z + 1 - z) < 4 then
            return k
        end
    end
    return nil
end

-- The police. Whatever a show sets off around you (people moved aside, a crowd that comes and goes, sparks) is not your
-- crime: you have no control then. So nobody starts a show while wanted, and a wanted level that comes up during one, or
-- just after it, is taken away. `real.law` is there from the start of a show until a few seconds after it, or until you do
-- something of your own that the police may mind: from then on your stars are yours.
function real.stars(): number?
    local okm, me = call("PLAYER::PLAYER_PED_ID", "->h")
    if not okm or not exists(me) then
        return nil
    end
    local ok, n = call("PLAYER::GET_PLAYER_WANTED_LEVEL", "h->i32", me)
    return if ok and type(n) == "number" and n >= 0 and n <= 6 then n else nil
end
function real.forgive()
    local okm, me = call("PLAYER::PLAYER_PED_ID", "->h")
    if okm and exists(me) then
        call("PLAYER::CLEAR_PLAYER_WANTED_LEVEL", "h->", me)
    end
end
function real.acting(): boolean
    local okm, me = call("PLAYER::PLAYER_PED_ID", "->h")
    if control_taken or not okm or not exists(me) then
        return false
    end
    local okv, driving = call("PED::IS_PED_IN_ANY_VEHICLE", "h,b,b,b->b", me, false, false, false)
    local oka, attack = call("PAD::IS_CONTROL_PRESSED", "i32,u32->b", 0, real.ATTACK)
    return (okv and driving == true) or (oka and attack == true) or yes("PED::IS_PED_SHOOTING", me) or yes("PED::IS_PED_IN_MELEE_COMBAT", me)
end
real.ATTACK = joaat("INPUT_ATTACK")
function real.hunted(): boolean
    if real.law or (real.stars() or 0) == 0 then
        return false
    end
    show(tr("The police are after you. Lose them first."))
    return true
end
vise.on_tick(function()
    while true do
        local law = real.law
        local after = law and law.to < math.huge
        if law and clock() > law.to then
            real.law = nil
        elseif after and real.acting() then
            real.law = nil
            say("police: you are on your own again")
        elseif law then
            local n = real.stars() or 0
            if n > 0 and law.seen == 0 then
                law.times += 1
                if law.times <= 5 then
                    local _, score = call("LAW::GET_WANTED_SCORE", "h->i32", home and home.me or select(2, call("PLAYER::PLAYER_PED_ID", "->h")))
                    say(string.format("police: %d stars (score %s) %.1f s into the show, %s, song at %.1f s, taken away", n, tostring(score), clock() - law.from,
                        if law.to < math.huge then "after you left" else tostring(ui.mode), engine.state.pos or -1))
                end
            elseif n == 0 and law.seen > 0 then
                law.tries = 0
            end
            law.seen = n
            if n > 0 then
                law.tries += 1
                real.forgive()
                if law.tries > 20 then
                    say("police: the wanted level stays, whatever we ask")
                    real.law = nil
                end
            end
        end
        vise.wait(if after then 0 else 100) -- a shot is over in a moment
    end
end)

-- The people around you. A stage can lie where guests are not wanted: behind a bar, the staff would shout at you, hit you and
-- call the police in the middle of a song. So while the show lasts, and a moment after it, nobody around takes offence. The game
-- asks for that again on every frame, so nothing stays changed. Who is after you all the same is stopped, and let be afterwards.
vise.on_tick(function()
    local near, at, looked, soothed = {} :: { any }, 0, -9.0, {} :: { [string]: number }
    while true do
        local law = real.law
        if law and clock() < law.to - 8 then
            call("PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS_FOR_AMBIENT_PEDS_THIS_FRAME", "b->", true)
            if clock() - looked > 1.5 then
                near, at, looked = bystanders(), 0, clock()
            end
            local okm, me = call("PLAYER::PLAYER_PED_ID", "->h")
            for _ = 1, math.min(6, #near) do -- a few on each frame: asking everybody at once would be felt
                at = at % #near + 1
                local h = near[at].h
                local okf, after_you = false, false
                if okm and exists(h) then
                    okf, after_you = call("PED::IS_PED_IN_COMBAT", "h,h->b", h, me)
                end
                if okf and after_you == true and (soothed[h] or 0) < 10 then
                    if not soothed[h] then
                        soothed[h] = 0
                        call("PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS", "h,b->", h, true)
                        say(string.format("somebody was after you %.1f s into the show: stopped", clock() - law.from))
                    end
                    soothed[h] += 1
                    call("TASK::CLEAR_PED_TASKS", "h,b->", h, false)
                end
            end
        elseif next(soothed) then
            for h in pairs(soothed) do
                if exists(h) then
                    call("PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS", "h,b->", h, false)
                end
            end
            soothed = {}
        end
        vise.wait(0)
    end
end)

-- Puts up the stage and everyone on it. False (with the reason shown) when it cannot be done here.
local function set_stage(): boolean
    pose.ready, pose.trouble = false, {}
    real.unread = false
    pose_cmd({ cmd = "hello" })
    pose_cmd({ cmd = "play", clip = real.TRIAL.clip, ped = real.TRIAL.ped, sync = "1" })
    vise.wait(200)
    if kero then
        local deadline = clock() + 2
        while not pose.ready and clock() < deadline and not stop_asked do
            vise.wait(0)
        end
    end
    if not pose.ready then
        show(if kero then tr("Open Mic Pose did not answer. Restart the game and check ViceHook.log.")
            else "vi-emotes-pose.asi, which moves the band, did not answer. Install Open Mic again.")
        return false
    end
    if real.unread then
        local a, b, c = string.match(pose.version, "^(%d+)%.(%d+)%.(%d+)")
        local old = a ~= nil and tonumber(a) * 1000000 + tonumber(b) * 1000 + tonumber(c) < 1000059
        say("vi-emotes-pose " .. pose.version .. " cannot read the band's movements; it takes 1.0.59 or newer, tested with 1.0.64")
        show(if old then tr("Your VI Emotes is too old for the band. Update it to 2.0.1 or newer.") else tr("VI Emotes can't read the band's movements. Install the newest Open Mic."))
        return false
    end
    local okm, busy = pcall(vise.gameui.mission_flag)
    if okm and busy == true then
        show(tr("You are on a mission. Try again in free roam."))
        return false
    end
    if real.hunted() then
        return false
    end
    local ok, me = call("PLAYER::PLAYER_PED_ID", "->h")
    if not ok or not exists(me) then
        show(tr("There is no player character right now."))
        return false
    end
    local why = trouble_of(me, true)
    if why then
        show(tr("You are ") .. tr(why) .. tr(". Stand on open, flat ground."))
        return false
    end
    local x, y, z = coords(me)
    local okf, fx, fy = call("ENTITY::GET_ENTITY_FORWARD_VECTOR", "h->v3", me)
    local okh, facing = call("ENTITY::GET_ENTITY_HEADING", "h->f32", me)
    if not x or not okf or not okh then
        show(tr("Could not read where you stand."))
        return false
    end
    local len = math.max(0.01, math.sqrt(fx * fx + fy * fy))
    fx, fy = fx / len, fy / len

    local under = ground(x, y, z)
    ground_to_middle = if under then math.clamp(z - under, 0.85, 1.15) else 1.0
    curtain(true)
    real.now(0.15, "Calling the band")
    vise.wait(400)
    local partner = partner_beside(x, y, z)
    real.now(0.28, "Finding your places")
    couple = { me, partner }
    local kept = real.here(x, y, z)
    if kept then
        say("playing on the map's stage: " .. kept.name)
    end
    local spot = if kept then stage.take(kept) else stage.find(me, x, y, z, fx, fy)
    if stop_asked then
        return true
    end
    if spot.slope > 1.5 then
        show(tr("The ground is too steep here. Go to a street, a car park or the beach."))
        return false
    end
    local floor_z = if spot.deck or spot.real then spot.top else spot.base
    local heading = stage.heading()

    local _, who = call("PLAYER::_GET_PLAYER_CHARACTER_HASH", "i32->u32", 0)
    local mine = if who == LUCIA then "lucia" elseif who == JASON then "jason" elseif yes("PED::IS_PED_MALE", me) then "jason" else "lucia"
    local theirs = if mine == "jason" then "lucia" else "jason"
    home = { me = me, x = x, y = y, z = z, heading = facing, partner = partner, fx = fx, fy = fy }
    local function on_mark(h: string, role: string)
        local m = STAGE.MARKS[role]
        local px, py = stage.at(m[1], m[2])
        put(h, px, py, (if spot.deck then spot.top else stage.floor(m[1], m[2])) + ground_to_middle, heading)
        call("ENTITY::FREEZE_ENTITY_POSITION", "h,b->", h, true)
    end
    if partner then -- where they stood, to put them back there
        local px, py, pz = coords(partner)
        local okt, turned = call("ENTITY::GET_ENTITY_HEADING", "h->f32", partner)
        home.theirs = { px, py, pz, if okt then turned else facing }
    end
    if real.law or real.stars() then
        real.law = { from = clock(), to = math.huge, seen = 0, tries = 0, times = 0 }
    end
    take_control(true) -- asking takes a few frames
    add_actor(me, "player", false, "fest-" .. mine .. "-guitar")
    on_mark(me, "player")
    if partner then
        call("ENTITY::FREEZE_ENTITY_POSITION", "h,b->", partner, false)
        call("ENTITY::SET_ENTITY_COLLISION", "h,b,b,b->", partner, true, true, false)
        add_actor(partner, "partner", false, "fest-" .. theirs .. "-bass") -- this also takes them out of a car
        on_mark(partner, "partner")
        vise.wait(150)
        local px, py = stage.at(STAGE.MARKS.partner[1], STAGE.MARKS.partner[2])
        local bx, by = coords(partner)
        if not bx or (bx - px) ^ 2 + (by - py) ^ 2 > 4 then
            on_mark(partner, "partner") -- once more
            vise.wait(300)
            bx, by = coords(partner)
        end
        local why = if not exists(partner) then "gone" elseif not bx or (bx - px) ^ 2 + (by - py) ^ 2 > 4 then "still somewhere else" else trouble_of(partner, false)
        if why then
            say("your partner is " .. why .. ": you play without them")
            for i = #actors, 1, -1 do
                if actors[i].h == partner then
                    real.hold(partner, actors[i].weapon)
                    table.remove(actors, i)
                end
            end
            hush(partner, false)
            call("ENTITY::FREEZE_ENTITY_POSITION", "h,b->", partner, false)
            call("PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS", "h,b->", partner, false)
            home.partner, partner = nil, nil
        end
    end
    say(if partner then "both of you are on stage" else "your partner is not here: somebody else takes the bass")
    send({ cmd = "duck", v = 0 }) -- whatever else plays here, a bar's music too: the game's own sound goes off, ours does not
    real.crowd(0.25)
    real.now(0.40, "Tuning the guitars")
    if spot.real then
        stage.clear_things(ON_STAGE[kept.i] or {})
    end
    local clear = views(me, floor_z)
    local clips = {}
    for _, body in ipairs(if partner then { actors[1].body, actors[2].body } else { actors[1].body, "fest-jason-bass", "fest-lucia-bass" }) do
        for _, mood in ipairs({ "groove", "miss", "win", "lose", "ready" }) do
            table.insert(clips, body .. "-" .. mood)
        end
    end
    for _, sex in ipairs({ "male", "female" }) do
        for _, c in ipairs({ "drums-groove", "drums-ready", "keys-groove", "keys-ready", "clap" }) do
            table.insert(clips, "fest-" .. sex .. "-" .. c)
        end
    end
    for i = 1, #clips, 6 do
        pose_cmd({ cmd = "preload", clips = table.concat(clips, ",", i, math.min(i + 5, #clips)) })
    end
    clear_stage()
    if #hidden > 0 then
        say(string.format("%d people were in the way: out of sight for now", #hidden))
    end
    stage.build()
    real.now(0.52, "Letting the crowd in")
    ask_people(me, spot.x, spot.y, z, if kept then ON_STAGE[kept.i] else nil)
    start_camera(clear, floor_z, false)
    local until_t = clock() + 7
    while (stage.waiting() or #requests > 0) and clock() < until_t and not stop_asked do
        real.now(0.55 + 0.27 * crowd_count.came / math.max(1, crowd_count.asked), "Letting the crowd in")
        send({ cmd = "poll" }) -- the crowd is only heard while somebody is at it
        vise.wait(0)
    end
    if stop_asked then
        return true
    end
    if not stage.report() then
        show(tr("The stage could not be put up here."))
        return false
    end
    stage.settle()
    local bassist = false
    for _, a in ipairs(actors) do
        bassist = bassist or a.role == "partner"
    end
    if not bassist then
        say("nobody came for the bass")
        stage.put_away("bass")
    end
    measure_shoes()
    -- Both hands rest on the instrument in this one, so it can be put into them
    play_all("ready")
    real.now(0.90, "Sound check")
    vise.wait(900)
    feet_down()
    -- Bodies differ, so the keyboard and the drums go to where the hands really are
    local fits = {}
    for _, a in ipairs(actors) do
        local prop = if a.role == "drums" then "kit" elseif a.role == "keys" then "board" else nil
        if prop then
            table.insert(fits, { h = a.h, prop = prop, key = string.match(a.body, "^fest%-(%a+)") .. "-" .. a.role, mark = STAGE.MARKS[a.role] })
        end
    end
    stage.fit(fits, 0.4)
    for _, a in ipairs(table.clone(actors)) do
        if a.role == "player" then
            stage.pin(a.h, "guitar", string.sub(a.body, 6))
        elseif a.role == "partner" then
            stage.pin(a.h, "bass", string.sub(a.body, 6))
        elseif a.role == "drums" then
            local sex = string.match(a.body, "^fest%-(%a+)")
            stage.pin(a.h, "stick-L", sex .. "-stick-L")
            stage.pin(a.h, "stick-R", sex .. "-stick-R")
            local hip = stage.bone_at(a.h, "SKEL_Pelvis")
            if hip then
                say(string.format("the drummer's hip is %.2f m over the floor (meant: 0.57)", hip[3] - floor_z))
            end
        end
    end
    real.now(1, "Here we go")
    return true
end

-- ---------------------------------------------------------------------------
-- Timing offsets
-- ---------------------------------------------------------------------------

local offsets = {
    input = tonumber(vise.storage.get("input_ms")) or 0.0,     -- how late you tap to what you hear
    picture = tonumber(vise.storage.get("picture_ms")) or 30.0, -- how much later the picture is than the sound; 33 was measured with frame generation
}
local timing = { eye = false, taps = 0 }

local function stats(list: { number }): (number, number)
    if #list == 0 then
        return 0, 0
    end
    local sorted = table.clone(list)
    table.sort(sorted)
    local mid = sorted[(#sorted + 1) // 2]
    local sum, n = 0.0, 0
    for _, v in ipairs(sorted) do -- spread around the median, without wild taps
        if math.abs(v - mid) < 150 then
            sum += (v - mid) ^ 2
            n += 1
        end
    end
    return mid, math.sqrt(sum / math.max(1, n))
end

local function tap_round(by_eye: boolean): (number?, number)
    timing.eye = by_eye
    timing.taps = 0
    ui.caption = if by_eye
        then "EYES: no sound now. Press any lane as each dot reaches the line."
        else "EARS: press any lane on every kick drum."
    send({ cmd = "volume", v = if by_eye then 0 else VOLUME })
    send({ cmd = "play", from = 0 })
    engine.events = {}
    local taps = {}
    local finish = TRACK.first_beat + 28 * BEAT
    local deadline = clock() + finish + 5
    vise.wait(200)
    while clock() < deadline and not stop_asked do
        send({ cmd = "poll" })
        local now = song_now()
        if engine.state.held or (now and now > finish) then
            break
        end
        for _, e in ipairs(engine.events) do
            if e.down and e.lane <= 5 and e.t and e.t > TRACK.first_beat + 3.5 * BEAT then -- four beats to find the pulse
                local beats = (e.t - TRACK.first_beat) / BEAT
                table.insert(taps, (beats - math.floor(beats + 0.5)) * BEAT * 1000)
                timing.taps = #taps
            end
        end
        engine.events = {}
        vise.wait(0)
    end
    send({ cmd = "stop" })
    if stop_asked or #taps < 8 then
        return nil, 0
    end
    return stats(taps)
end

local function timing_test()
    ui.title = "OPEN MIC: YOUR TIMING"
    ui.caption = "Loading..."
    if not start_engine() then
        return
    end
    take_control(true)
    send({ cmd = "listen", on = true })
    local ear, ear_spread = tap_round(false)
    if not ear then
        show(if stop_asked then "Stopped" else "Not enough taps to measure. Controller seen: " .. tostring(engine.state.pad))
        return
    end
    show(string.format("By ear: %+.0f ms, spread %.0f ms", ear, ear_spread))
    vise.wait(800)
    local eye, eye_spread = tap_round(true)
    if not eye then
        show(if stop_asked then "Stopped" else "Not enough taps by eye")
        return
    end
    show(string.format("By eye: %+.0f ms, spread %.0f ms", eye, eye_spread))
    offsets.input, offsets.picture = ear, eye - ear
    vise.storage.set("input_ms", ear)
    vise.storage.set("picture_ms", eye - ear)
    show(string.format("Saved. The picture is %+.0f ms behind the sound.", eye - ear))
end

-- ---------------------------------------------------------------------------
-- Judging and scoring
-- ---------------------------------------------------------------------------

local WINDOWS = { { 0.035, "PERFECT", 100 }, { 0.070, "GREAT", 70 }, { 0.110, "GOOD", 40 } }
local HOLD_POINTS = 50 -- for every beat held
local STREAK_STEP, MAX_MULT = 10, 4
local STARS = { 0.10, 0.30, 0.50, 0.70, 0.85 } -- of the best possible score
-- Overdrive doubles everything. A phrase fills a quarter; half is enough to start; a full one lasts 32 beats.
local PHRASE_WORTH, OVER_FROM, OVER_BEATS = 0.25, 0.5, 32

local function mult_of(streak: number): number
    return math.min(MAX_MULT, 1 + streak // STREAK_STEP)
end

local function new_game()
    local phrases = {} :: { [number]: { left: number, lost: boolean } }
    for p, n in pairs(PHRASES) do
        phrases[p] = { left = n, lost = false }
    end
    return {
        phrases = phrases,
        energy = 0.0, -- 0 to 1
        over = false, -- the overdrive is on
        overs = 0,
        over_at = -9.0,
        over_end = -9.0,
        gain_at = -9.0,
        clock_at = nil :: number?, -- song time up to which the overdrive has been used up
        done = {} :: { [number]: string }, -- note index -> hit | miss
        first = 1, -- notes before this one are finished with
        held = { false, false, false, false },
        last_at = 0.0, -- where the song was a moment ago
        ready_until = -9.0, -- after a pause: the notes before this were already played
        holding = {} :: { [number]: { note: number, paid: number } }, -- lane -> a hold note being held
        dropped = {} :: { [number]: boolean },
        flash = { -9, -9, -9, -9 } :: { number },
        burst = { -9, -9, -9, -9 } :: { number },
        word = "",
        word_at = -9.0,
        mult_at = -9.0,
        broke_at = -9.0,
        score = 0.0,
        streak = 0,
        best = 0,
        counts = { PERFECT = 0, GREAT = 0, GOOD = 0, MISS = 0 } :: { [string]: number },
        mood = 0.5, -- 0 tired, 1 thrilled
        quiet = false, -- the music dips after a miss, until the next hit
        stumble = false, -- a multiplier was just lost
        errors = {} :: { number },
        marks = {} :: { any }, -- the last hits, for the early and late meter
        off = 0.0,
        stars = 0,
        star_at = -9.0,
        banner = "",
        banner_at = -9.0,
        run = {} :: { number }, -- the score after every twentieth of the song
        rival = nil :: any, -- the same from your best run
    }
end
local game = new_game()
local function worth(g: any): number -- what points are multiplied by now
    return mult_of(g.streak) * (if g.over then 2 else 1)
end
function real.game(): any
    return game
end
local function start_over()
    local g = game
    if g.over or g.energy < OVER_FROM then
        return
    end
    g.over, g.over_at, g.overs = true, clock(), g.overs + 1
    stage.pyro(true)
    say(string.format("overdrive with %.0f%% charged", g.energy * 100))
end
local function run_over(now: number)
    local g = game
    if g.over and g.clock_at then
        g.energy -= math.clamp(now - g.clock_at, 0, 1) / (OVER_BEATS * BEAT)
        if g.energy <= 0 then
            g.energy, g.over, g.over_end = 0, false, clock()
            stage.pyro(false)
            say(string.format("overdrive ended at %.1f s", now))
        end
    end
    g.clock_at = now
end

local BEST_SCORE = 1.0
local function best_possible(): number
    local s = 0.0
    for i, n in ipairs(TRACK.notes) do
        s += (WINDOWS[1][3] :: number + HOLD_POINTS * n[3] / BEAT) * mult_of(i)
    end
    return s
end
local function stars_of(score: number): number
    local n = 0
    for _, share in ipairs(STARS) do
        if score >= share * BEST_SCORE then
            n += 1
        end
    end
    return n
end

-- `only`: this note and no other. `exact`: played on its moment by us, so it says nothing about the player's timing
local function press(lane: number, t: number, only: number?, exact: boolean?)
    local g = game
    g.flash[lane] = clock()
    local best, gap = nil :: number?, 9.0
    for i = g.first, #TRACK.notes do
        local n = TRACK.notes[i]
        if n[1] > t + 0.2 then
            break
        end
        if n[2] == lane and not g.done[i] and math.abs(n[1] - t) < gap then
            best, gap = i, math.abs(n[1] - t)
        end
    end
    if only then
        best, gap = only, math.abs(TRACK.notes[only][1] - t)
    end
    for _, w in ipairs(WINDOWS) do
        if best and gap <= (w[1] :: number) then
            local n = TRACK.notes[best]
            g.done[best] = "hit"
            local off = (t - n[1]) * 1000
            g.off = off
            -- Someone who is always early or late by the same bit is on time: follow it, quickly at first
            if not exact then
                table.insert(g.errors, off)
                real.meters.mark(g, off)
                offsets.input = math.clamp(offsets.input + off * math.max(0.03, 1 / (8 + #g.errors)), -120, 150)
            end
            local before = mult_of(g.streak)
            g.streak += 1
            g.best = math.max(g.best, g.streak)
            if g.streak % 50 == 0 then
                real.meters.cheer(g, g.streak .. tr(" IN A ROW"))
            end
            local mult = mult_of(g.streak)
            if mult > before then
                g.mult_at = clock()
            end
            g.score += (w[3] :: number) * worth(g)
            g.counts[w[2] :: string] += 1
            g.mood = math.min(1, g.mood + 0.04)
            g.word, g.word_at = w[2] :: string, clock()
            g.burst[lane] = clock()
            local phrase = g.phrases[PHRASE_OF[best] or 0]
            if phrase then
                phrase.left -= 1
                if phrase.left == 0 and not phrase.lost then
                    real.glow_known, g.energy, g.gain_at = true, math.min(1, g.energy + PHRASE_WORTH), clock()
                end
            end
            if n[3] > 0 then
                g.holding[lane] = { note = best, paid = n[1] }
            end
            if g.quiet then
                g.quiet = false
                send({ cmd = "volume", v = VOLUME })
            end
            return
        end
    end
end

-- Pays a held note up to song time t. Letting go early only ends the points.
local function pay_hold(lane: number, t: number, let_go: boolean)
    local g = game
    local h = g.holding[lane]
    if not h then
        return
    end
    local n = TRACK.notes[h.note]
    local finish = n[1] + n[3]
    local upto = math.min(t, finish)
    if let_go and finish - t < 0.12 then
        upto = finish -- close enough
    end
    if upto > h.paid then
        g.score += (upto - h.paid) / BEAT * HOLD_POINTS * worth(g)
        h.paid = upto
    end
    if let_go or upto >= finish then
        g.holding[lane] = nil
        if upto < finish then
            g.dropped[h.note] = true
        end
    end
end

local function miss(i: number)
    local g = game
    g.done[i] = "miss"
    g.counts.MISS += 1
    local phrase = g.phrases[PHRASE_OF[i] or 0]
    if phrase then
        phrase.lost = true
    end
    if mult_of(g.streak) > 1 then
        g.stumble = mult_of(g.streak) >= 3 -- falling over a short streak is too much
        g.broke_at = clock()
    end
    g.streak = 0
    g.mood = math.max(0, g.mood - 0.12)
    g.word, g.word_at = "MISS", clock()
    if not g.quiet then
        g.quiet = true
        send({ cmd = "volume", v = VOLUME_MISSED })
    end
end

-- A strum at nothing, or with the wrong frets: the streak is gone, as on a missed note, but it is not counted as one
function real.slip(t: number)
    local g = game
    g.slips = (g.slips or 0) + 1
    if g.streak == 0 then
        return
    end
    if mult_of(g.streak) > 1 then
        g.stumble = mult_of(g.streak) >= 3
        g.broke_at = clock()
    end
    g.streak = 0
    g.mood = math.max(0, g.mood - 0.06)
    g.word, g.word_at = "WRONG STRUM", clock()
end

-- ---------------------------------------------------------------------------
-- The band and the camera: cuts land on a bar line
-- ---------------------------------------------------------------------------

local TICK_LATE = 0.014 -- a tick notices a bar line half a game frame late
local BODY_LATE = 0.060 -- from this script's tick to the finished frame (tequila-native.log, "tick hold")
local STUMBLE_TIME = 1.1

local SHOT_BARS = { 4, 2, 2, 2 } -- how long a camera stays, by multiplier

local function new_show()
    return { bar = -99, shot_bar = -99, people = 0, down_until = -9.0, next_stumble = -9.0 }
end
local show_now = new_show()

local function direct(now: number)
    local s, g = show_now, game
    if g.stumble then
        g.stumble = false
        if now >= s.next_stumble then
            s.down_until, s.next_stumble = now + STUMBLE_TIME, now + 6 -- the crowd hears it
            real.faces.all(real.players(), "stumble", 1.4)
            say(string.format("%.1f s: stumble", now))
        end
    end
    -- Bodies are seen later than the sound is heard, so they start early by as much.
    local ahead = now + BODY_LATE + math.clamp(offsets.picture, 0, 120) / 1000 + TICK_LATE
    if real.due and (not real.clips or ahead >= real.clips.from) then
        real.due = false
        if real.song_cut then
            real.cut_move("song", real.song_cut)
        else -- the curtain is still down
            real.hard = true
            play_all("song")
            real.hard = false
            curtain(false)
            real.song_at = clock()
        end
        say(string.format("%.1f s: the band plays, %.0f ms after the beginning of their clips", now, if real.clips then (ahead - real.clips.from) * 1000 else 0))
    end
    real.faces.tick(real.players(), if g.over then 4 else mult_of(g.streak))
    local bar = math.floor((ahead - TRACK.first_beat) / (4 * BEAT))
    if bar == s.bar then
        return
    end
    local joined = s.bar == -99 -- just started, in the middle of a bar: the next line is the first
    s.bar = bar
    local people = 0
    for _, a in ipairs(actors) do
        people += if a.role == "cheer" then 0 else 1
    end
    if joined then
        s.people, s.shot_bar = people, bar
        return
    elseif people > s.people then -- somebody came late
        play_all("groove", true)
    end
    s.people = people
    if #shots < 2 or bar - s.shot_bar < (if g.over then 1 else SHOT_BARS[mult_of(g.streak)]) then
        return
    end
    s.shot_bar = bar
    cut_to(shot.n % #shots + 1)
    say(string.format("%.1f s: x%d, camera %s", now, worth(g), if shot.now then shot.now.name else "none"))
end

-- ---------------------------------------------------------------------------
-- The song
-- ---------------------------------------------------------------------------

local perf = {
    moves = {} :: { number }, -- how far the notes moved on from picture to picture, ms
    shown_last = 0.0,
    pictures = 0,
    tick_gaps = {} :: { number },
    tick_ms = 0.0,
    draw_ms = 0.0,
}
local results: any = nil
local new_score: string? = nil -- the song whose record the menu has to read again

-- Why the song has to end now, if it has to.
local function dancers_trouble(): string?
    for i = #actors, 1, -1 do
        local a = actors[i]
        local why = if exists(a.h) then trouble_of(a.h, false) else "gone"
        if why and a.role == "player" then
            return tr("You are ") .. tr(why)
        elseif why and a.extra then
            if a.role == "partner" then
                stage.put_away("bass")
            end
            pose_cmd({ cmd = "stop", ped = hex(a.h) })
            table.remove(actors, i)
            table.insert(leaving, { h = a.h, at = clock() + 3 })
        elseif why then
            say("your partner is " .. why .. ": you go on without them")
            home.partner = nil
            stage.put_away("bass")
            pose_cmd({ cmd = "stop", ped = hex(a.h) })
            real.faces.clear(a.h)
            table.remove(actors, i)
            if why ~= "gone" then
                hush(a.h, false)
                call("ENTITY::FREEZE_ENTITY_POSITION", "h,b->", a.h, false)
                call("PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS", "h,b->", a.h, false)
                set_actor(a.h, false)
            end
        end
    end
    return nil
end

local function play_song()
    ui.title, ui.caption = "OPEN MIC", "Getting on stage..."
    if not ui.curtain then -- not from the song page, which has begun it already
        real.now(0.05, "Loading the song")
        real.screens.begin()
    end
    local began = clock()
    cheering = { yes = 0, no = 0 }
    if not start_engine() or not set_stage() then
        return
    end
    take_control(true)
    real.remember(SONG_ID)
    say(string.format("people: %d of %d are here, %d could not come; ready after %.1f s", crowd_count.came, crowd_count.asked, crowd_count.failed, clock() - began))
    game = new_game()
    real.set_speed()
    BEST_SCORE = math.max(1, best_possible())
    local watching, phrases = LEVEL.id == "watch", 0
    for _ in pairs(PHRASES) do
        phrases += 1
    end
    say(string.format("song: %s%s, %s, %.1f beats a minute, %d notes, %d phrases; controller %s, layout %d%s", TRACK.where, TRACK.title, LEVEL.name, TRACK.bpm, #TRACK.notes,
        phrases, tostring(engine.state.pad), layout, if LAYOUTS[layout].guitar and real.strum then " with strumming" else ""))
    ui.pad = engine.state.pad ~= "none" and real.page.pad ~= false -- what you chose the song with
    show_now = new_show()
    perf.moves, perf.pictures, perf.tick_gaps, perf.tick_ms, perf.draw_ms = {}, 0, {}, 0, 0
    results = nil
    send({ cmd = "listen", on = true })
    send({ cmd = "volume", v = VOLUME })
    -- Behind the curtain until the game runs evenly: it has just put up a stage and brought a crowd
    local steady, beat_at, settle = 0, clock(), clock() + 2.5
    while steady < 10 and clock() < settle and not stop_asked do
        send({ cmd = "poll" })
        vise.wait(0)
        steady = if clock() - beat_at < 0.09 then steady + 1 else 0
        beat_at = clock()
    end
    real.from = TRACK.first_beat - 4 * BEAT - 0.3
    real.song_cut = nil
    real.ask_moves(real.from + real.CLIPS_AFTER)
    if stop_asked then
        return
    end
    send({ cmd = "play", from = real.from })
    engine.events = {}
    ui.mode, real.song_at = "song", clock()
    real.crowd(0.55)
    real.cheer(2, 0.9)
    local g = game
    local menu_since, streak_seen, over_seen = nil :: number?, 0, false
    local last, next_check, ended, looks = clock(), 0.0, false, 0
    chatter = 0
    watch_pause()
    local turn_at, started = clock(), clock()
    local guitar = if LAYOUTS[layout].guitar and real.strum then require("festival_guitar").new({
        notes = TRACK.notes, beat = BEAT, window = WINDOWS[#WINDOWS][1], game = real.game, slip = real.slip,
        hit = function(i: number, t: number, exact: boolean?)
            press(TRACK.notes[i][2], t, i, exact)
        end,
        let_go = function(lane: number, t: number)
            pay_hold(lane, t, true)
        end,
    }) else nil
    -- On after a pause, from `back` seconds before
    local function pick_up(at: number, back: number)
        if guitar then
            guitar.reset()
        end
        g.holding, g.held, g.clock_at = {}, { false, false, false, false }, nil
        g.ready_until = if back > 0 then at else -9.0
        show_now.bar, show_now.shot_bar = -99, -99
        real.from = math.max(at - back, TRACK.first_beat - 4 * BEAT - 0.3)
        real.song_cut = "left"
        curtain(false)
        real.ask_moves(real.from + real.CLIPS_AFTER) -- the band goes on from there too
        send({ cmd = "listen", on = true })
        send({ cmd = "play", from = real.from })
        engine.events = {}
        ui.mode = "song"
        started, last, turn_at = clock(), clock(), clock()
        menu_since, real.exit_share = nil, 0
    end
    while not stop_asked do
        local t0 = clock()
        local why = paused()
        if why then
            -- The menu is open: silence, and nothing of ours over it. Afterwards on from two seconds before.
            local at = song_now() or g.last_at
            send({ cmd = "stop" })
            send({ cmd = "listen", on = false })
            ui.mode = "paused"
            say(string.format("%.1f s: paused (%s)", at, why))
            repeat
                vise.wait(0)
            until not paused() or stop_asked
            if stop_asked then
                break
            end
            vise.wait(150) -- the button that closed the menu is let go
            pick_up(at, 2)
            continue
        end
        -- Our own menu: D-pad down (Back on a guitar) or Delete, held for a moment. Not Backspace: that also opens the menu of Tequila's MFG
        -- Unlocker, which then takes the arrow keys and Enter as well and changes its settings.
        if vise.input.pad_is_down(real.break_button()) or vise.input.is_down("DELETE") or real.want_break then
            menu_since = menu_since or t0
        else
            menu_since = nil
        end
        real.exit_share = if menu_since then (t0 - menu_since) / 0.35 else 0
        if real.exit_share >= 1 or real.want_break then
            real.want_break = false
            local at = song_now() or g.last_at
            send({ cmd = "stop" })
            send({ cmd = "listen", on = false })
            real.crowd(0.22)
            real.cut_move("ready", "wide")
            stage.put_out()
            say(string.format("%.1f s: the menu", at))
            real.page.pad = ui.pad
            real.break_at = at
            local what = real.run_screen("break")
            say("the menu: " .. what)
            if what == "resume" then
                show_now = new_show()
                pick_up(at, 2)
            elseif what == "restart" then
                if g.over then
                    stage.pyro(false)
                end
                g = new_game()
                game, show_now = g, new_show()
                pick_up(TRACK.first_beat - 4 * BEAT - 0.3, 0)
            else
                if what == "songs" then
                    wanted = "pick"
                end
                stop_asked = true
            end
            continue
        end
        local gap = clock() - turn_at -- since our last turn
        turn_at = clock()
        send({ cmd = "poll" })
        if engine.state.held then
            -- In the pause menu we get no turns at all: festival.asi has silenced the song, and this is the first one
            -- after it. A short gap was only a hiccup of the game, and costs nothing but the hiccup.
            say(string.format("%.1f s: the game stood still for %.1f s", engine.state.held_pos, gap))
            pick_up(engine.state.held_pos, if gap > 0.8 then 2 else 0)
            continue
        end
        local now = song_now()
        if not now then
            if clock() - started < 0.5 then -- the first sound is still on its way to the speakers
                vise.wait(0)
                continue
            end
            ended = true
            break
        end
        g.last_at, real.from = now, nil
        for _, e in ipairs(engine.events) do
            if watching then
                continue
            end
            ui.pad = e.src ~= "k"
            if (e.lane == 5 or e.lane == 8) and e.down then
                start_over()
            elseif guitar and e.src ~= "k" and e.lane <= 7 then -- strummed: the chart says what it plays
                local down, t = {}, e.t and e.t - offsets.input / 1000
                for lane = 1, 4 do
                    down[lane] = bit32.btest(e.frets or 0, bit32.lshift(1, lane - 1))
                    if e.lane > 5 and e.down and down[lane] then
                        g.flash[lane] = clock()
                    end
                end
                if e.lane <= 4 then
                    g.held[e.lane] = e.down
                    if t and not e.down then
                        pay_hold(e.lane, t, true)
                    end
                    if t then
                        guitar.fret(t, down)
                    end
                elseif e.lane > 5 and e.down and t then
                    guitar.strum(t, down)
                end
            elseif e.lane <= 4 then
                g.held[e.lane] = e.down
                if e.t then
                    local t = e.t - offsets.input / 1000
                    if e.down then
                        press(e.lane, t)
                    else
                        pay_hold(e.lane, t, true)
                    end
                end
            end
        end
        engine.events = {}
        if watching then
            for i = g.first, #TRACK.notes do
                local n = TRACK.notes[i]
                if n[1] > now then
                    break
                end
                if not g.done[i] then
                    press(n[2], n[1])
                end
            end
            start_over()
        end
        if guitar and not watching then
            guitar.tick(now - offsets.input / 1000)
        end
        run_over(now)
        for lane = 1, 4 do
            pay_hold(lane, now, false)
        end
        for i = g.first, #TRACK.notes do
            local n = TRACK.notes[i]
            if n[1] > now - 0.15 - math.max(0, offsets.input / 1000) then
                break
            end
            if not g.done[i] then
                miss(i)
            end
            if i == g.first and n[1] + n[3] < now - 1 then
                g.first = i + 1
            end
        end
        direct(now)
        stage.lights((now - TRACK.first_beat) / BEAT, if g.over then 5 else mult_of(g.streak))
        if clock() >= next_check then
            next_check = clock() + 0.25
            keep_quiet()
            local mult = mult_of(g.streak)
            real.crowd(if now < show_now.down_until then 0.38 elseif g.over then 1 else 0.48 + 0.10 * mult)
            if g.over and not over_seen then
                real.cheer(3, 1)
            elseif g.streak // 50 > streak_seen then
                real.cheer(1 + g.streak // 50 % 2, 0.9)
            elseif mult >= 3 and clock() - (real.cheered or 0) > 17 + g.first % 9 then -- now and then, when it goes well
                real.cheer(1, 0.7)
            end
            over_seen, streak_seen = g.over, g.streak // 50
            if g.rival == nil then
                g.rival = real.meters.read(vise.storage.get("run_" .. SONG_ID .. "_" .. LEVEL.id)) or false
            end
            real.meters.keep(g, now / TRACK.length)
            local stars = stars_of(g.score)
            if stars > g.stars then
                g.stars, g.star_at = stars, clock()
                real.meters.cheer(g, if stars == 1 then tr("FIRST STAR") else stars .. tr(" STARS"))
                real.cheer(1, 0.8)
            end
            looks += 1
            for _, a in ipairs(actors) do -- an instrument without somebody to be seen behind it would float
                if a.role == "partner" and stage.named.bass and not real.in_sight(a.h) then
                    say("whoever has the bass cannot be seen: the bass goes")
                    stage.put_away("bass")
                end
            end
            if looks % 4 == 0 and #requests == 0 then -- somebody may have walked in, or come into being
                clear_stage()
            end
            local why = dancers_trouble()
            if why then
                show(why .. tr(", so the song stopped."))
                return
            end
        end
        perf.tick_ms += (clock() - t0) * 1000
        vise.wait(0)
        local t = clock()
        table.insert(perf.tick_gaps, (t - last) * 1000)
        last = t
    end
    if not ended then
        say(string.format("stopped after %d of %d notes: hit %d, missed %d so far", g.first - 1, #TRACK.notes, g.counts.PERFECT + g.counts.GREAT + g.counts.GOOD, g.counts.MISS))
        if wanted ~= "pick" then
            say("Stopped.")
        end
        return
    end

    -- The results
    if real.glow_known then
        vise.storage.set("glow_known", 1)
    end
    local share = g.score / BEST_SCORE
    local key = SONG_ID .. "_" .. LEVEL.id
    local record = tonumber(vise.storage.get("best_" .. key)) or 0
    local score = math.floor(g.score + 0.5)
    local hits = g.counts.PERFECT + g.counts.GREAT + g.counts.GOOD
    if score > record and not watching then
        vise.storage.set("best_" .. key, score)
        vise.storage.set("stars_" .. key, stars_of(g.score))
        vise.storage.set("run_" .. key, real.meters.write(g))
        new_score = SONG_ID
    end
    results = {
        at = clock(),
        score = score,
        stars = stars_of(g.score),
        record = record,
        is_record = score > record,
        counts = g.counts,
        best = g.best,
        hits = hits,
        full = g.counts.MISS == 0,
        accuracy = real.meters.accuracy(g.counts) or 0,
        overs = g.overs,
        level = LEVEL.name,
        title = TRACK.title,
    }
    ui.mode = if watching then "bow" else "results"
    local late, late_spread = stats(g.errors)
    results.timing = if math.abs(late) < 5 then tr("On the beat") else string.format("%.0f ms %s", math.abs(late), if late < 0 then tr("early") else tr("late"))
    say(string.format("score %d (%.0f%% of the best possible), %d stars, hit %d of %d, best streak %d", score, share * 100,
        results.stars, hits, #TRACK.notes, g.best))
    say(string.format("perfect %d, great %d, good %d, missed %d; %d overdrives; hits %+.0f ms from the beat, spread %.0f ms", g.counts.PERFECT,
        g.counts.GREAT, g.counts.GOOD, g.counts.MISS, g.overs, late, late_spread))
    if g.slips or (LAYOUTS[layout].guitar and real.strum) then
        say(string.format("guitar: %d wrong strums", g.slips or 0))
    end
    local step, uneven = stats(perf.moves)
    local tick = stats(perf.tick_gaps)
    say(string.format("game frame %.1f ms, %.1f pictures each, notes move %.1f ms a picture, uneven by %.1f", tick,
        perf.pictures / math.max(1, #perf.tick_gaps), step, uneven))
    say(string.format("script %.2f ms a game frame, drawing %.2f ms a picture", perf.tick_ms / math.max(1, #perf.tick_gaps),
        perf.draw_ms / math.max(1, perf.pictures)))
    say(string.format("%d lines of talk cut short", chatter))
    say(if #pose.trouble == 0 then "no trouble with the movements" else "movements: " .. table.concat(pose.trouble, "; "))
    vise.storage.set("input_ms", offsets.input)
    say(string.format("your timing is now %+.0f ms; %d camera cuts; %d people came; %d cheer, %d clap instead", offsets.input, shot.cuts, crowd_count.came, cheering.yes, cheering.no))
    local good = results.stars >= 3
    real.cut_move(if good then "win" else "lose", "wide")
    real.faces.all(real.players(), if good then "win" else "lose", 9)
    curtain(false)
    stage.pyro(good)
    if watching then
        results = nil
    end
    local bow = clock()
    real.crowd(if good then 1 else 0.5)
    real.cheer(if good then 3 else 1, 1)
    while clock() < bow + 7.5 and not stop_asked do
        if clock() > bow + 2.5 then
            cut_to_name("wide")
        end
        send({ cmd = "poll" })
        if good and clock() - real.cheered > 3.2 then
            real.cheer(2, 0.8)
        end
        stage.lights((clock() - bow) / BEAT, if good then 5 else 1)
        vise.wait(0)
    end
end

-- ---------------------------------------------------------------------------
-- Ticks
-- ---------------------------------------------------------------------------

local menu = { at = 1, group = 1, top = 1, go = false, tour = false, best = {} :: { [string]: { [string]: { number } } }, moved = 0.0 }
-- The left side of the menu: the tour, your favorites, then every station with its songs
type Group = { name: string, songs: { number }, at: number, tour: boolean? }
local GROUPS: { Group } = { { name = "Stages", songs = {}, at = 1, tour = true }, { name = "Favorites", songs = {}, at = 1 } }
local FAVORITES = GROUPS[2]
do
    for i, s in ipairs(SONGS) do
        local name = s.station or "Songs"
        if #GROUPS == 2 or GROUPS[#GROUPS].name ~= name then
            table.insert(GROUPS, { name = name, songs = {}, at = 1 })
        end
        table.insert(GROUPS[#GROUPS].songs, i)
    end
end
local favorite: { [string]: boolean } = {}
for id in string.gmatch(tostring(vise.storage.get("favorites") or ""), "[%w_]+") do
    favorite[id] = true
end
local function list_favorites()
    FAVORITES.songs = {}
    for i, s in ipairs(SONGS) do
        if favorite[s.id] and real.usable(i) then
            table.insert(FAVORITES.songs, i)
        end
    end
    FAVORITES.at = math.clamp(FAVORITES.at, 1, math.max(1, #FAVORITES.songs))
end
list_favorites()

-- Songs with a taste of each, difficulty, controller layout. Plays the chosen one when asked to.
local function open_menu()
    if not real.hello() then
        show(tr("festival.asi did not answer. Install Open Mic again."))
        return
    end
    take_control(true) -- the arrows and the D-pad belong to the menu now
    menu.go = false
    if new_score then
        menu.best[new_score], new_score = nil, nil
    end
    local level = 2
    for i, l in ipairs(LEVELS) do
        level = if l == LEVEL then i else level
    end
    menu.tour, real.go = false, false
    real.read()
    for i, k in ipairs(real.kept) do
        real.at = if real.near and real.near.i == k.i then i else real.at
    end
    local here = GROUPS[menu.group].songs[GROUPS[menu.group].at]
    if not here or SONGS[here].id ~= SONG_ID then -- open at the song that was played last
        for g = 3, #GROUPS do
            for k, i in ipairs(GROUPS[g].songs) do
                if SONGS[i].id == SONG_ID then
                    menu.group, GROUPS[g].at = g, k
                end
            end
        end
    end
    menu.at = GROUPS[menu.group].songs[GROUPS[menu.group].at] or 1
    local unread = 0 -- the scores are read a song at a time: all at once would hold the game up
    local function read_scores()
        for _ = 1, #SONGS do
            unread = unread % #SONGS + 1
            local s = SONGS[unread]
            if not menu.best[s.id] then
                local got = {}
                for _, l in ipairs(LEVELS) do
                    local key = s.id .. "_" .. l.id
                    got[l.id] = { tonumber(vise.storage.get("best_" .. key)) or 0, tonumber(vise.storage.get("stars_" .. key)) or 0 }
                end
                menu.best[s.id] = got
                return
            end
        end
    end
    unread = menu.at - 1
    local input = vise.input
    local held = { way = 0, since = 0.0, next = 0.0 } -- Up or Down kept down: on through the list, faster than one at a time
    local function steps(): number
        local down = (if input.is_down("DOWN") or input.pad_is_down("DPAD_DOWN") then 1 else 0) - (if input.is_down("UP") or input.pad_is_down("DPAD_UP") then 1 else 0)
        local t = clock()
        if down ~= held.way then
            held.way, held.since, held.next = down, t, t + 0.40
            return 0
        elseif down ~= 0 and t >= held.next then
            held.next = t + (if t - held.since > 1.5 then 0.04 else 0.08)
            return down
        end
        return 0
    end
    local function any(key: string, button: string): boolean
        local a, b = input.just_pressed(key), input.pad_just_pressed(button) -- ask for both every time
        return a or b
    end
    send({ cmd = "volume", v = VOLUME * 0.7 })
    local changed, tried, playing_since = clock(), "", nil :: number?
    watch_pause()
    while not stop_asked and not menu.go do
        if paused() then -- the game's own menu is open: ours waits, and is quiet
            send({ cmd = "stop" })
            ui.mode = "paused"
            repeat
                vise.wait(0)
            until not paused() or stop_asked
            vise.wait(150)
            ui.mode, changed, playing_since = "menu", clock(), nil
            continue
        end
        read_scores()
        local by = (if any("DOWN", "DPAD_DOWN") then 1 else 0) - (if any("UP", "DPAD_UP") then 1 else 0)
        local more = steps()
        by = if by ~= 0 then by else more
        local harder = (if any("RIGHT", "DPAD_RIGHT") then 1 else 0) - (if any("LEFT", "DPAD_LEFT") then 1 else 0)
        local jump = (if any("E", "R1") then 1 else 0) - (if any("Q", "L1") then 1 else 0)
        if any("TAB", "SQUARE") then
            layout = layout % #LAYOUTS + 1
            vise.storage.set("buttons_name", LAYOUTS[layout].name)
        end
        local group = GROUPS[menu.group]
        if any("ENTER", "CROSS") then
            if group.tour then
                menu.tour = real.at > #real.kept or #real.kept == 0
                real.go = not menu.tour
                break
            elseif #group.songs > 0 then
                menu.go = true
            end
        end
        if any("F", "TRIANGLE") and #group.songs > 0 then
            local id = SONGS[menu.at].id
            favorite[id] = if favorite[id] then nil else true
            local ids = {}
            for one in pairs(favorite) do
                table.insert(ids, one)
            end
            table.sort(ids)
            vise.storage.set("favorites", table.concat(ids, " "))
            list_favorites()
            if group == FAVORITES then
                by, more = 0, 0
                menu.at = FAVORITES.songs[FAVORITES.at] or menu.at
                changed, tried, playing_since = clock(), "", nil
                send({ cmd = "stop" })
            end
        end
        if input.pad_just_pressed("CIRCLE") then
            break
        end
        if by ~= 0 or harder ~= 0 or jump ~= 0 then
            level = (level - 1 + harder) % #LEVELS + 1
            LEVEL = LEVELS[level]
            if jump ~= 0 then
                menu.group = (menu.group - 1 + jump) % #GROUPS + 1
                menu.top = 1
            elseif group.tour and by ~= 0 and #real.kept > 0 then
                real.at = (real.at - 1 + by) % (#real.kept + (if real.left > 0 then 1 else 0)) + 1
            elseif by ~= 0 and #group.songs > 0 then
                group.at = (group.at - 1 + by) % #group.songs + 1
            end
            group = GROUPS[menu.group]
            menu.at = group.songs[group.at] or menu.at
            if by ~= 0 or jump ~= 0 then
                send({ cmd = "stop" })
                changed, tried, playing_since = clock(), "", nil
            else
                use_song(SONGS[menu.at].id, LEVEL.id)
            end
        end
        -- Its notes are read only once you stop on it: running through the list would read every one on the way
        if #group.songs > 0 and (menu.go or clock() - changed > 0.15) and SONGS[menu.at].id ~= SONG_ID then
            use_song(SONGS[menu.at].id, LEVEL.id)
        end
        -- The song itself, from its loudest part, a moment after you stop on it
        send({ cmd = "poll", bands = true })
        local s, from = engine.state, TRACK.preview or TRACK.first_beat
        if #group.songs > 0 and SONGS[menu.at].id == SONG_ID and clock() - changed > 0.35 and s.load ~= "loading" then
            if s.path ~= SONG or s.load ~= "ready" then
                if tried ~= SONG then
                    tried = SONG
                    send({ cmd = "load", path = SONG })
                end
            elseif not playing_since or s.held or (s.playing and s.pos > from + 32 * BEAT) or (not s.playing and clock() - playing_since > 1) then
                send({ cmd = "play", from = from })
                playing_since = clock()
            end
        end
        vise.wait(0)
    end
    send({ cmd = "stop" })
    vise.storage.set("song", SONG_ID)
    vise.storage.set("level", LEVEL.id)
    if menu.tour and not stop_asked then
        wanted = "tour"
    elseif real.go and not stop_asked then
        wanted = "go"
    elseif menu.go and not stop_asked then
        if SONGS[menu.at].id ~= SONG_ID then
            use_song(SONGS[menu.at].id, LEVEL.id)
        end
        wanted = "9"
    end
end

-- ---------------------------------------------------------------------------
-- The tour: takes you to every place on the map where band gear stands. You say which are good stages, and where on
-- them the singer stands. What you keep gets an icon on the map.
-- ---------------------------------------------------------------------------

local tour = { on = false, at = 0, answer = nil :: string?, back = nil :: any, note = "", kept = 0 }
local icons: { [number]: number } = {}
local icons_work = not kero -- Kerosene adds its own map markers
local function icon(i: number)
    local x, y, z = string.match(tostring(real.stage_at(i) or ""), "^(%-?[%d%.]+) (%-?[%d%.]+) (%-?[%d%.]+)")
    if not x or not icons_work then
        return
    end
    local ok, UI = pcall(require, "game_ui")
    if not ok or type(UI) ~= "table" or not UI.blip then
        icons_work = false
        say("no icons on the map: " .. tostring(UI))
        return
    end
    real.want_icon = real.want_icon or {}
    real.want_icon[i] = { x = tonumber(x), y = tonumber(y), z = tonumber(z) }
    if real.style == nil then -- our own picture: a microphone. Where that cannot be had, the plain icon
        real.style = false
        local okm, sprite, why = pcall(function(): (any, any)
            return UI.map.sprite("open_mic", { image = "festival/ui/icon.png", shape = "rounded", fit = "cover", rim = 5, rim_color = 0xA1B4EB }) -- the plate of the game's own activities: blue, a lighter edge, a thin dark line
        end)
        if okm and sprite then
            -- a line of its own in the list beside the big map: choosing it shows the stages only
            local okr, row, whyr = pcall(UI.map.row, "open_mic", { label = "Open Mic", image = "festival/ui/mic.png", glyph = true })
            local category = if okr and row then row else nil
            say(if category then "the big map's list has a line for the stages" else "no line of our own in the map's list: " .. tostring(if okr then whyr else row))
            local oks, style, why2 = pcall(function(): (any, any)
                -- a child of BLIP_STYLE_ACTIVITY, the style of the game's own things to do
                return UI.map.style("open_mic", { parent = 0xC277C3A0, sprite = sprite, sprite_color = 0xFFFFFF, scale = 1.4, category = category })
            end)
            real.style, why = if oks and style then style else false, if oks then why2 else style
        end
        say(if real.style then "map icon: our own microphone" else "map icon: the plain one (" .. tostring(if okm then why else sprite) .. ")")
    end
end
-- One icon on or off the map
function real.put_icon(i: number, on: boolean)
    local ok, UI = pcall(require, "game_ui")
    if not ok or not icons_work then
        return
    elseif not on then
        if icons[i] and pcall(UI.remove_blip, icons[i]) then
            icons[i] = nil
        end
        return
    end
    local at = real.want_icon[i]
    local okb, id, why = pcall(UI.blip, { coords = at, text = "Open Mic: " .. PLACES[i].name, style = real.style or nil })
    if not (okb and id) then -- not every build can put its own words on the map: then an icon without a name
        say("an icon with a name did not work: " .. tostring(if okb then why else id))
        okb, id, why = pcall(UI.blip, { coords = at, style = real.style or nil })
    end
    if okb and id then
        icons[i] = id
        if real.short ~= false then -- BLIP_MODIFIER_SHORT_RANGE: on the big map always, on the small one only when near
            local okm, did = call("MAP::BLIP_ADD_MODIFIER", "i32,u32->b", id, 0x52521B55)
            if real.short == nil then
                real.short = okm and did == true
                say(if real.short then "the icons are short range: all of them stay on the big map" else "no short range for the icons: far ones come when the map opens")
            end
        end
    end
    real.told = real.told or {}
    if not real.told[i] then
        real.told[i] = true
        say(string.format("icon on the map for %s: %s", PLACES[i].name, if okb and id then "made" else "no (" .. tostring(if okb then why else id) .. ")"))
    end
end
-- The big map shows every stage, the small one only those near you. The game has no switch for that which we know of, so
-- the far ones are put on the map when the game's menu opens (or its button goes down), and taken off afterwards.
real.map_until, real.icon_look = 0.0, 0.0
function real.icons()
    if not real.want_icon then
        return
    end
    local t, input = clock(), vise.input
    local okf, flag = call("MISC::_GET_PAUSE_STATE_FLAGS", "->i32")
    local open = okf and type(flag) == "number" and flag ~= 0 and real.flag_was_zero
    real.flag_was_zero = real.flag_was_zero or (okf and flag == 0)
    for _, b in ipairs({ "START", "TOUCHPAD" }) do
        open = input.pad_is_down(b) or open
    end
    for _, k in ipairs({ "ESC", "P", "M" }) do
        open = input.is_down(k) or open
    end
    if open then
        real.icon_look = if real.map_until < t then 0 else real.icon_look
        real.map_until = t + 1.5
    end
    if t < real.icon_look then
        return
    end
    real.icon_look = t + 1
    local ok, me = call("PLAYER::PLAYER_PED_ID", "->h")
    local x, y = nil, 0
    if ok then
        x, y = coords(me)
    end
    for i, p in pairs(real.want_icon) do
        local on = real.short ~= false or t < real.map_until or (x ~= nil and (p.x - x) ^ 2 + (p.y - y) ^ 2 < (if icons[i] then 220 else 200) ^ 2)
        if on ~= (icons[i] ~= nil) then
            real.put_icon(i, on)
        end
    end
end
local icons_done = false
vise.on_tick(function() -- the icons of the stages you kept before; once
    if icons_done then
        return
    end
    icons_done = true
    vise.wait(3000)
    for i = 1, #PLACES do
        if real.stage_at(i) and not PLACES[i].closed then
            pcall(icon, i)
            vise.wait(100)
        end
    end
end)

-- Walking up to one of your stages: the game's own prompt
local native = require("festival_native").new(say, call)
real.beside_prompt = {}
for name in string.gmatch("JUMP DIVE MELEE_ATTACK MELEE_ATTACK_LIGHT MELEE_ATTACK_HEAVY MELEE_GRAPPLE MELEE_GRAPPLE_ATTACK MELEE_BLOCK", "%S+") do
    table.insert(real.beside_prompt, joaat("INPUT_" .. name))
end
table.insert(real.beside_prompt, 0xB2F377E8) -- the kit's number for melee
-- As at the game's own things to do: hold L2 (or the right mouse button) and look at it, then the prompt comes. Merely
-- standing near a stage gives no prompt, so the button stays free for the bar beside it.
real.AIM = joaat("INPUT_AIM")
function real.focusing(): boolean
    local ok, r = call("PAD::IS_CONTROL_PRESSED", "i32,u32->b", 0, real.AIM)
    return (ok and r == true) or vise.input.pad_is_down("L2")
end
-- How far from the middle of the view that point is, sideways, and how far away; nil: behind you, or far up or down
function real.off_view(x: number, y: number, z: number, from: any): (number?, number)
    local okc, cx, cy, cz = call("CAMERA::GET_GAMEPLAY_CAM_COORD", "->v3")
    local okr, pitch, _, yaw = call("CAMERA::GET_GAMEPLAY_CAM_ROT", "i32->v3", 2) -- radians
    if not okc or not okr or type(cx) ~= "number" or type(yaw) ~= "number" then
        return nil, 0
    end
    local dx, dy = x - cx, y - cy
    local far = math.sqrt(dx * dx + dy * dy)
    local ahead, side = -math.sin(yaw) * dx + math.cos(yaw) * dy, math.cos(yaw) * dx + math.sin(yaw) * dy
    -- The camera stands behind you: what is between it and your back is not what you look at
    local before = -math.sin(yaw) * (x - from.x) + math.cos(yaw) * (y - from.y)
    if ahead <= 0 or before < -0.35 or math.abs(math.atan2(z - cz, far) - pitch) > 0.7 then
        return nil, far
    end
    return math.abs(math.atan2(side, ahead)), far
end
-- Do you look at the stage, and not at somebody in front of it?
-- wide: only roughly, which is enough for the camera to turn there
function real.looks_at(me: string, k: any, already: boolean, wide: boolean?): boolean
    local x, y, z = coords(me)
    if not x then
        return false
    end
    local here = { x = x, y = y }
    local off, far = real.off_view(k.x, k.y, k.z + 1.2, here)
    local p = PLACES[k.i]
    if p and p.lx then -- the gear that stands there counts as well
        local off2, far2 = real.off_view(p.lx, p.ly, p.z + 1.0, here)
        if off2 and far2 < 12 and (not off or off2 < off) then
            off, far = off2, far2
        end
    end
    if not off or off > (if wide then 0.55 elseif already then 0.42 else 0.28) + math.atan2(0.6, math.max(0.6, far)) then
        return false
    end
    if clock() > (real.people_at or 0) then -- a few times a second is enough
        real.people_at, real.somebody = clock() + 0.25, false
        local ok, count = call("VISE::_POOL_SNAPSHOT", "i32->i32", 0)
        for i = 0, math.min(if ok and type(count) == "number" then count else 0, 200) - 1 do
            local okh, h = call("VISE::_POOL_SNAPSHOT_AT", "i32,i32->h", 0, i)
            if okh and h ~= me and exists(h) then
                local hx, hy, hz = coords(h)
                if hx and (hx - x) ^ 2 + (hy - y) ^ 2 < 25 and math.abs(hz - z) < 2 then
                    local theirs, near = real.off_view(hx, hy, hz + 0.5, here)
                    if theirs and theirs < math.max(off, 0.12) and near < far + 0.5 then
                        real.somebody = true
                    end
                end
            end
        end
    end
    return not real.somebody
end
-- Holding something, a drink for instance: the game has more than one word for it, so several are asked.
function real.hand_full(me: string): boolean
    local using, item = yes("PED::_IS_PED_USING_HAND_ITEM", me), yes("TASK::IS_PED_RUNNING_TASK_ITEM_INTERACTION", me)
    local okc, thing = call("PED::_GET_FIRST_ENTITY_PED_IS_CARRYING", "h->h", me)
    local carries = okc and exists(thing)
    local signs = string.format("hand item %s, item in use %s, carrying %s", tostring(using), tostring(item), tostring(carries))
    if signs ~= real.hand_signs then
        real.hand_signs = signs
        say("your hands at the prompt: " .. signs)
    end
    return using or item or carries
end
real.glow_known = vise.storage.get("glow_known") ~= nil
real.focus = require("festival_focus").new({ call = call, coords = coords, say = say, joaat = joaat, rect = vise.ui.draw_rect, image = vise.ui.draw_image })
local function look_around()
    if (ui.mode == "off" or ui.mode == "results") and #real.kept > 0 then
        local ok, me = call("PLAYER::PLAYER_PED_ID", "->h")
        local x, y, z
        if ok and exists(me) and not trouble_of(me, false) then
            x, y, z = coords(me)
        end
        local k = if x then real.here(x, y, z) else nil
        real.close = x ~= nil and real.here(x, y, z, if real.close then 6.5 else 5) ~= nil
        if (k and k.i) ~= (real.near and real.near.i) then
            real.near, real.since = k, clock()
        end
    end
end
vise.on_tick(function()
    local next_look = 0.0
    while true do
        if clock() >= next_look then
            next_look = clock() + 0.4
            look_around()
        end
        if ui.mode == "results" and not real.busy and clock() > ui.note_until then
            ui.mode = "off"
        end
        if kero then
            local command = kero.tick(ui.mode, real.kept, paused)
            if command == "stop" or not kero.connected() then
                wanted = nil
                if real.busy then stop_asked = true end
            elseif command == "open" and not real.busy and not wanted then
                wanted = "pick"
            end
        end
        local free = not real.busy and not wanted and (ui.mode == "off" or ui.mode == "results") and real.near ~= nil and real.close
        local want, hand = false, false
        local near = (not kero or kero.connected()) and not real.busy and not wanted and (ui.mode == "off" or ui.mode == "results") and real.near ~= nil and not paused()
        local okp, me = call("PLAYER::PLAYER_PED_ID", "->h")
        local holding = okp and real.focusing()
        if free and near then
            if holding and real.looks_at(me, real.near, real.prompted == true) then
                want, hand = true, real.hand_full(me)
                local okv, v = call("ENTITY::GET_ENTITY_SPEED", "h->f32", me)
                native.still = not okv or type(v) ~= "number" or v < 1.2 -- on the run Cross is the sprint
            end
        end
        real.prompted = want
        real.focus.tick(if okp then me else nil, real.near, near, holding, want, function()
            real.people_at = 0 -- who stands there now, not a moment ago
            return real.looks_at(me, real.near, false, true)
        end)
        if native.prompt(want, hand) and not wanted then
            wanted = "pick"
            take_control(true) -- at once: the same press must not also be a jump or a kick
        end
        if native.up or wanted == "pick" then -- the prompt's button does nothing else while the prompt is there
            for _, h in ipairs(real.beside_prompt) do
                call("PAD::DISABLE_CONTROL_ACTION", "i32,u32,b->", 0, h, true)
            end
        end
        real.icons()
        vise.wait(0)
    end
end)

-- Puts you down there once the world around it has come. False when there is no ground to stand on.
local function go_to(me: string, p: any): boolean
    curtain(true)
    vise.wait(450)
    call("ENTITY::FREEZE_ENTITY_POSITION", "h,b->", me, true)
    local dx, dy = p.lx - p.x, p.ly - p.y
    local heading = math.atan2(-dx, dy)
    put(me, p.x, p.y, p.z + 1.5, heading)
    local t0 = clock()
    local spots = { { p.x, p.y }, { p.x + dx * 0.4, p.y + dy * 0.4 }, { p.x - dy * 0.5, p.y + dx * 0.5 }, { p.x + dy * 0.5, p.y - dx * 0.5 }, { p.lx, p.ly } }
    while clock() - t0 < 14 and not stop_asked do
        call("STREAMING::REQUEST_COLLISION_AT_COORD", "v3->", p.x, p.y, p.z)
        vise.wait(100)
        local ok, here = call("ENTITY::HAS_COLLISION_LOADED_AROUND_ENTITY", "h->b", me)
        if clock() - t0 > 2.5 and ((ok and here == true) or clock() - t0 > 8) then
            for _, s in ipairs(spots) do
                local g = ground(s[1], s[2], p.z + 1.5)
                -- near the gear's own height at first; later any floor will do, so that you can at least look
                if g and math.abs(g - p.z) < (if clock() - t0 < 6 then 2.5 else 25) then
                    put(me, s[1], s[2], g + 1.0, heading)
                    call("ENTITY::FREEZE_ENTITY_POSITION", "h,b->", me, false)
                    vise.wait(700)
                    local _, _, z = coords(me)
                    if z and z > g - 1.5 and not yes("PED::IS_PED_FALLING", me) then
                        say(string.format("tour: %s after %.1f s, ground %+.1f m from the gear", p.name, clock() - t0, g - p.z))
                        curtain(false)
                        return true
                    end
                    call("ENTITY::FREEZE_ENTITY_POSITION", "h,b->", me, true)
                    put(me, p.x, p.y, p.z + 1.5, heading)
                end
            end
        end
    end
    say("tour: no ground at " .. p.name)
    return false
end

-- What the next version needs to know about a stage: how level it is, and what is in the way
local function survey(i: number, me: string): boolean
    local x, y, z = coords(me)
    local okf, fx, fy = call("ENTITY::GET_ENTITY_FORWARD_VECTOR", "h->v3", me)
    if not x or not okf or type(fx) ~= "number" then
        return false
    end
    local l = math.max(0.01, math.sqrt(fx * fx + fy * fy))
    fx, fy = fx / l, fy / l
    local under = ground(x, y, z)
    vise.storage.set("stage_" .. i, string.format("%.2f %.2f %.2f %.4f %.4f", x, y, under or z - 1, fx, fy))
    say(string.format("KEPT stage %d %s: at %.2f %.2f %.2f, facing %.3f %.3f, %.2f m over the ground", i, PLACES[i].name, x, y, z, fx, fy, if under then z - under else 9))
    for f = -8, 12, 2 do -- towards the crowd is +
        local row = {}
        for r = -8, 8, 2 do
            local px, py = x + fy * r + fx * f, y - fx * r + fy * f
            local g = ground(px, py, z)
            local ok, clear = call("ENTITY::HAS_ENTITY_CLEAR_LOS_TO_COORD", "h,v3,b,b->b", me, px, py, (g or z - 1) + 1.2, false, false)
            table.insert(row, (if g then string.format("%.2f", g - (under or z - 1)) else "none") .. (if ok and clear == true then "" else "x"))
        end
        say(string.format("survey %d f%+d: %s", i, f, table.concat(row, " ")))
        vise.wait(0)
    end
    return true
end

local function take_tour()
    local ok, me = call("PLAYER::PLAYER_PED_ID", "->h")
    local why = if ok and exists(me) then trouble_of(me, true) else "not there"
    if why then
        show("The tour cannot start: you are " .. why .. ".")
        return
    end
    local okm, mission = pcall(vise.gameui.mission_flag)
    if okm and mission == true then
        show("You are on a mission. Try the tour again in free roam.")
        return
    end
    local x, y, z = coords(me)
    local _, facing = call("ENTITY::GET_ENTITY_HEADING", "h->f32", me)
    tour.back, tour.on, tour.kept = { me = me, x = x, y = y, z = z, heading = facing }, true, 0
    local open = {} -- not seen yet, or the tour could not show them
    for i = 1, #PLACES do
        local v = real.stage_at(i)
        if (not v or v == "no ground") and not PLACES[i].closed then
            table.insert(open, i)
        end
    end
    if #open == 0 then -- seen them all: from the start again
        for i = 1, #PLACES do
            if not PLACES[i].closed then
                table.insert(open, i)
            end
        end
    end
    say("tour: places to see: " .. table.concat(open, " "))
    for _, i in ipairs(open) do
        tour.at, tour.answer, tour.note = i, nil, "Going there..."
        if stop_asked then
            break
        end
        if not go_to(me, PLACES[i]) then
            if stop_asked then
                break
            end
            vise.storage.set("stage_" .. i, "no ground")
            continue
        end
        tour.note = ""
        while not tour.answer and not stop_asked do
            vise.wait(0)
            if yes("ENTITY::IS_ENTITY_DEAD", me) or not exists(me) then
                say("tour: you died at " .. PLACES[i].name)
                tour.back = nil -- the game takes you elsewhere
                return
            end
        end
        if tour.answer == "keep" then
            if survey(i, me) then
                tour.kept += 1
                real.read()
                tour.note = "Kept"
                pcall(icon, i)
                vise.wait(700)
            end
        elseif tour.answer == "skip" then
            vise.storage.set("stage_" .. i, "no")
            say("tour: skipped " .. PLACES[i].name)
        end
    end
    local left = 0
    for i = 1, #PLACES do
        local v = real.stage_at(i)
        left += if (v and v ~= "no ground") or PLACES[i].closed then 0 else 1
    end
    show(string.format("The tour is over: %d kept this time, %d places not seen yet.", tour.kept, left))
end
-- From the menu: to one of your stages
local function go_to_stage()
    local ok, me = call("PLAYER::PLAYER_PED_ID", "->h")
    local why = if ok and exists(me) then trouble_of(me, true) else "not there"
    local okm, mission = pcall(vise.gameui.mission_flag)
    why = if not why and okm and mission == true then "on a mission" else why
    local k = real.kept[real.at]
    if why or not k then
        show("You cannot go there now: you are " .. (why or "nowhere") .. ".")
        return
    end
    local x, y, z = coords(me)
    local _, facing = call("ENTITY::GET_ENTITY_HEADING", "h->f32", me)
    ui.travel = k.name
    real.screens.begin()
    real.now(0.8, "")
    tour.back = { me = me, x = x, y = y, z = z, heading = facing }
    if go_to(me, { name = k.name, x = k.x, y = k.y, z = k.z, lx = k.x + k.fx, ly = k.y + k.fy }) then
        tour.back = nil
        real.near, real.since = k, clock()
    else
        show("The way to " .. k.name .. " did not work. You are back where you were.")
        tour.on = true -- takes you back
    end
end
local function tour_home() -- whatever happened, back to where you were
    local b = tour.back
    tour.back, tour.on = nil, false
    if not b or not exists(b.me) then
        return
    end
    curtain(true)
    vise.wait(450)
    local ok, r = call("PED::IS_PED_IN_ANY_VEHICLE", "h,b,b,b->b", b.me, false, false, false)
    if ok and r == true then
        call("TASK::CLEAR_PED_TASKS_IMMEDIATELY", "h,b,b->", b.me, false, false)
    end
    call("ENTITY::FREEZE_ENTITY_POSITION", "h,b->", b.me, true)
    put(b.me, b.x, b.y, b.z, b.heading)
    local t0 = clock()
    repeat
        call("STREAMING::REQUEST_COLLISION_AT_COORD", "v3->", b.x, b.y, b.z)
        vise.wait(100)
        local okc, here = call("ENTITY::HAS_COLLISION_LOADED_AROUND_ENTITY", "h->b", b.me)
    until (clock() - t0 > 2 and okc and here == true and ground(b.x, b.y, b.z)) or clock() - t0 > 12
    call("ENTITY::FREEZE_ENTITY_POSITION", "h,b->", b.me, false)
    curtain(false)
end

-- The songs in the game's own look, from the prompt at a stage
-- The scores of a song, read once. Only on a tick.
function real.scores(id: string): any
    local got = menu.best[id]
    if not got then
        got = {}
        for _, l in ipairs(LEVELS) do
            local key = id .. "_" .. l.id
            got[l.id] = { tonumber(vise.storage.get("best_" .. key)) or 0, tonumber(vise.storage.get("stars_" .. key)) or 0 }
        end
        menu.best[id] = got
    end
    return got
end
-- The songs played last, the newest first
real.recent = { name = "Recent", songs = {}, at = 1, mixed = true, empty = "Nothing played yet", how = "The songs you play come here." }
function real.remember(id: string?)
    local ids = {}
    for one in string.gmatch((id or "") .. " " .. tostring(vise.storage.get("recent") or ""), "[%w_]+") do
        if not table.find(ids, one) and #ids < 24 then
            table.insert(ids, one)
        end
    end
    if id then
        vise.storage.set("recent", table.concat(ids, " "))
    end
    real.recent.songs, real.recent.at = {}, 1
    for _, one in ipairs(ids) do
        for i, s in ipairs(SONGS) do
            if s.id == one and real.usable(i) then
                table.insert(real.recent.songs, i)
            end
        end
    end
end
real.remember()
real.look = require("festival_look")
real.look.start({ rect = vise.ui.draw_rect, image = vise.ui.draw_image, plain = function(...) real.plain(...) end })
function real.station(name: string): string
    if name == "Score" and kero and kero.chinese then return "游戏配乐" end
    return tr(name)
end
real.page = require("festival_song_page").new({
    station = real.station,
    rect = vise.ui.draw_rect, image = vise.ui.draw_image, songs = SONGS, levels = LEVELS, favorite = favorite,
    text = function(...) real.text(...) end,
    plain = function(...) real.plain(...) end,
    about = function() return real.radio_note() end,
    commas = function(n: number) return real.commas(n) end,
    best = function(id: string) return menu.best[id] end,
    live = function() -- the song that sounds now
        local pos = song_now()
        return { id = SONG_ID, pos = pos, first = TRACK.first_beat, beat = BEAT, notes = #TRACK.notes, bands = engine.state and engine.state.bands,
            failed = engine.state and engine.state.load == "error" and engine.state.path == SONG }
    end,
})
function real.screen_buttons(pad: boolean): { string }
    if LAYOUTS[layout].guitar then
        return { "G", "R", "Y", "B", "O" }
    end
    local out = {}
    for i, one in ipairs(LAYOUTS[layout].pads) do
        out[i] = string.match(one, "^[^|]+") :: string
    end
    return out
end
real.screens = require("festival_screens").new({
    rect = vise.ui.draw_rect, image = vise.ui.draw_image, page = real.page, lanes = LANE_RGB, over = OVER_RGB, colours = real.lane_rgb,
    text = function(...) real.text(...) end,
    plain = function(...) real.plain(...) end,
    now = function() -- for the menu in the middle of a song
        local at, g = real.break_at or 0, real.game()
        local name, by = string.match(TRACK.title, "^(.-) %- (.+)$")
        local rows = { { tr("Difficulty"), tr(LEVEL.name) }, { tr("Time"), real.meters.time(at) .. " / " .. real.meters.time(TRACK.length) } }
        if LEVEL.id ~= "watch" then
            table.insert(rows, 2, { tr("Score"), real.commas(math.floor(g.score + 0.5)) })
        end
        return { title = name or TRACK.title, by = by or "", share = math.clamp(at / TRACK.length, 0, 1), rows = rows }
    end,
    loading = function()
        local name, by = string.match(TRACK.title, "^(.-) %- (.+)$")
        local i = table.find(LEVELS, LEVEL) or 2
        return { travel = ui.travel, place = real.near and real.near.name, station = if TRACK.where == "" then tr("Practice") else real.station((string.gsub(TRACK.where, ": $", ""))),
            title = name or TRACK.title, by = by or "", level = tr(LEVEL.name), level_rgb = if i <= 4 then LANE_RGB[({ 4, 1, 3, 2 })[i]] else { 0.8, 0.78, 0.92 },
            notes = if LEVEL.id ~= "watch" then tostring(#TRACK.notes) else nil,
            progress = real.step[1], step = if ui.travel then "" else real.step[2] }
    end,
    buttons = function(pad: boolean): { string }
        return if pad then real.screen_buttons(true) else KEY_SETS[key_set].keys
    end,
    set = {
        info = function()
            return { crowd = real.loud, music = real.music, pad = { name = LAYOUTS[layout].say or LAYOUTS[layout].name, list = real.screen_buttons(true),
                    guitar = LAYOUTS[layout].guitar == true }, strum = real.strum,
                keys = { name = KEY_SETS[key_set].name, list = KEY_SETS[key_set].keys }, speed = real.speed }
        end,
        change = function(row: string, by: number)
            if row == "pad" then
                layout = (layout - 1 + by) % #LAYOUTS + 1
                vise.storage.set("buttons_name", LAYOUTS[layout].name)
            elseif row == "strum" then
                real.strum = not real.strum
                vise.storage.set("strumming", real.strum)
            elseif row == "keys" then
                key_set = (key_set - 1 + by) % #KEY_SETS + 1
                vise.storage.set("key_set", key_set)
            elseif row == "speed" then
                real.speed = math.clamp(real.speed + by, 1, 10)
                vise.storage.set("speed", real.speed)
                real.set_speed()
            elseif row == "music" then
                real.music = math.clamp(real.music + by, 0, 10)
                vise.storage.set("music", real.music)
                send({ cmd = "volume", v = real.volume or VOLUME })
            elseif row == "crowd" then
                real.loud = math.clamp(real.loud + by, 0, 10)
                vise.storage.set("crowd_volume", real.loud)
                local was = real.crowd_is
                real.crowd_is = -1
                real.crowd(was)
                real.cheer(1, 0.9) -- to hear how loud that is
            end
            real.bind()
        end,
        own = function(pad: boolean, list: { string })
            local sets: any = if pad then LAYOUTS else KEY_SETS
            local at = if sets[#sets].own then #sets else #sets + 1
            if pad then
                local SAY = { CROSS = "X", CIRCLE = "O", SQUARE = "SQ", TRIANGLE = "TRI", DPAD_LEFT = "LEFT", DPAD_RIGHT = "RIGHT", DPAD_UP = "UP" }
                local said = {}
                for i, n in ipairs(list) do
                    said[i] = SAY[n] or n
                end
                sets[at] = { name = "Custom", pads = list, labels = said, own = true }
                layout = at
                vise.storage.set("own_pads", table.concat(list, ","))
                vise.storage.set("buttons_name", sets[at].name)
            else
                sets[at] = { name = "Custom", keys = list, own = true }
                key_set = at
                vise.storage.set("own_keys", table.concat(list, ","))
                vise.storage.set("key_set", at)
            end
            say("your own " .. (if pad then "buttons: " else "keys: ") .. table.concat(list, " "))
            real.bind()
        end,
    },
})
-- One of those screens until something is chosen there. The song or its preview sounds on meanwhile, if it was.
function real.run_screen(kind: string): string
    local S = real.screens
    S.open(kind)
    ui.mode = kind
    local answer: string? = nil
    while not answer and not stop_asked do
        send({ cmd = "poll" })
        engine.events = {}
        if paused() then
            ui.mode = "paused"
            repeat
                vise.wait(0)
            until not paused() or stop_asked
            vise.wait(150)
            real.page.let_go()
            ui.mode = kind
        end
        answer = S.go(real.page.keys())
        vise.wait(0)
    end
    return answer or "quit"
end

-- The tabs of the song page: favorites, the songs played last, then every station. Also says which one to open.
function real.tabs(): ({ any }, number)
    list_favorites()
    real.remember()
    FAVORITES.mixed, FAVORITES.empty, FAVORITES.how = true, "No favorites yet", "Press the favorite button on a song you like."
    local tabs, at = { FAVORITES, real.recent }, 3
    for g = 3, #GROUPS do
        local songs, mine = {}, 1
        for _, i in ipairs(GROUPS[g].songs) do
            if real.usable(i) then
                table.insert(songs, i)
                if SONGS[i].id == SONG_ID then -- open at the song that was played last
                    at, mine = #tabs + 1, #songs
                end
            end
        end
        if #songs > 0 then
            table.insert(tabs, { name = GROUPS[g].name, songs = songs, at = mine })
        end
    end
    if #tabs == 2 then -- not one song: the reason, in place of a list
        local searching = real.radio.state == "searching"
        return { { name = "Songs", songs = {}, at = 1, empty = if searching then "Looking for songs" else "No radio songs", why = true, how = function()
            local why = string.gsub(real.radio_note() or "", "^" .. tr("No radio songs: "), "")
            if kero and kero.chinese then return why end
            return string.upper(string.sub(why, 1, 1)) .. string.sub(why, 2)
        end } }, 1
    end
    return tabs, math.min(at, #tabs)
end

local function pick_song()
    if not real.hello() then
        show(tr("festival.asi did not answer. Install Open Mic again."))
        return
    end
    if real.hunted() then
        return
    end
    take_control(true)
    if new_score then
        menu.best[new_score], new_score = nil, nil
    end
    local P = real.page
    real.asked = clock()
    real.ask_radio(true) -- what went wrong before may work now
    local tabs, at = real.tabs()
    local radio_n = real.radio.n
    P.open(tabs, at, table.find(LEVELS, LEVEL) or 2, real.near and real.near.name)
    ui.mode = "songs"
    say("the song page is open")
    send({ cmd = "volume", v = VOLUME * 0.7 })
    send({ cmd = "duck", v = 0 }) -- to hear the taste of each song
    local changed, tried, playing_since, chosen, heard = clock(), "", nil :: number?, nil :: number?, false
    watch_pause()
    while not stop_asked and not chosen do
        if paused() then -- the game's own menu is open: ours waits, and is quiet
            send({ cmd = "stop" })
            ui.mode = "paused"
            repeat
                vise.wait(0)
            until not paused() or stop_asked
            vise.wait(150)
            P.let_go()
            ui.mode, changed, playing_since = "songs", clock(), nil
            continue
        end
        local hit = P.keys()
        local moved = P.go(hit)
        if real.radio.state ~= "ready" and clock() - real.radio.at > 0.5 then
            real.ask_radio()
        end
        if real.radio.n ~= radio_n then -- the radio's songs were found, or not
            radio_n = real.radio.n
            P.tabs, P.tab = real.tabs()
            P.top, P.bar, moved = 1, -1, true
            P.seen()
        end
        local i = P.song()
        if hit.back then
            break
        elseif hit.buttons then
            real.run_screen("controls")
            P.let_go()
            P.opened, ui.mode = 0, "songs"
        elseif hit.play and i then
            chosen = i
        elseif hit.favorite and i then
            local id = SONGS[i].id
            favorite[id] = if favorite[id] then nil else true
            local ids = {}
            for one in pairs(favorite) do
                table.insert(ids, one)
            end
            table.sort(ids)
            vise.storage.set("favorites", table.concat(ids, " "))
            list_favorites()
            P.seen()
            moved = P.song() ~= i
            i = P.song()
        end
        if moved then
            changed, tried, playing_since = clock(), "", nil
            send({ cmd = "stop" })
        end
        -- the scores of what is in view, a few at a time
        local g, few = P.tabs[P.tab], 0
        for k = P.top, math.min(#g.songs, P.top + 12) do
            local id = SONGS[g.songs[k]].id
            if not menu.best[id] and few < 3 then
                few += 1
                real.scores(id)
            end
        end
        local level = LEVELS[P.level]
        if i and (chosen or clock() - changed > 0.15) and SONGS[i].id ~= SONG_ID then
            use_song(SONGS[i].id, level.id)
        elseif i and level ~= LEVEL then
            use_song(SONG_ID, level.id)
        end
        -- The song itself, from its loudest part, a moment after you stop on it
        send({ cmd = "poll", bands = true })
        local s, from = engine.state, TRACK.preview or TRACK.first_beat
        if i and SONGS[i].id == SONG_ID and clock() - changed > 0.3 and s.load ~= "loading" and (real.radio.state ~= "looking" or string.sub(SONG, 1, 6) ~= "radio:") then
            if s.path ~= SONG or s.load ~= "ready" then
                if tried ~= SONG then
                    tried = SONG
                    send({ cmd = "load", path = SONG })
                end
            elseif not playing_since or s.held or (s.playing and s.pos > from + 32 * BEAT) or (not s.playing and clock() - playing_since > 1) then
                send({ cmd = "play", from = from })
                playing_since = clock()
                if not heard then
                    heard = true
                    say(string.format("the page plays a taste of %s, from %.0f s", string.sub(TRACK.title, 1, 80), from))
                end
            end
        end
        vise.wait(0)
    end
    send({ cmd = "stop" })
    vise.storage.set("song", SONG_ID)
    vise.storage.set("level", LEVEL.id)
    say("the song page closed")
    if chosen and not stop_asked then
        -- The song page turns straight into the loading screen: the curtain closes over it, and stays down until the song
        real.now(0.05, "Loading the song")
        real.screens.begin()
        real.leaving, ui.mode = clock(), "loading"
        curtain(true)
        local t0 = clock()
        local ok, me = call("PLAYER::PLAYER_PED_ID", "->h") -- a jump or a climb that had begun is waited out
        while ok and clock() - t0 < 3 and trouble_of(me, true) do
            vise.wait(50)
        end
        wanted = "9"
    end
end

local JOBS = {
    ["9"] = { "loading", play_song },
    ["8"] = { "timing", function()
        local mine = SONG_ID
        use_song("test_track") -- its beat is known exactly
        local ok, err = pcall(timing_test)
        use_song(mine)
        if not ok then
            error(err, 0)
        end
    end },
    ["7"] = { "menu", open_menu },
    pick = { "pick", pick_song },
    tour = { "tour", take_tour },
    go = { "loading", go_to_stage },
}
local busy = false

-- The game gets the buttons back when none of them is down any more: the press that closed a page is not also a kick
function real.let_go()
    local t0, input = clock(), vise.input
    repeat
        local any = input.is_down("ENTER") or input.is_down("DELETE")
        for _, b in ipairs({ "CROSS", "CIRCLE", "SQUARE", "TRIANGLE", "L1", "R1", "L2", "R2" }) do
            any = input.pad_is_down(b) or any
        end
        vise.wait(if any then 0 else 60) -- the press may have come from a reader that is a moment ahead
    until not any or clock() - t0 > 2
    take_control(false)
end

local function clean_up(now: boolean?)
    if real.law then
        real.law.to = clock() + 12 -- somebody may still be on the phone to the police
    end
    send({ cmd = "duck", v = 1 })
    real.crowd(0)
    real.want_break = false
    if engine.seen then
        send({ cmd = "stop" })
        send({ cmd = "listen", on = false })
    end
    local built = stage.open
    if built and not now then
        curtain(true)
        vise.wait(400)
    end
    local list = home
    home = nil
    release_actors(now)
    if now then
        stage.drop()
    else
        stage.remove()
    end
    bring_back()
    if list then -- back to where you both stood
        if exists(list.me) and not trouble_of(list.me, false) then
            put(list.me, list.x, list.y, list.z, list.heading)
        end
        if list.partner and exists(list.partner) and not trouble_of(list.partner, false) then
            put(list.partner, table.unpack(list.theirs))
        end
    end
    stop_camera()
    if real.law then
        real.forgive() -- also what has not become a star yet
        real.law = if now then nil else real.law
    end
    if built and not now then
        vise.wait(600) -- until the last of them are gone
    end
    if now or wanted ~= "9" then -- else the loading screen is there already
        curtain(false)
    end
    if now then
        take_control(false)
    elseif wanted ~= "9" then -- from the song page straight on to the stage: no gap in which a button could count
        real.let_go()
    end
end

vise.on_tick(function()
    while true do
        local key = wanted
        wanted = nil
        if key then
            busy, real.busy = true, true
            stop_asked = false
            ui.lines = {}
            results = nil
            ui.mode = JOBS[key][1] :: string
            ui.travel = nil
            local ok, err = pcall(JOBS[key][2] :: () -> ())
            if tour.on or tour.back then
                pcall(tour_home)
            end
            local ok2, err2 = pcall(clean_up)
            if not ok2 then
                say("ERROR while clearing up: " .. tostring(err2))
                curtain(false)
                take_control(false)
            end
            if not ok then
                say("ERROR: " .. tostring(err))
                show(tr("Something went wrong in Open Mic. The details are in ") .. (if kero then "ViceHook.log." else "vise.log."))
            end
            local done = results ~= nil
            ui.mode = if wanted == "9" then "loading" elseif done then "results" else "off"
            ui.caption = ""
            ui.note_until = clock() + (if done then 14 else 6)
            stop_asked = false
            busy, real.busy = false, false
        end
        vise.wait(0)
    end
end)

local combo = { since = nil :: number?, used = false } -- L1 + R1 + D-pad down, held
vise.on_tick(function()
    local hit = nil :: string?
    for key in pairs(JOBS) do
        if real.debug and #key == 1 and vise.input.just_pressed(key) and not vise.input.is_down("CTRL") then
            hit = key
        end
    end
    if ui.mode == "song" and hit == "7" then -- in the middle of a song that is the song's own menu
        real.want_break, hit = true, nil
    end
    local playing = ui.mode == "song" or ui.mode == "break" or ui.mode == "controls" -- there L1 and R1 are lanes
    if real.debug and not playing and vise.input.pad_is_down("DPAD_DOWN") and vise.input.pad_is_down("L1") and vise.input.pad_is_down("R1") then
        combo.since = combo.since or clock()
        if not combo.used and clock() - (combo.since :: number) > 0.6 then
            combo.used, hit = true, "7"
        end
    else
        combo.since, combo.used = nil, false
    end
    if tour.on and vise.input.pad_is_down("L1") and vise.input.pad_is_down("R1") then
        hit = if vise.input.pad_just_pressed("DPAD_RIGHT") then "8" elseif vise.input.pad_just_pressed("DPAD_LEFT") then "9" else hit
    end
    if hit then
        if ui.mode == "paused" then
            stop_asked = stop_asked or hit == "9" -- the keys of ours that could be meant for the game's menu wait
        elseif ui.mode == "menu" and hit == "9" then
            menu.go = #GROUPS[menu.group].songs > 0
        elseif tour.on and hit ~= "7" then
            tour.answer = if tour.note ~= "" then nil elseif hit == "8" then "keep" else "skip"
        elseif busy then
            stop_asked = true
        elseif not wanted then
            wanted = hit
        end
    end
    if control_taken then
        block_actions()
    end
    for _, a in ipairs(actors) do
        if a.role ~= "cheer" then
            set_actor(a.h, true)
        end
    end
    stage.poll()
    poll_crowd()
    move_camera()
end)

vise.on_unload(function(reason)
    if reason ~= "shutdown" then
        clean_up(true)
        for _, q in ipairs(requests) do -- too late to wait for these
            local ok, state, h = call("VISE::_CREATE_RESULT", "u32->i32,h", q.id)
            if ok and state == 2 then
                delete_ped(h)
            end
        end
    end
end)

-- ---------------------------------------------------------------------------
-- Drawing
-- ---------------------------------------------------------------------------

local rect, line, rich = vise.ui.draw_rect, vise.ui.draw_line, vise.ui.draw_text_px
local highway = kero and kero.highway
local roadDepth, roadTop, roadStrike, roadEnd = 3.2, 0.50, 0.88, 0.93
local roadFar = 1 / (1 + roadDepth)
local roadBottom = roadFar + (1 - roadFar) * (roadEnd - roadTop) / (roadStrike - roadTop)

-- The overlay's own letters are made for 40 pixels at most and blur above that. Bigger ones come from a font of ours, made at
-- the size they are shown in. VISE makes all its letters anew for every size that is asked for, and the game stands still for
-- a quarter of a second meanwhile. So these few sizes are asked for together, before anything else is drawn, and no other ever.
real.fonts, real.sizes = {} :: { [number]: any }, { 40, 52, 64, 80, 100, 128 }
function real.make_fonts(h: number)
    if kero then -- ViceLuau's custom fonts have one fixed size. Use draw_text_px instead.
        real.fonts_made = true
        return
    end
    if not vise.ui.load_font then
        return
    end
    local all = real.look.load(h) -- those of the pages first: all mods together have room for 32
    for _, size in ipairs(real.sizes) do
        if not real.fonts[size] then
            local ok, id = pcall(vise.ui.load_font, "festival/fonts/Roboto-Medium.ttf", size)
            real.fonts[size] = if ok and id then id else nil
            all = all and real.fonts[size] ~= nil
        end
    end
    real.fonts_made = true -- what did not come now will not come later: other mods have taken the room
    say(if all then "the letters are ready" else "not all letters could be had; VISE's own stand in for them")
end
function real.big(x: number, y: number, s: string, px: number, c: { number }, a: number, align: number, shadow: boolean): boolean
    if px <= 40 or not vise.ui.load_font or string.find(s, "[^ -~]") then
        return false
    end
    local size = real.sizes[1]
    for _, one in ipairs(real.sizes) do
        if math.abs(one - px * 0.9) < math.abs(size - px * 0.9) then
            size = one
        end
    end
    local font = real.fonts[size]
    if not font then
        return false
    end
    local w = vise.ui.measure_text(s, font)
    if not w or w <= 0 then -- not made yet
        return false
    end
    x, y = math.floor(x - w * align / 2 + 0.5), math.floor(y + px * 0.1 + (px * 0.9 - size) / 2 + 0.5)
    if shadow then
        vise.ui.draw_text(x + math.ceil(px * 0.04), y + math.ceil(px * 0.045), s, 0, 0, 0, a * 0.6, font)
    end
    vise.ui.draw_text(x, y, s, c[1], c[2], c[3], a, font)
    return true
end
local function text(x: number, y: number, s: string, px: number, c: { number }, a: number, weight: number, align: number)
    if real.big(x, y, s, px, c, a, align, true) then
        return
    end
    rich(x + px * 0.05, y + px * 0.06, s, px, 0, 0, 0, a * 0.75, weight, align)
    if not rich(x, y, s, px, c[1], c[2], c[3], a, weight, align) then -- an overlay without sized text
        local tw = if align == 0 then 0 else vise.ui.measure_text(s)
        vise.ui.draw_text(x - tw * align / 2, y, s, c[1], c[2], c[3], a)
    end
end
real.text = text
function real.plain(x: number, y: number, s: string, px: number, c: { number }, a: number, weight: number, align: number)
    if not real.big(x, y, s, px, c, a, align, false) and not rich(x, y, s, px, c[1], c[2], c[3], a, weight, align) then
        text(x, y, s, px, c, a, weight, align)
    end
end
local WHITE, GOLD, RED, SOFT = { 1, 1, 1 }, { 1.0, 0.80, 0.25 }, { 1.0, 0.35, 0.35 }, { 0.85, 0.88, 1.0 }

local function commas(n: number): string
    local s = tostring(math.floor(n + 0.5))
    while true do
        local r, k = string.gsub(s, "^(%d+)(%d%d%d)", "%1,%2")
        s = r
        if k == 0 then
            return s
        end
    end
end

real.commas = commas

-- A five-pointed star out of thin slices
local STAR: { { number } } = {}
do
    local p = {}
    for i = 0, 9 do
        local r, a = if i % 2 == 0 then 1 else 0.42, math.rad(36 * i - 90)
        p[i + 1] = { math.cos(a) * r, math.sin(a) * r }
    end
    for k = 0, 17 do
        local y = -1 + (k + 0.5) * 1.81 / 18
        local xs = {}
        for i = 1, 10 do
            local a, b = p[i], p[i % 10 + 1]
            if (a[2] <= y) ~= (b[2] <= y) then
                table.insert(xs, a[1] + (b[1] - a[1]) * (y - a[2]) / (b[2] - a[2]))
            end
        end
        table.sort(xs)
        for i = 1, #xs - 1, 2 do
            table.insert(STAR, { xs[i], y, xs[i + 1] - xs[i] })
        end
    end
end
local function star(x: number, y: number, r: number, c: { number }, a: number)
    if highway and highway.star(x, y, r, c, a) then return end
    local h = math.ceil(r * 1.81 / 18)
    for _, s in ipairs(STAR) do
        rect(x + s[1] * r, math.floor(y + s[2] * r), s[3] * r, h, c[1], c[2], c[3], a)
    end
end

real.meters = require("festival_meters").new({
    rect = if highway then highway.rect else rect, text = text, star = star, commas = commas, windows = WINDOWS, stars = STARS,
})

local function draw_eye_round(w: number, h: number, now: number)
    local cx, y, step = w * 0.5, h * 0.62, w * 0.16
    rect(cx - w * 0.3, y - 2, w * 0.6, 4, 1, 1, 1, 0.25)
    rect(cx - 3, y - h * 0.05, 6, h * 0.1, 1, 1, 1, 0.95, 3)
    local beat = (now - TRACK.first_beat) / BEAT
    for k = math.floor(beat) - 1, math.floor(beat) + 2 do
        local x = cx + (k - beat) * step
        local near = math.max(0, 1 - math.abs(k - beat) * 0.55)
        rect(x - 14, y - 14, 28, 28, 1.0, 0.45, 0.8, near, 14)
    end
end

real.effects = require("festival_effects")
real.WAIT_ON_BUTTON = 0.10 -- s
local function draw_highway(w: number, h: number, now: number)
    local g = game
    local t = clock()
    local cx = w * 0.5
    local top, strike = h * roadTop, h * roadStrike
    local half = h * 0.29 -- half the width of the road at the strike line
    local depth = roadDepth
    local capsule = if highway then highway.rect else rect
    local mult = mult_of(g.streak)
    local level = real.effects.level(g, t)
    local mc = real.effects.mix(MULT_RGB[mult], OVER_RGB, level)
    -- 0 = the strike line, 1 = the far end
    local function at(d: number): (number, number)
        local s = 1 / (1 + d * depth)
        return strike - (strike - top) * (1 - s) / (1 - 1 / (1 + depth)), s
    end

    -- The road. It breathes with the beat, and goes red for a moment when a multiplier is lost.
    local bottom = h * roadEnd
    local far = roadFar
    local beat = (now - TRACK.first_beat) / BEAT
    local pulse = math.max(0, 1 - (beat % 1) * 2.2) * (0.05 + 0.05 * (mult - 1) + 0.10 * level)
    local hurt = math.max(0, 1 - (t - g.broke_at) * 2.5) * 0.35
    local sb = roadBottom
    local rr, rg, rb = 0.03 + pulse * mc[1] + hurt, 0.02 + pulse * mc[2], 0.08 + pulse * mc[3]
    local drawn = if kero then highway and highway.road(cx - half * sb, top, half * sb * 2, bottom - top, MULT_RGB[mult], OVER_RGB, level, pulse, hurt)
        else vise.ui.draw_image("festival/road.png", cx - half * sb, top, half * sb * 2, bottom - top, rr, rg, rb, 1)
    if not drawn then
        local rows = 160 -- without the picture: thin slices, whose steps are small
        for i = 0, rows - 1 do -- whole pixels, or the seams between rows show
            local y0 = math.floor(top + (bottom - top) * i / rows)
            local y1 = math.floor(top + (bottom - top) * (i + 1) / rows)
            local s = far + (1 - far) * ((y0 + y1) / 2 - top) / (strike - top)
            rect(cx - half * s, y0, half * s * 2, y1 - y0, rr, rg, rb, 0.30 + 0.50 * i / rows)
        end
    end
    for i = 0, 4 do
        local k = (i / 4 - 0.5) * 2 * half
        local edge = i == 0 or i == 4
        line(cx + k * far, top, cx + k * sb, bottom, mc[1], mc[2], mc[3], if edge then 0.95 else 0.25, if edge then 4 else 2)
    end

    local lane_w = half * 2 / 4
    local colours = real.lane_rgb(ui.pad)
    if highway then colours = highway.lanes(colours) end
    local smooth = kero and kero.scroll(engine, g, TRACK, PHRASE_OF, colours, now,
        BEAT, LOOKAHEAD, offsets.picture / 1000, real.WAIT_ON_BUTTON)
    if not smooth then
        local first = math.ceil(beat)
        for k = first, first + math.ceil(LOOKAHEAD / BEAT) do
            local d = (TRACK.first_beat + k * BEAT - now) / LOOKAHEAD
            if d >= 0 and d <= 1 then
                local y, s = at(d)
                local bar = k % 4 == 0
                line(cx - half * s, y, cx + half * s, y, 1, 1, 1, (if bar then 0.42 else 0.16) * (1 - d * 0.7), if bar then 3 else 1.5)
            end
        end
    end

    local function lane_x(l: number, s: number): number
        return cx + (l - 2.5) * lane_w * s
    end

    local road = { cx = cx, top = top, strike = strike, bottom = bottom, half = half, far = far, near = sb, h = h, w = w, lane_w = lane_w,
        at = at, lane_x = lane_x, colours = colours, beat = beat, nativeHits = smooth }
    real.effects.under(road, g, t, level)

    -- strike line
    for l = 1, 4 do
        local c = colours[l]
        local lit = math.max(if g.holding[l] then 1 elseif g.held[l] then 0.6 else 0, 1 - (t - g.flash[l]) * 5)
        local gw, gh = lane_w * 0.84, h * 0.030
        local x = lane_x(l, 1)
        capsule(x - gw / 2 - 3, strike - gh / 2 - 3, gw + 6, gh + 6, c[1], c[2], c[3], 0.25 + 0.6 * lit, gh / 2 + 3)
        capsule(x - gw / 2, strike - gh / 2, gw, gh, 0.05, 0.04, 0.10, 0.9 - 0.5 * lit, gh / 2)
        text(x, strike + h * 0.021, label(l), h * 0.023, WHITE, 0.8, 2, 1)
    end

    -- notes, far ones first so near ones cover them
    local last = g.first - 1 -- none left once the song is played out
    for i = g.first, #TRACK.notes do
        if TRACK.notes[i][1] > now + LOOKAHEAD then
            break
        end
        last = i
    end
    if not smooth then
        for i = last, g.first, -1 do
            local n = TRACK.notes[i]
            local what = g.done[i]
            local c = colours[n[2]]
            local d = (n[1] - now) / LOOKAHEAD
            if n[3] > 0 and n[1] + n[3] > now then -- the tail of a hold note
                local a, b = math.max(0, d), math.min(1, (n[1] + n[3] - now) / LOOKAHEAD)
                local h_now = g.holding[n[2]]
                local on = h_now ~= nil and h_now.note == i
                local alpha = if what == "miss" or g.dropped[i] then 0.18 elseif on then 0.95 else 0.6
                -- One shape: its sides are straight lines on the screen, as the road's are. Filled a few points at a time,
                -- and two soft lines along the sides cover the steps.
                local y0, s0 = at(a)
                local y1, s1 = at(b)
                local wide = lane_w * (if on then 0.42 else 0.30) / 2
                local rows = math.max(1, math.ceil((y0 - y1) / math.max(2, h / 480)))
                local x0, x1 = lane_x(n[2], s0), lane_x(n[2], s1)
                for p = 0, rows - 1 do
                    local q = (p + 0.5) / rows
                    local yb, yt = math.floor(y0 + (y1 - y0) * p / rows), math.floor(y0 + (y1 - y0) * (p + 1) / rows) -- whole points: no seams
                    local x, half_w = x0 + (x1 - x0) * q, wide * (s0 + (s1 - s0) * q)
                    rect(x - half_w, yt, half_w * 2, yb - yt, c[1], c[2], c[3], alpha)
                end
                for side = -1, 1, 2 do
                    line(x0 + side * wide * s0, y0, x1 + side * wide * s1, y1, c[1], c[2], c[3], alpha, math.max(2, h / 480))
                end
            end
            -- A press shows some 70 ms later: the game finishes its picture first, and frame generation holds it back. So a note
            -- waits on its button that long, and the flash meets it there. What you do not hit then falls off as before.
            if d < 0 then
                d = math.min(0, d + real.WAIT_ON_BUTTON / LOOKAHEAD)
            end
            if what ~= "hit" and d > -0.08 and d <= 1 then
                local y, s = at(math.max(-0.08, d))
                local gw, gh = lane_w * 0.80 * s, h * 0.034 * s
                local fade = math.min(1, (1 - d) * 6) * (if what == "miss" then 0.3 else 1)
                local x = lane_x(n[2], s)
                local phrase = g.phrases[PHRASE_OF[i] or 0]
                if phrase and not phrase.lost and what ~= "miss" then -- a glowing one: white, in a ring of its lane's colour
                    local glow = 0.5 + 0.3 * math.sin(t * 9 + i)
                    capsule(x - gw * 0.56, y - gh * 0.72, gw * 1.12, gh * 1.44, c[1], c[2], c[3], fade * glow, gh * 0.72)
                    c = { 0.92, 0.96, 1.0 }
                end
                capsule(x - gw / 2, y - gh / 2 + gh * 0.22, gw, gh, c[1] * 0.4, c[2] * 0.4, c[3] * 0.4, fade, gh / 2)
                capsule(x - gw / 2, y - gh / 2, gw, gh * 0.86, c[1], c[2], c[3], fade, gh / 2)
                capsule(x - gw * 0.36, y - gh * 0.36, gw * 0.72, gh * 0.20, 1, 1, 1, fade * 0.65, gh * 0.1)
            end
        end
    end
    real.effects.over(road, g, t, level)

    if now < g.ready_until then
        text(cx, h * 0.62, tr("GET READY"), h * 0.05, WHITE, math.min(1, (g.ready_until - now) * 2), 2, 1)
    end
    -- what the last press was worth
    local age = t - g.word_at
    if age < 0.5 then
        local c = if g.word == "MISS" or g.word == "WRONG STRUM" then RED elseif g.word == "PERFECT" then GOLD else WHITE
        -- over the far end of the road, where no note is ever under it
        text(cx, top - h * 0.066 - age * h * 0.012, tr(g.word), h * 0.034, c, math.min(1, 2 - age * 4), 2, 1)
        if g.word == "GREAT" or g.word == "GOOD" then
            text(cx, top - h * 0.030 - age * h * 0.012, if g.off < 0 then tr("early") else tr("late"), h * 0.021, SOFT, math.min(1, 2 - age * 4), 1, 1)
        end
    end

    -- left: the multiplier and the overdrive
    local doubled = worth(g) / mult
    real.meters.power(cx - half * 1.18, strike, h, g, {
        worth = worth(g), colour = mc, share = if mult >= MAX_MULT then 1 else (g.streak % STREAK_STEP) / STREAK_STEP,
        next = if mult >= MAX_MULT then tr("Top multiplier") else string.format(tr("%d more for x%d"), STREAK_STEP - g.streak % STREAK_STEP, (mult + 1) * doubled),
        over = OVER_RGB, from = OVER_FROM, button = label(5),
    })
    local since = t - g.over_at
    if since < 1.3 then
        real.effects.opening(w, h, since)
        text(cx, h * 0.33 - since * h * 0.02, tr("OVERDRIVE!"), h * (0.085 + 0.03 * math.max(0, 1 - since * 5)), OVER_RGB, math.min(1, (1.3 - since) * 2.5), 2, 1)
    end

    -- right: score, accuracy, streak, the stars and the way to the next one; below the lanes: early or late
    real.meters.score(cx + half * 1.18, strike, h, g, stars_of(g.score), BEST_SCORE, now / TRACK.length)
    real.meters.timing(cx, strike + h * 0.070, h, g)
    real.meters.banner(cx, h, g)
    local rest = if beat >= 0 then real.meters.rest(g, TRACK.notes, now, LOOKAHEAD) else nil
    if rest then
        text(cx, h * 0.62, tr("Next notes in ") .. math.ceil(rest), h * 0.030, WHITE, 0.85, 2, 1)
    end

    -- the count before the first note
    if beat < 0 then
        local n = math.ceil(-beat)
        if n >= 1 and n <= 4 then
            local k = 1 - (-beat - (n - 1)) -- 0 to 1 within this beat
            text(cx, h * 0.60, tostring(n), h * (0.12 - 0.03 * k), WHITE, 1 - k * 0.7, 2, 1)
        end
    end
    -- how far the song is
    real.meters.song(cx, h, now, TRACK.length, mc, TRACK.title)
    -- until you have charged the overdrive once: what the glowing notes are
    if not real.glow_known and g.energy < 0.01 and beat >= 0 and not rest then
        for i = g.first, last do
            local phrase = g.phrases[PHRASE_OF[i] or 0]
            if phrase and not phrase.lost then
                text(cx, h * 0.345, tr("Hit every glowing note to charge your overdrive"), h * 0.027, OVER_RGB, 0.95, 2, 1)
                break
            end
        end
    end
end

local function short(s: string, n: number): string
    return if #s > n then string.sub(s, 1, n - 2) .. ".." else s
end

local function draw_results(w: number, h: number)
    local r = results
    if not r then
        return
    end
    real.page.draw_results(w, h, r, r.title, busy)
end

local PINK = { 1.0, 0.55, 0.85 }
local function draw_menu(w: number, h: number)
    local x, y, bw, bh = h * 0.05, h * 0.06, h * 1.30, h * 0.87
    rect(x, y, bw, bh, 0.04, 0.03, 0.09, 0.90, 18)
    rect(x, y, bw, 5, 1.0, 0.45, 0.85, 1, 2)
    local left, split, right = x + h * 0.03, x + h * 0.40, x + bw - h * 0.03
    local group = GROUPS[menu.group]
    local now = song_now()
    local thump = if now and SONGS[menu.at].id == SONG_ID then math.max(0, 1 - ((now - TRACK.first_beat) / BEAT % 1) * 2) else 0
    text(left, y + h * 0.020, "OPEN MIC", h * 0.042, PINK, 1, 2, 0)
    -- stations
    local step = math.min(h * 0.030, (bh - h * 0.115) / #GROUPS)
    local ly = y + h * 0.090
    for i, g in ipairs(GROUPS) do
        local ry, on = ly + (i - 1) * step, i == menu.group
        if on then
            rect(left - h * 0.012, ry, split - left - h * 0.006, step * 0.94, 1.0, 0.45, 0.85, 0.50, 6)
        end
        local c = if g.tour then OVER_RGB elseif g == FAVORITES then GOLD else SOFT
        text(left, ry + step * 0.14, g.name, step * 0.64, if on then WHITE else c, if on then 1 else 0.8, if on then 2 else 1, 0)
        if not g.tour then
            text(split - h * 0.030, ry + step * 0.18, tostring(#g.songs), step * 0.56, SOFT, 0.6, 1, 2)
        end
    end
    rect(split - h * 0.008, ly, 1, bh - h * 0.115, 1.0, 0.55, 0.85, 0.35)
    -- songs
    split += h * 0.022
    local row, shown = h * 0.040, 13
    text(split, y + h * 0.030, group.name, h * 0.030, WHITE, 1, 2, 0)
    local dy, n = ly + row * shown + h * 0.016, #LEVELS
    if group.tour and #real.kept > 0 then
        text(right, y + h * 0.036, "your stages", h * 0.020, SOFT, 0.8, 1, 2)
        for i, k in ipairs(real.kept) do
            local ry, on = ly + (i - 1) * row, i == real.at
            if on then
                rect(split - h * 0.012, ry, right - split + h * 0.020, row * 0.92, 1.0, 0.45, 0.85, 0.40, 8)
            end
            text(split + h * 0.006, ry + row * 0.18, k.name, h * 0.023, if on then WHITE else SOFT, if on then 1 else 0.85, if on then 2 else 1, 0)
            if real.near and k.i == real.near.i then
                text(right, ry + row * 0.22, "you are here", h * 0.018, OVER_RGB, 0.95, 1, 2)
            end
        end
        if real.left > 0 then
            local ry, on = ly + #real.kept * row, real.at > #real.kept
            if on then
                rect(split - h * 0.012, ry, right - split + h * 0.020, row * 0.92, 1.0, 0.45, 0.85, 0.40, 8)
            end
            text(split + h * 0.006, ry + row * 0.18, string.format("Stage tour: see the %d places you have not seen yet", real.left), h * 0.023, OVER_RGB, 1, if on then 2 else 1, 0)
        end
        text(split, dy + h * 0.020, "Enter or Cross takes you there", h * 0.026, WHITE, 1, 2, 0)
        text(split, dy + h * 0.062, "Then open the songs again and play: the band sets up on that stage.", h * 0.020, SOFT, 0.95, 1, 0)
        text(split, dy + h * 0.090, "You can also drive there: each has an icon on the map.", h * 0.020, SOFT, 0.95, 1, 0)
        text(split, dy + h * 0.140, "Up / Down stage     L1 / R1 or Q / E songs     7 or Circle closes", h * 0.0165, SOFT, 0.8, 1, 0)
        return
    elseif group.tour then
        local lines = {
            "See the places on the map where a band's gear already stands,",
            "and choose the ones you want to play on.", "",
            "You are taken to " .. #PLACES .. " places, one after the other. Walk around freely.",
            "If it is a good stage, stand where the singer should be, face the", "crowd's side, and keep it. Otherwise skip it.", "",
            "Keep:   8,  or hold L1 + R1 and press D-pad right",
            "Skip:   9,  or hold L1 + R1 and press D-pad left",
            "End:    7,  or hold L1 + R1 + D-pad down", "",
            "You can stop at any time and go on later. At the end you are back here.",
        }
        for i, l in ipairs(lines) do
            text(split, ly + h * 0.034 * (i - 1), l, h * 0.022, if i > 7 and i < 11 then OVER_RGB else SOFT, 0.95, 1, 0)
        end
        text(split, dy + h * 0.030, "Enter or Cross starts the tour", h * 0.026, WHITE, 1, 2, 0)
        text(split, dy + h * 0.160, "L1 / R1 or Q / E: stations and songs     7 or Circle closes", h * 0.018, SOFT, 0.8, 1, 0)
        return
    elseif #group.songs == 0 then
        text(split, ly + h * 0.010, "No favorites yet. Press Triangle or F on a song to add it.", h * 0.022, SOFT, 0.95, 1, 0)
        text(split, dy + h * 0.160, "L1 / R1 or Q / E: stations     7 or Circle closes", h * 0.018, SOFT, 0.8, 1, 0)
        return
    end
    text(right, y + h * 0.036, string.format("%d of %d", group.at, #group.songs), h * 0.020, SOFT, 0.8, 1, 2)
    local rows = math.min(shown, #group.songs)
    menu.top = math.clamp(menu.top, math.max(1, math.min(group.at + 1, #group.songs) - rows + 1), math.max(1, group.at - 1))
    for k = menu.top, math.min(#group.songs, menu.top + rows - 1) do
        local ry = ly + (k - menu.top) * row
        local s, on = SONGS[group.songs[k]], k == group.at
        if on then
            rect(split - h * 0.012, ry, right - split + h * 0.020, row * 0.92, 1.0, 0.45, 0.85, 0.30 + 0.25 * thump, 8)
        end
        if favorite[s.id] then
            star(split + h * 0.004, ry + row * 0.46, h * 0.009, GOLD, 1)
        end
        text(split + h * 0.022, ry + row * 0.18, short(s.title .. (if s.by then "  -  " .. s.by else ""), if group == FAVORITES then 50 else 52), h * 0.021, if on then WHITE else SOFT, if on then 1 else 0.8, if on then 2 else 1, 0)
        text(right - h * 0.150, ry + row * 0.22, string.format("%d:%02d", s.length // 60, s.length % 60), h * 0.018, SOFT, 0.75, 1, 2)
        local best = menu.best[s.id]
        if LEVEL.id ~= "watch" and best and best[LEVEL.id][2] > 0 then
            for q = 1, best[LEVEL.id][2] do
                star(right - h * (0.010 + 0.024 * (5 - q)), ry + row * 0.46, h * 0.010, GOLD, 1)
            end
        end
    end
    if #group.songs > rows then -- how far down the list we are
        local full = row * shown
        rect(right + h * 0.012, ly, h * 0.004, full, 1, 1, 1, 0.12, 2)
        rect(right + h * 0.012, ly + full * (menu.top - 1) / #group.songs, h * 0.004, full * rows / #group.songs, 1.0, 0.55, 0.85, 0.9, 2)
    end
    local cw = (right - split) / n
    for i, l in ipairs(LEVELS) do
        local on = l == LEVEL
        local c = if i <= 4 then LANE_RGB[({ 4, 1, 3, 2 })[i]] else WHITE
        rect(split + cw * (i - 1) + 3, dy, cw - 6, h * 0.042, c[1] * (if on then 0.75 else 0.18), c[2] * (if on then 0.75 else 0.18), c[3] * (if on then 0.75 else 0.18), 0.95, 9)
        text(split + cw * (i - 0.5), dy + h * 0.008, l.name, h * 0.022, WHITE, if on then 1 else 0.6, 2, 1)
    end
    local s = SONGS[menu.at]
    local scores = menu.best[s.id]
    local best = if scores then scores[LEVEL.id][1] else 0
    local about = if LEVEL.id == "watch" then "Sit back: the band plays the song by itself, without notes"
        elseif s.id ~= SONG_ID then string.format("%.0f beats a minute", s.bpm)
        else string.format("%.0f beats a minute, %d notes, %.1f a second.  %s", s.bpm, #TRACK.notes, #TRACK.notes / TRACK.length, if best > 0 then "Your best: " .. commas(best) else "Not played yet")
    text(split, dy + h * 0.054, about, h * 0.020, WHITE, 0.95, 1, 0)
    text(split, dy + h * 0.084, "Controller: " .. LAYOUTS[layout].name .. ".  Overdrive: " .. LAYOUTS[layout].labels[5] .. "     Keys: " .. table.concat(KEY_SETS[key_set].keys, " "), h * 0.0175, OVER_RGB, 0.95, 1, 0)
    text(split, dy + h * 0.116, "Up / Down song (hold to run)     L1 / R1 or Q / E station     Left / Right difficulty     Enter or Cross plays", h * 0.0165, SOFT, 0.8, 1, 0)
    text(split, dy + h * 0.140, "Triangle or F favorite     Square or Tab controller buttons     7 or Circle closes", h * 0.0165, SOFT, 0.8, 1, 0)
end

local function draw_tour(w: number, h: number)
    local p = PLACES[tour.at]
    if not p then
        return
    end
    local bw, bh = h * 0.86, h * 0.135
    local x, y = w * 0.5 - bw * 0.5, h * 0.03
    rect(x, y, bw, bh, 0.04, 0.03, 0.09, 0.85, 14)
    text(w * 0.5, y + h * 0.012, string.format("Place %d of %d:  %s", tour.at, #PLACES, p.name), h * 0.028, PINK, 1, 2, 1)
    if tour.note ~= "" then
        text(w * 0.5, y + h * 0.062, tour.note, h * 0.024, WHITE, 1, 2, 1)
        return
    end
    text(w * 0.5, y + h * 0.050, "Good stage? Stand where the singer should be and face the crowd's side.", h * 0.0195, WHITE, 0.95, 1, 1)
    text(w * 0.5, y + h * 0.078, "8 keep     9 skip     7 end the tour", h * 0.020, OVER_RGB, 1, 2, 1)
    text(w * 0.5, y + h * 0.105, "Controller: hold L1 + R1, then D-pad right keeps, left skips, down ends", h * 0.0175, SOFT, 0.9, 1, 1)
end

-- With frame generation the pictures of one game frame are drawn in one burst, 1-2 ms apart, but shown
-- evenly spaced. Notes placed by the time of drawing would stand still for two pictures and then jump.
-- So each picture gets an evenly spaced time, which follows the real clock on average.
local pace = { shown = 0.0, last = 0.0, step = 0.0, n = 0, times = {} :: { number } }
-- ViceLuau runs one HUD callback per script frame. Filter short jitter
-- without averaging across 24 game frames when the update rate changes.
local PACE_WINDOW = if kero then 4 else 24
local function picture_time(t: number): number
    if t - pace.last > 0.25 then -- the first picture, or after a freeze
        pace.n, pace.step, pace.shown = 0, 0, t
    end
    pace.last = t
    local slot = pace.n % PACE_WINDOW + 1
    if pace.n >= PACE_WINDOW then
        pace.step = (t - pace.times[slot]) / PACE_WINDOW
    end
    pace.times[slot] = t
    pace.n += 1
    if pace.step == 0 then
        pace.shown = t
        return t
    end
    pace.shown += pace.step
    local off = t - pace.shown
    if kero then
        pace.shown = t - math.clamp(off * 0.6, -0.006, 0.006)
    else
        pace.shown += if math.abs(off) > 0.1 then off else off * 0.05
    end
    return pace.shown
end

-- Pictures go on being drawn in the pause menu, but the scripts stand still there: that is how we know
local alive_at = clock()
vise.on_tick(function()
    while true do
        alive_at = clock()
        vise.wait(0)
    end
end)

local function draw_hud()
    local w, h = vise.ui.viewport_size()
    if w <= 0 then
        return
    end
    local t0 = clock()
    -- The game also stands still for a moment now and then, and what you play from must not vanish then. Only when a
    -- button that opens a menu was just pressed is it surely the menu.
    if vise.input.pad_is_down("OPTIONS") or vise.input.pad_is_down("SHARE") or vise.input.pad_is_down("TOUCHPAD") or vise.input.is_down("ESC") or vise.input.is_down("P") then
        real.menu_at = t0
    end
    if t0 - alive_at > (if ui.mode == "loading" then 1.5 elseif ui.mode == "song" and t0 - (real.menu_at or -9) > 1.5 then 0.75 else 0.25) then
        return
    end
    if kero and ui.mode ~= "song" then kero.resetHudStats() end
    local shown = picture_time(t0)
    if ui.mode == "song" then
        if perf.pictures > 0 and #perf.moves < 40000 then
            table.insert(perf.moves, (shown - perf.shown_last) * 1000)
        end
        perf.shown_last = shown
        perf.pictures += 1
        local now = song_now(shown) or real.from -- the road is there while the sound is still on its way
        if now and LEVEL.id ~= "watch" then
            draw_highway(w, h, now + offsets.picture / 1000)
        elseif now and now < TRACK.first_beat + 6 then
            text(w * 0.5, h * 0.86, TRACK.title, h * 0.034, WHITE, math.clamp(TRACK.first_beat + 6 - now, 0, 1), 2, 1)
        end
        real.screens.draw_exit(w, h, ui.pad, real.exit_share or 0, real.break_button())
        local drawMs = (clock() - t0) * 1000
        perf.draw_ms += drawMs
        if kero then kero.hudStats(t0, drawMs, engine.state, say) end
    elseif ui.mode == "results" and (busy or t0 < ui.note_until) then
        draw_results(w, h)
    elseif ui.mode == "menu" then
        draw_menu(w, h)
    elseif ui.mode == "songs" or (ui.mode == "loading" and real.leaving and t0 - real.leaving < 0.4) then
        real.page.draw(w, h)
    elseif ui.mode == "break" or ui.mode == "controls" then
        real.screens.draw(w, h)
    elseif ui.mode == "tour" and tour.on then
        draw_tour(w, h)
    elseif (ui.mode == "off" or ui.mode == "results") and real.near and real.focus.a > 0.01 then
        real.focus.draw(w, h)
    elseif ui.mode == "off" and real.near and not native.prompt_works and real.prompted then
        local bw, bx = h * 0.62, w * 0.5
        rect(bx - bw * 0.5, h * 0.80, bw, h * 0.092, 0.04, 0.03, 0.09, 0.82, 14)
        text(bx, h * 0.810, tr("Open Mic") .. " / " .. tr(real.near.name), h * 0.025, PINK, 1, 2, 1)
        text(bx, h * 0.850, if vise.input.pad_connected() then tr("Press Cross or A to play") else tr("Press E to play"), h * 0.0195, WHITE, 1, 1, 1)
    elseif ui.mode == "timing" then
        local now = song_now(shown)
        if now and timing.eye then
            draw_eye_round(w, h, now)
        end
        text(w * 0.5, h * 0.74, `{timing.taps} taps`, h * 0.024, WHITE, 0.8, 1, 1)
    end
    -- The curtain. It never stays down for long, whatever goes wrong.
    local since = t0 - ui.curtain_at
    local dark = if ui.curtain then (if since < 30 then math.min(1, since / 0.35) else 0) else math.max(0, 1 - since / 0.5)
    if dark > 0 then
        rect(0, 0, w, h, 0, 0, 0.01, dark)
        if ui.mode == "tour" and tour.on then
            draw_tour(w, h)
        elseif ui.mode == "loading" or (ui.mode == "song" and not ui.curtain and t0 - real.song_at < 1) then -- fades into the song
            real.screens.draw_loading(w, h, dark, real.page.pad == true) -- what you chose the song with
        end
    end
    if ui.mode == "off" and t0 < ui.note_until and #ui.lines > 0 then -- why there is no song, where the game tells you what to do
        real.look.begin(h)
        local L = real.look
        local s = ui.lines[#ui.lines]
        local nw, a = L.wide("body", 17, s) + 28 * L.u, math.min(1, (ui.note_until - t0) / 0.4)
        L.card(w / 2 - nw / 2, 620 * L.u, nw, 36 * L.u, a)
        L.put("body", 17, w / 2, 638 * L.u, s, L.LIGHT, a, 1)
    end
    if ui.mode == "timing" then
        local px = h * 0.020
        rect(px, px, h * 0.74, px * 1.5 * (#ui.lines + 2) + px * 1.6, 0.04, 0.03, 0.09, 0.80, 10)
        text(px * 2, px * 1.7, ui.title, px * 1.15, { 1.0, 0.55, 0.85 }, 1, 2, 0)
        text(px * 2, px * 3.3, ui.caption, px, WHITE, 1, 1, 0)
        for i, l in ipairs(ui.lines) do
            text(px * 2, px * (3.6 + 1.5 * i), l, px * 0.92, SOFT, 0.95, 0, 0)
        end
    end
end

-- VISE drops a HUD callback for good after one error, so none may get out of it.
local hud_failed = false
real.pictures = string.split("road ui/back ui/shade ui/line ui/chosen ui/slant_left ui/slant_right ui/heart ui/star ui/mic ui/pad_cross ui/pad_circle ui/pad_square ui/pad_triangle ui/pad_up ui/pad_down ui/pad_left ui/pad_right", " ")
vise.ui.on_hud(function()
    local _, high = vise.ui.viewport_size()
    if high and high > 0 and ui.mode ~= "song" and (not real.fonts_made or math.abs(high - real.fonts_h) > high * 0.02 and real.fonts_again < 1) then
        real.fonts_again = if real.fonts_made then real.fonts_again + 1 else 0 -- another resolution: once more, there is no room for a third
        real.fonts_h = high
        real.make_fonts(high)
        real.effects.prepare()
    end
    if highway and highway.warm then
        local ok, err = pcall(highway.warm, roadFar / roadBottom, MULT_RGB, OVER_RGB, STAR)
        if not ok then
            highway.warm = nil
            say("HUD cache unavailable: " .. tostring(err))
        end
    end
    if real.pictures[1] then -- our pictures are read long before they are needed, one at a time
        pcall(vise.ui.draw_image, "festival/" .. table.remove(real.pictures) .. ".png", 0, 0, 1, 1, 1, 1, 1, 0.004)
    end
    local at = if stage.open then stage.spot else real.near
    real.look.rows_below = if at and at.dance then 1 else 0
    local ok, err = pcall(draw_hud)
    if not ok and not hud_failed then
        hud_failed = true
        say("ERROR while drawing: " .. tostring(err))
    end
end)

vise.on_tick(function() -- once: the radio's songs are looked for while you are still on your way to a stage
    if not real.asked then
        real.asked = clock()
        for i = 1, 60 do -- a search goes on without being asked
            real.ask_radio(i % 5 == 0)
            if real.radio.state == "ready" then
                break
            end
            vise.wait(2000)
        end
    end
end)

say(string.format("ready: %d songs, %d game actions blocked while playing%s", #SONGS, #blocked, if real.debug then "; the number row has our tools" else ""))
