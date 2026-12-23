-- the wheel: hold X, point the stick at an entry, let go of X to use it. LB / RB switch between emotes and quick
-- messages, B closes it. Plain Y and L + X / L + Y belong to the dances, R + X to the taunts: those are left alone.
-- Emotes are in emotes.lua (made by scripts/world/make_emotes.py), each standing and sitting.

ACT_PLAZA_EMOTE = allocate_mario_action(ACT_GROUP_STATIONARY | ACT_FLAG_STATIONARY)   -- arg: emote + 100 * seat

local PHRASES = { "Hello!", "Follow me!", "Let's dance!", "Come sit with me!", "Haha!", "Okay!", "Be right back!", "Bye bye!" }
local SOUNDS = { laugh = CHAR_SOUND_HAHA, cheer = CHAR_SOUND_YAHOO }

local wheel = nil           -- { pick = 1..8 or nil } while open
local page = 1              -- 1 emotes, 2 messages; kept for next time
local clock, lastSaid = 0, -10

---------------------------------------------------------------------------------------------------------------
-- quick messages: sent by number; every console shows the bubble itself

local function show_phrase(i, n)
    local text = PHRASES[n]
    if not text or not gNetworkPlayers[i].connected then return end
    plaza_say(i, text)
    if plaza_in() then
        djui_chat_message_create(network_get_player_text_color_string(i) .. gNetworkPlayers[i].name .. "\\#dcdcdc\\: " .. text)
    end
end

local function say_phrase(n)
    if clock - lastSaid < 0.7 then return end
    lastSaid = clock
    show_phrase(0, n)
    network_send(true, { plazaPhrase = n, from = gNetworkPlayers[0].globalIndex })
end
_G.plazaPhrase = say_phrase                            -- for tests

hook_event(HOOK_ON_PACKET_RECEIVE, function(d)
    if not d.plazaPhrase or not d.from then return end
    local i = network_local_index_from_global(d.from)
    if i and i > 0 and i < MAX_PLAYERS then show_phrase(i, d.plazaPhrase) end
end)

---------------------------------------------------------------------------------------------------------------
-- emotes

local function act_plaza_emote(m)
    local e = PLAZA_EMOTES and PLAZA_EMOTES[m.actionArg % 100]
    local k = plaza_seat_of(m)
    local s = k and PLAZA_SEATS and PLAZA_SEATS[k]
    if not e or (k and not s) then return set_mario_action(m, ACT_IDLE, 0) end
    if m.playerIndex == 0 then
        if m.actionTimer > 4 then
            if (m.input & INPUT_A_PRESSED) ~= 0 then return set_mario_action(m, ACT_JUMP, 0) end
            if (m.input & (INPUT_B_PRESSED | INPUT_Z_PRESSED | INPUT_NONZERO_ANALOG)) ~= 0 then
                return set_mario_action(m, ACT_IDLE, 0)
            end
        end
        if not s and (m.input & INPUT_OFF_FLOOR) ~= 0 then return set_mario_action(m, ACT_FREEFALL, 0) end
        if m.actionTimer >= e.frames then
            if s then return set_mario_action(m, ACT_PLAZA_SIT, k) end
            return set_mario_action(m, ACT_IDLE, 0)
        end
    end
    if s then
        m.pos.x, m.pos.y, m.pos.z = s.x, s.y, s.z
        m.vel.x, m.vel.y, m.vel.z = 0, 0, 0
        m.forwardVel = 0
        m.faceAngle.y = s.yaw
        local gfx = m.marioObj.header.gfx
        gfx.pos.x, gfx.pos.y, gfx.pos.z = s.x, s.y, s.z
        gfx.angle.x, gfx.angle.y, gfx.angle.z = 0, s.yaw, 0
    else
        stationary_ground_step(m)
    end
    if m.actionTimer == 1 and SOUNDS[e.id] then play_character_sound(m, SOUNDS[e.id]) end
    set_mario_animation(m, MARIO_ANIM_A_POSE)
    smlua_anim_util_set_animation(m.marioObj, (s and "plaza_sit_" or "plaza_stand_") .. e.id)
    set_anim_to_frame(m, math.min(m.actionTimer, e.frames - 1))
    m.marioBodyState.handState = e.hand
    if e.happy then m.marioBodyState.eyeState = MARIO_EYES_DEAD + 1 end    -- Blue Archive's smile; plain open eyes on others
    m.actionTimer = m.actionTimer + 1
    return 0
end
hook_mario_action(ACT_PLAZA_EMOTE, act_plaza_emote)

