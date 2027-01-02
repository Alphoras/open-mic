-- The game's own prompt at the bottom right ("PLAY OPEN MIC"), through VISE.
local Native = {}
local tr = require("festival_locale")

function Native.new(say: (string) -> (), call: any): any
    local N = { prompt_works = vise.gameui ~= nil and vise.gameui.prompt ~= nil, up = false, still = true }
    local clock = vise.time.clock
    local shown, failed, again_at = nil :: any, 0, 0.0
    local was_up, said = false, false
    local seen_enabled, off_since = false, nil :: number?
    local CONTEXT = 0x5181713D -- INPUT_CONTEXT_A, the action the prompt listens to

    -- With a drink in the hand the game can switch its prompts off. Then it is asked to leave ours on, one way after the
    -- other. Nothing of our own is ever drawn in its place; the button is read either way.
    local WAYS = {
        { "switching it on", function(id: number)
            vise.native.call("HUD::_UI_PROMPT_SET_ENABLED", "i32,b->", id, true)
            vise.native.call("HUD::_UI_PROMPT_SET_VISIBLE", "i32,b->", id, true)
        end },
        { "allowing its kind", function(_: number)
            call("HUD::_UI_PROMPT_ALLOW_PROMPT_TYPE", "i32,b->", 7, true)
            call("HUD::_UI_PROMPT_ALLOW_PROMPT_TYPE", "i32,b->", 17, true)
        end },
    }
    local helped, state_said = 0, ""
    local function keep_on(id: number, enabled: boolean, busy_hand: boolean)
        local state = string.format("%s, hands %s", if enabled then "on" else "off", if busy_hand then "full" else "free")
        if state ~= state_said then
            state_said = state
            say("the game's prompt is " .. state .. (if helped > 0 then " (after " .. WAYS[helped][1] .. ")" else ""))
        end
        if enabled then
            off_since = nil
        elseif seen_enabled or busy_hand then
            off_since = off_since or clock()
            helped = if clock() - off_since < 0.15 then 0 elseif clock() - off_since < 0.7 then 1 else 2
        end
        for i = 1, helped do -- also once it is on again: some of it may last one frame only
            pcall(WAYS[i][2], id)
        end
    end

    -- Every tick: should the prompt be there? Returns true once when it was pressed.
    -- The game's own "just pressed" is true for a single frame, and scripts do not run on every frame. So it is also
    -- asked whether the button is down now, which lasts as long as your finger does.
    function N.prompt(want: boolean, busy_hand: boolean?): boolean
        if not want then
            off_since, helped = nil, 0
        end
        if not N.prompt_works then -- festival.luau draws a line of its own then
            local input = vise.input
            local held = input.is_down("E") or input.pad_is_down("CROSS")
            local fresh = want and held and was_up
            was_up = not held
            return fresh
        end
        if not want then
            if shown then
                pcall(vise.gameui.prompt_hide, shown)
                shown = nil
            end
            N.up = false
            return false
        end
        if not shown then
            if clock() < again_at then
                return false
            end
            again_at = clock() + 1
            local ok, id, why = pcall(vise.gameui.prompt, tr("PLAY OPEN MIC"))
            if ok and type(id) == "number" then
                shown, was_up, N.up = id, false, true
                if failed >= 0 then
                    failed = -1
                    say("the game's own prompt is up")
                end
            else
                failed += 1
                if failed >= 5 or failed == 0 then
                    N.prompt_works = false
                    say("no prompt from the game (" .. tostring(if ok then why else id) .. "): a line of our own instead")
                end
            end
            return false
        end
        local ok, just, why = pcall(vise.gameui.prompt_pressed, shown)
        if not ok or (not just and why) then -- gone
            shown, N.up = nil, false
            return false
        end
        local okd, down = pcall(vise.native.call, "HUD::_UI_PROMPT_IS_PRESSED", "i32->b", shown)
        local oke, enabled = pcall(vise.native.call, "HUD::_UI_PROMPT_IS_PROMPT_ENABLED", "i32->b", shown)
        if oke then
            seen_enabled = seen_enabled or enabled == true
            keep_on(shown, enabled == true, busy_hand == true)
        end
        local okc, action = pcall(vise.native.call, "PAD::IS_CONTROL_PRESSED", "i32,u32->b", 0, CONTEXT)
        -- Whatever the game makes of the button (a sip, for one), it also counts when it is simply pressed.
        -- Not on the run, where Cross is the sprint.
        local input = vise.input
        local plain = input.is_down("E") or input.just_pressed("E") or (N.still and (input.pad_is_down("CROSS") or input.pad_just_pressed("CROSS")))
        local held = (okd and down == true) or (okc and action == true) or plain
        if not held then -- a button that was already down when the prompt came does not count
            was_up = true
        end
        if just == true or (held and was_up) then
            if not said then
                said = true
                say("the prompt was pressed; seen by " .. (if just == true then "the game's own signal" else "the button being down"))
            end
            pcall(vise.gameui.prompt_hide, shown)
            shown, N.up = nil, false
            again_at = clock() + 1
            return true
        end
        return false
    end
    vise.on_unload(function(reason)
        if reason ~= "shutdown" then
            pcall(N.prompt, false)
        end
    end)
    return N
end

return Native
