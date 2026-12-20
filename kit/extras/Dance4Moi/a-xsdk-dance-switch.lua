-- 360 port add-on for Dance4Moi (private; goes into the Dance4Moi folder, loads before its files).
-- Dance4Moi picks a dance with the chat command /d <number>, and the 360 build has no chat typing.
-- This lets the controller do it: L + Y = next dance, L + X = previous dance; either starts dancing at once.
-- It calls Dance4Moi's own /d handler, so the dance list, checks and "Dance set to ..." message are the mod's.

local danceCommand = nil
local realHookChatCommand = hook_chat_command

-- catch the /d handler as Dance4Moi registers it (same mod, so same globals)
hook_chat_command = function(name, description, fn)
    if name == "d" or (name == "dance" and danceCommand == nil) then danceCommand = fn end
    return realHookChatCommand(name, description, fn)
end

local count = 0     -- number of dances, found on first use
local current = 1

-- call /d <n> with the mod's replies caught; returns the dance's name, or nil when <n> is not a dance
local function set_dance(n)
    local name = nil
    djui_chat_message_create = function(msg)
        local found = string.match(msg, "set to (.*)$")
        if found then name = found end
    end
    danceCommand(tostring(n))
    djui_chat_message_create = nil   -- back to the real one
    return name
end

local function count_dances()
    count = 0
    while count < 200 and set_dance(count + 1) do count = count + 1 end
    set_dance(current)
    print("dance switch: " .. count .. " dances")
end

hook_event(HOOK_BEFORE_MARIO_UPDATE, function(m)
    if m.playerIndex ~= 0 or danceCommand == nil then return end
    local c = m.controller
    if (c.buttonDown & L_TRIG) == 0 then return end
    local step = 0
    if (c.buttonPressed & Y_BUTTON) ~= 0 then step = 1 elseif (c.buttonPressed & X_BUTTON) ~= 0 then step = -1 end
    if step == 0 then return end

    if m.action == ACT_CUSTOM_DANCE then set_mario_action(m, ACT_IDLE, 0) end
    if count == 0 then count_dances() end
    if count == 0 then return end
    current = (current - 1 + step) % count + 1
    local name = set_dance(current) or "?"
    djui_chat_message_create("Dance " .. current .. " of " .. count .. ": " .. name)
    print("dance switch: dance " .. current .. " " .. name)

    -- Dance4Moi starts the dance on Y; make X do the same here
    c.buttonPressed = (c.buttonPressed | Y_BUTTON) & ~X_BUTTON
end)
