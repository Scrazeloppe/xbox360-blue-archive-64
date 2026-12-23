-- the jukebox by the stage: Z in front of it opens a list of My Dances' songs; the one picked plays for everyone in
-- the plaza until someone changes or stops it. My Dances does the playing (it has the song files): it asks
-- _G.myDanceJukebox(). A dance on the stage is heard instead while it lasts.
-- Shared by all players: gGlobalSyncTable.plazaJukebox = "<song id>|<area timer at its start>|<who>", or "" for none.

local REACH = 190
local menu = nil            -- { list = {...}, at = n, wait = frames } while open
local near = false
local frames = 0            -- since arriving: the shared timer needs a moment to arrive from the others

hook_event(HOOK_ON_LEVEL_INIT, function() frames = 0 end)
hook_event(HOOK_UPDATE, function() frames = frames + 1 end)

local function songs() return _G.myDances and _G.myDances.songs and _G.myDances.songs() or {} end

local function state()
    local s = gGlobalSyncTable.plazaJukebox
    if type(s) ~= "string" then return nil end
    local id, start, who = s:match("^(.-)|(%d+)|(%d+)$")
    return id, tonumber(start), tonumber(who)
end

local function title(id)
    for _, s in ipairs(songs()) do
        if s.id == id then return s.title end
    end
end

local function choose(id)
    if id then
        gGlobalSyncTable.plazaJukebox = string.format("%s|%d|%d", id, get_network_area_timer(), gNetworkPlayers[0].globalIndex)
    else
        gGlobalSyncTable.plazaJukebox = ""
    end
end

hook_on_sync_table_change(gGlobalSyncTable, "plazaJukebox", 0, function(_, old, new)
    if not plaza_in() or old == new then return end
    local id, _, who = state()
    if id and title(id) then
        local i = network_local_index_from_global(who)
        local name = "Someone"
        if i and i < MAX_PLAYERS and gNetworkPlayers[i].connected then name = gNetworkPlayers[i].name end
        djui_chat_message_create("\\#ffe080\\Jukebox\\#dcdcdc\\: " .. title(id) .. " (picked by " .. name .. "\\#dcdcdc\\)")
    elseif new == "" and old and old ~= "" then
        djui_chat_message_create("\\#ffe080\\Jukebox\\#dcdcdc\\: stopped")
    end
end)

_G.myDanceJukebox = function()
    if not plaza_in() or frames < 45 or not PLAZA_JUKEBOX then return nil end
    local id, start = state()
    if not id then return nil end
    local m, j = gMarioStates[0], PLAZA_JUKEBOX
    local dx, dz = m.pos.x - j.x, m.pos.z - j.z
    local d = math.sqrt(dx * dx + dz * dz)
    return id, math.max(0, get_network_area_timer() - start) / 30, math.max(0.3, math.min(0.8, 1 - (d - 1200) / 3500))
end

local function in_front(m)
    local j = PLAZA_JUKEBOX
    if not j then return false end
    local dx, dz = m.pos.x - j.x, m.pos.z - j.z
    return dx * dx + dz * dz < REACH * REACH and m.pos.y < j.y + 100
end

local function close()
    menu = nil
    plaza_menu_open = false
    plaza_take_stick()
end