local function start_emote(n)
    local m = gMarioStates[0]
    if not PLAZA_EMOTES or not PLAZA_EMOTES[n] then return false end
    local k = plaza_seat_of(m)
    local walking = m.action == ACT_WALKING or m.action == ACT_DECELERATING or m.action == ACT_BRAKING
    if not k and not walking and ((m.action & ACT_FLAG_STATIONARY) == 0 or (m.action & ACT_FLAG_AIR) ~= 0) then
        return false
    end
    m.forwardVel = 0
    set_mario_action(m, ACT_PLAZA_EMOTE, n + 100 * (k or 0))
    return true
end
plaza_emote = start_emote                               -- for vending.lua
_G.plazaEmote = start_emote                            -- for tests

---------------------------------------------------------------------------------------------------------------
-- the wheel's controls and picture

local function close()
    wheel = nil
    plaza_menu_open = false
    plaza_take_stick()
end

-- entry 1 is at the top, the rest go round clockwise
local function pick_from_stick(x, y)
    if x * x + y * y < 32 * 32 then return nil end
    return math.floor(math.deg(math.atan(x, y)) / 45 + 0.5) % 8 + 1
end

local function wheel_frame(m)
    clock = clock + 1 / 30
    local c = m.controller
    if not wheel then
        if not plaza_in() or plaza_menu_open or (c.buttonPressed & X_BUTTON) == 0
            or (plaza_down(c) & (L_TRIG | R_TRIG)) ~= 0 or is_game_paused() then return end
        wheel = {}
        plaza_menu_open = true
    end
    local down, pressed = plaza_down(c), c.buttonPressed
    local p = pick_from_stick(c.stickX, c.stickY)
    if p and p ~= wheel.pick then
        wheel.pick = p
        play_sound(SOUND_MENU_CHANGE_SELECT, gGlobalSoundSource)
    end
    if (pressed & (L_TRIG | R_TRIG)) ~= 0 then
        page = 3 - page
        play_sound(SOUND_MENU_CHANGE_SELECT, gGlobalSoundSource)
    end
    -- the character stands still meanwhile
    c.stickX, c.stickY, c.stickMag = 0, 0, 0
    plaza_take(c, X_BUTTON | L_TRIG | R_TRIG | A_BUTTON | B_BUTTON | Z_TRIG)
    if (pressed & B_BUTTON) ~= 0 or not plaza_in() or is_game_paused() then
        close()
    elseif (down & X_BUTTON) == 0 then
        local n = wheel.pick
        close()
        if n and page == 1 then start_emote(n) elseif n then say_phrase(n) end
    end
end

hook_event(HOOK_BEFORE_MARIO_UPDATE, function(m)
    if m.playerIndex ~= 0 then return end
    wheel_frame(m)
end)

hook_event(HOOK_ON_HUD_RENDER, function()
    if not wheel then return end
    djui_hud_set_resolution(RESOLUTION_DJUI)
    djui_hud_set_font(FONT_NORMAL)
    local sw, sh = djui_hud_get_screen_width(), djui_hud_get_screen_height()
    local s = sh / 720
    local cx, cy = sw / 2, sh * 0.47
    local bw, bh = 176 * s, 46 * s
    for n = 1, 8 do
        local a = (n - 1) * math.pi / 4
        local x, y = cx + math.sin(a) * 260 * s, cy - math.cos(a) * 165 * s
        local emote = PLAZA_EMOTES and PLAZA_EMOTES[n]
        local text = PHRASES[n]
        if page == 1 then text = emote and emote.title or "-" end
        local on = wheel.pick == n
        if on then djui_hud_set_color(255, 208, 80, 240) else djui_hud_set_color(20, 26, 44, 185) end
        djui_hud_render_rect(x - bw / 2, y - bh / 2, bw, bh)
        if on then djui_hud_set_color(30, 26, 20, 255) else djui_hud_set_color(255, 255, 255, 255) end
        local ts = math.min(0.95 * s, (bw - 14 * s) / djui_hud_measure_text(text))
        djui_hud_print_text(text, x - djui_hud_measure_text(text) * ts / 2, y - 16 * ts, ts)
    end
    local function middle(text, y, scale, g)
        djui_hud_set_color(g, g, g, 255)
        djui_hud_print_text(text, cx - djui_hud_measure_text(text) * scale * s / 2, cy + y * s, scale * s)
    end
    djui_hud_set_color(20, 26, 44, 185)
    djui_hud_render_rect(cx - 134 * s, cy - 54 * s, 268 * s, 108 * s)
    middle(page == 1 and "Emotes" or "Messages", -46, 1.1, 255)
    middle("LB / RB: " .. (page == 1 and "messages" or "emotes"), -8, 0.8, 225)
    middle("Let go of X: use   B: close", 20, 0.72, 225)
    djui_hud_set_color(255, 255, 255, 255)
end)
