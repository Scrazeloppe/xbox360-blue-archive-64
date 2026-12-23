-- a close-up of your own character: D-pad up goes to head and shoulders, then to the face, then back. The right stick
-- turns round the character. The game's own camera never comes nearer than 750 units; when it's low it is pushed in by
-- the floor instead, and looks up from below. This one stays level with the face and narrows the view, like a zoom lens.
-- Only on this console; walking off ends it.

local SHOTS = {
    { dist = 250, fov = 34, up = -4 },             -- head and shoulders
    { dist = 230, fov = 20, up = 14 },             -- the face
}
local BLEND = 9                                    -- frames from the game's camera to the close-up

local shot = 0                                     -- 0: off
local turn, tilt = 0, 0                            -- where the camera is round the character
local at = nil                                     -- the smoothed point it looks at
local from, blend, dist, fov, view = nil, 0, 0, 0, 0
local hint = 0
local head = { x = 0, y = 0, z = 0 }

_G.plazaZoom = function() return shot end          -- for tests

local function stop()
    if shot == 0 then return end
    shot = 0
    at = nil
    set_override_fov(0)
    camera_unfreeze()
end

local function start(m)
    from = { p = { x = gLakituState.pos.x, y = gLakituState.pos.y, z = gLakituState.pos.z },
             f = { x = gLakituState.focus.x, y = gLakituState.focus.y, z = gLakituState.focus.z } }
    -- from the front; a little to the side when seated, or the umbrella's pole would be in the way
    turn = m.faceAngle.y + (m.action == ACT_PLAZA_SIT and 0x1200 or 0x0500)
    tilt = 0x0300
    blend, dist, fov, view = 0, SHOTS[1].dist, SHOTS[1].fov, 45
    hint = 150
    camera_freeze()
end

local function other_menu()
    local cs = _G.charSelect
    return plaza_menu_open or is_game_paused() or (cs and cs.is_menu_open and cs.is_menu_open())
end

hook_event(HOOK_BEFORE_MARIO_UPDATE, function(m)
    if m.playerIndex ~= 0 then return end
    if not plaza_in() then stop(); return end
    -- Character Select remembers the field of view it sees here and brings it back when its menu closes: let it see the
    -- normal one. The close-up's is set again in HOOK_MARIO_UPDATE: our mod comes after it there (alphabetical order).
    if shot > 0 then set_override_fov(0) end
    local c = m.controller
    if other_menu() then
        if not plaza_menu_open and not is_game_paused() then stop() end       -- choosing a character has its own camera
        return
    end
    local still = (m.action & (ACT_FLAG_MOVING | ACT_FLAG_AIR)) == 0
    if shot > 0 and not still then stop(); return end
    if (c.buttonPressed & U_JPAD) ~= 0 and still and (shot > 0 or not camera_is_frozen()) then
        plaza_take(c, U_JPAD)
        if shot == 0 then start(m) end
        if shot == #SHOTS then stop() else shot = shot + 1 end
        play_sound(SOUND_MENU_CLICK_CHANGE_VIEW, gGlobalSoundSource)
    end
    if shot == 0 then return end
    -- the right stick, or the C buttons when it is set to those
    local x, y = c.extStickX, c.extStickY
    if math.abs(x) < 16 then x = (c.buttonDown & R_CBUTTONS) ~= 0 and 64 or (c.buttonDown & L_CBUTTONS) ~= 0 and -64 or 0 end
    if math.abs(y) < 16 then y = (c.buttonDown & U_CBUTTONS) ~= 0 and 64 or (c.buttonDown & D_CBUTTONS) ~= 0 and -64 or 0 end
    if camera_config_is_x_inverted() then x = -x end
    if camera_config_is_y_inverted() then y = -y end
    turn = turn + x * 9
    tilt = math.max(-0x0600, math.min(0x1C00, tilt + y * 5))
    plaza_take(c, U_CBUTTONS | D_CBUTTONS | L_CBUTTONS | R_CBUTTONS)
end)

hook_event(HOOK_MARIO_UPDATE, function(m)
    if m.playerIndex == 0 and shot > 0 then set_override_fov(view) end
end)

hook_event(HOOK_UPDATE, function()
    if shot == 0 or not plaza_in() then return end
    local m, s = gMarioStates[0], SHOTS[shot]
    if not m.marioObj then return end
    get_mario_anim_part_pos(m, MARIO_ANIM_PART_HEAD, head)
    local gx, gy, gz = head.x, head.y + s.up, head.z
    if not at then at = { x = gx, y = gy, z = gz } end
    -- follows the head softly: with every nod it would make the picture shake
    at.x, at.y, at.z = at.x + (gx - at.x) * 0.2, at.y + (gy - at.y) * 0.2, at.z + (gz - at.z) * 0.2
    dist, fov = dist + (s.dist - dist) * 0.3, fov + (s.fov - fov) * 0.3
    blend = math.min(BLEND, blend + 1)
    local a = math.floor(turn) & 0xFFFF
    local k = blend / BLEND
    k = k * k * (3 - 2 * k)
    local flat = dist * coss(tilt)
    local px, py, pz = at.x + sins(a) * flat, math.max(m.floorHeight + 20, at.y + sins(tilt) * dist), at.z + coss(a) * flat
    local l = gLakituState
    vec3f_set(l.pos, from.p.x + (px - from.p.x) * k, from.p.y + (py - from.p.y) * k, from.p.z + (pz - from.p.z) * k)
    vec3f_set(l.focus, from.f.x + (at.x - from.f.x) * k, from.f.y + (at.y - from.f.y) * k, from.f.z + (at.z - from.f.z) * k)
    view = 45 + (fov - 45) * k
    if hint > 0 then hint = hint - 1 end
end)

hook_event(HOOK_ON_LEVEL_INIT, stop)

hook_event(HOOK_ON_HUD_RENDER, function()
    if shot == 0 or hint == 0 then return end
    djui_hud_set_resolution(RESOLUTION_DJUI)
    djui_hud_set_font(FONT_NORMAL)
    local sw, sh = djui_hud_get_screen_width(), djui_hud_get_screen_height()
    local s = sh / 720
    local t = shot < #SHOTS and "D-pad up: closer   Right stick: turn" or "D-pad up: back   Right stick: turn"
    local w = djui_hud_measure_text(t) * s
    djui_hud_set_color(0, 0, 0, 140)
    djui_hud_render_rect(sw / 2 - w / 2 - 12 * s, sh - 134 * s, w + 24 * s, 38 * s)
    djui_hud_set_color(255, 255, 255, 255)
    djui_hud_print_text(t, sw / 2 - w / 2, sh - 130 * s, s)
end)