local function open_menu()
    local list = {}
    for _, s in ipairs(songs()) do list[#list + 1] = s end
    if #list == 0 then
        djui_chat_message_create("\\#ffe080\\Jukebox\\#dcdcdc\\: no songs. It plays the songs of the My Dances mod.")
        return
    end
    local now = state()
    list[#list + 1] = { title = "Stop the music" }
    menu = { list = list, at = 1, wait = 0 }
    for i, s in ipairs(list) do
        if now and s.id == now then menu.at = i end
    end
    plaza_menu_open = true
    play_sound(SOUND_MENU_MESSAGE_APPEAR, gGlobalSoundSource)
end

hook_event(HOOK_BEFORE_MARIO_UPDATE, function(m)
    if m.playerIndex ~= 0 then return end
    near = false
    if not plaza_in() then
        if menu then close() end
        return
    end
    local c = m.controller
    if not menu then
        if plaza_menu_open or is_game_paused() or not in_front(m) then return end
        if (m.action & ACT_FLAG_STATIONARY) == 0 and m.action ~= ACT_WALKING and m.action ~= ACT_DECELERATING
            and m.action ~= ACT_BRAKING and m.action ~= ACT_CROUCH_SLIDE then return end
        near = true
        -- held counts too: pressed a moment too early, Z only made her crouch here. Not the Z
        -- that closed the menu, until it's let go.
        if (plaza_unused(c) & Z_TRIG) ~= 0 then
            plaza_take(c, Z_TRIG)
            open_menu()
        end
        return
    end
    local pressed, y = c.buttonPressed, c.stickY
    c.stickX, c.stickY, c.stickMag = 0, 0, 0
    plaza_take(c, 0xFFFF & ~START_BUTTON)
    if is_game_paused() then close(); return end
    -- one step per push of the stick, repeating slowly while it's held
    local step = 0
    if math.abs(y) < 30 then
        menu.wait = 0
    elseif menu.wait > 0 then
        menu.wait = menu.wait - 1
    else
        step = y > 0 and -1 or 1
        menu.wait = 8
    end
    if (pressed & U_JPAD) ~= 0 then step = -1 elseif (pressed & D_JPAD) ~= 0 then step = 1 end
    if step ~= 0 then
        menu.at = (menu.at - 1 + step) % #menu.list + 1
        play_sound(SOUND_MENU_CHANGE_SELECT, gGlobalSoundSource)
    end
    if (pressed & A_BUTTON) ~= 0 then
        choose(menu.list[menu.at].id)
        close()
    elseif (pressed & (B_BUTTON | Z_TRIG)) ~= 0 then
        play_sound(SOUND_MENU_MESSAGE_DISAPPEAR, gGlobalSoundSource)
        close()
    end
end)

hook_event(HOOK_ON_HUD_RENDER, function()
    if not menu and not near then return end
    djui_hud_set_resolution(RESOLUTION_DJUI)
    djui_hud_set_font(FONT_NORMAL)
    local sw, sh = djui_hud_get_screen_width(), djui_hud_get_screen_height()
    local s = sh / 720
    if not menu then
        local t = "Z: jukebox"
        local w = djui_hud_measure_text(t) * s
        djui_hud_set_color(0, 0, 0, 140)
        djui_hud_render_rect(sw / 2 - w / 2 - 12 * s, sh - 90 * s, w + 24 * s, 38 * s)
        djui_hud_set_color(255, 255, 255, 255)
        djui_hud_print_text(t, sw / 2 - w / 2, sh - 86 * s, s)
        return
    end
    local ROWS = 8
    local n = #menu.list
    local rows = math.min(ROWS, n)
    local first = math.max(1, math.min(menu.at - ROWS // 2, n - rows + 1))
    local w, h = 440 * s, (rows * 40 + 96) * s
    local x, y = sw / 2 - w / 2, sh * 0.45 - h / 2
    djui_hud_set_color(20, 26, 44, 220)
    djui_hud_render_rect(x, y, w, h)
    djui_hud_set_color(255, 224, 128, 255)
    djui_hud_print_text("Jukebox", x + 18 * s, y + 8 * s, 1.15 * s)
    local now = state()
    for r = 0, rows - 1 do
        local i = first + r
        local e = menu.list[i]
        local ry = y + (54 + r * 40) * s
        if i == menu.at then
            djui_hud_set_color(255, 208, 80, 240)
            djui_hud_render_rect(x + 10 * s, ry, w - 20 * s, 38 * s)
            djui_hud_set_color(30, 26, 20, 255)
        else
            djui_hud_set_color(255, 255, 255, 255)
        end
        local text = e.title .. (now and e.id == now and "  (playing)" or "")
        local ts = math.min(s, (w - 40 * s) / djui_hud_measure_text(text))
        djui_hud_print_text(text, x + 20 * s, ry + 3 * s, ts)
    end
    djui_hud_set_color(210, 210, 210, 255)
    djui_hud_print_text("A: play for everyone   B: close", x + 20 * s, y + h - 34 * s, 0.7 * s)
    djui_hud_set_color(255, 255, 255, 255)
end)
