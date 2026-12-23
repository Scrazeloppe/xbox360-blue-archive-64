-- name: School Plaza
-- description: A hangout plaza to meet up and chat with friends.\n\nGet there through the green pipe ahead of where you start in the castle grounds, or with /plaza.\n\nChat messages show in speech bubbles over the speaker's head.\nZ by a bench or a cafe stool: sit down. Move, jump or punch: stand up.\nHold X: point the stick at an emote or a quick message, let go to use it (LB / RB: switch).\nZ by the jukebox: pick a song for everyone.\nZ by the vending machines: get a drink or a snack, B to have some.\nIt slowly turns from day to night (12 minutes). Skip ahead in the mod menu or with /plazatime.\nWith My Dances on, dance on the stage (L + Y) and everyone in the plaza hears the song.

-- The level comes from levels/school_plaza (made by scripts/world/make_plaza.py). The PC game turns that folder
-- into level_school_plaza_entry.lvl the first time it loads the mod; the console uses the .lvl.
-- layout.lua (written by the same script) has the seats, the stage and the pipe. It is read after this file,
-- so its tables are only used from inside hooks.

LEVEL_SCHOOL_PLAZA = level_register("level_school_plaza_entry", COURSE_NONE, "School Plaza", "plaza", 28000, 0x28, 0x28, 0x28)

ACT_PLAZA_SIT = allocate_mario_action(ACT_GROUP_STATIONARY | ACT_FLAG_STATIONARY)

local GROUNDS_PIPE_X, GROUNDS_PIPE_Z = -1328, 3800      -- in the castle grounds, ahead of Mario's start
local COL_PIPE = smlua_collision_util_get("warp_pipe_seg3_collision_03009AC8")

local function in_plaza(i)
    local np = gNetworkPlayers[i or 0]
    return np.currLevelNum == LEVEL_SCHOOL_PLAZA and np.currAreaIndex == 1
end

plaza_in = in_plaza          -- for wheel.lua and jukebox.lua
_G.plazaIn = in_plaza        -- for the Plaza Album mod

-- the seat a character is on (also while doing an emote there), or nil
function plaza_seat_of(m)
    if m.action == ACT_PLAZA_SIT then return m.actionArg end
    if m.action == ACT_PLAZA_EMOTE and m.actionArg >= 100 then return m.actionArg // 100 end
    return nil
end

local function same_place(i)
    local a, b = gNetworkPlayers[0], gNetworkPlayers[i]
    return a.currLevelNum == b.currLevelNum and a.currAreaIndex == b.currAreaIndex and a.currActNum == b.currActNum
end

local function go_to_plaza() warp_to_level(LEVEL_SCHOOL_PLAZA, 1, 0) end
-- node 0x04: the usual spinning arrival. (0x03 is for players who just died: they land flat on their back)
local function leave_plaza() warp_to_warpnode(LEVEL_CASTLE_GROUNDS, 1, 0, 0x04) end

---------------------------------------------------------------------------------------------------------------
-- buttons used by the plaza. The game works out new presses by comparing with buttonDown from the frame before, so a
-- button simply cleared there counts as pressed again on every frame it's held. So buttonDown is put back after the
-- character's update, and a button that was used stays hidden from the game until it's let go.

local taken, hidden = 0, 0

function plaza_take(c, mask)
    taken = taken | (c.buttonDown & mask)
    hidden = hidden | (c.buttonDown & mask)
    c.buttonPressed = c.buttonPressed & ~mask
    c.buttonDown = c.buttonDown & ~mask
end

-- what is really held, including what is hidden from the game
function plaza_down(c) return c.buttonDown | hidden end

-- held and not used by the plaza already (works whichever file's hooks run first)
function plaza_unused(c) return c.buttonDown & ~taken end

hook_event(HOOK_BEFORE_MARIO_UPDATE, function(m)
    if m.playerIndex ~= 0 or taken == 0 then return end
    local c = m.controller
    local still = (c.buttonDown | hidden) & taken
    taken = 0
    plaza_take(c, still)
    taken = still
end)

hook_event(HOOK_MARIO_UPDATE, function(m)
    if m.playerIndex ~= 0 or hidden == 0 then return end
    m.controller.buttonDown = m.controller.buttonDown | hidden
    hidden = 0
end)

-- the same for the stick: after choosing in a menu it's often still pushed, which would end an emote at once or make
-- the character run off. Ignored until it has been let go once.
local stickHeld = false

function plaza_take_stick() stickHeld = true end

hook_event(HOOK_BEFORE_MARIO_UPDATE, function(m)
    if m.playerIndex ~= 0 or not stickHeld then return end
    local c = m.controller
    if c.stickX * c.stickX + c.stickY * c.stickY < 24 * 24 then
        -- an open menu has already set the stick to 0 itself, or not yet: only believe it when none is open
        if not plaza_menu_open then stickHeld = false end
    elseif not plaza_menu_open then
        c.stickX, c.stickY, c.stickMag = 0, 0, 0
    end
end)

---------------------------------------------------------------------------------------------------------------
-- pipes: one in the castle grounds to the plaza, one in the plaza back to the castle

local function bhv_pipe_init(o)
    o.oFlags = OBJ_FLAG_UPDATE_GFX_POS_AND_ANGLE
    o.collisionData = COL_PIPE
    o.oCollisionDistance = 600
end

local function bhv_pipe_loop(o)
    load_object_collision_model()
    local m = gMarioStates[0]
    local dx, dz = m.pos.x - o.oPosX, m.pos.z - o.oPosZ
    local d2 = dx * dx + dz * dz
    -- on the rim, or standing on the ground inside: the pipe is hollow, and a jump down the middle misses the rim
    if o.oAction == 0 and (m.action & ACT_FLAG_AIR) == 0 and m.pos.y < o.oPosY + 400
        and ((m.pos.y > o.oPosY + 50 and d2 < 110 * 110) or d2 < 60 * 60) then
        o.oAction = 1
        play_sound(SOUND_MENU_ENTER_PIPE, m.marioObj.header.gfx.cameraToObject)
        if o.oBehParams2ndByte == 1 then leave_plaza() else go_to_plaza() end
    end
end

local id_bhvPlazaPipe = hook_behavior(nil, OBJ_LIST_SURFACE, true, bhv_pipe_init, bhv_pipe_loop)

local function spawn_pipe(x, z, toCastle)
    local y = find_floor_height(x, 3000, z)
    if y < -10000 then return end
    spawn_non_sync_object(id_bhvPlazaPipe, E_MODEL_BITS_WARP_PIPE, x, y, z, function(o)
        o.oBehParams2ndByte = toCastle and 1 or 0
    end)
end

hook_event(HOOK_ON_LEVEL_INIT, function()
    local np = gNetworkPlayers[0]
    if np.currLevelNum == LEVEL_CASTLE_GROUNDS and np.currAreaIndex == 1 then
        spawn_pipe(GROUNDS_PIPE_X, GROUNDS_PIPE_Z, false)
    elseif in_plaza() then
        if PLAZA_PIPE then spawn_pipe(PLAZA_PIPE.x, PLAZA_PIPE.z, true) end
        djui_chat_message_create("\\#ffe080\\School Plaza\\#dcdcdc\\: Z by a bench or stool to sit. Hold X for emotes and quick messages. D-pad up for a close-up of your character. Z by the jukebox for music, or by the vending machines for a snack. " ..
            "Dance on the stage and everyone here hears the song. The pipe in the corner goes back to the castle.")
    end
end)

hook_chat_command("plaza", "- go to the School Plaza", function()
    go_to_plaza()
    return true
end)

---------------------------------------------------------------------------------------------------------------
-- speech bubbles: each chat message shows over its speaker's head for a few seconds

local clock = 0              -- seconds, counted in game frames (get_time() only has whole seconds)
hook_event(HOOK_UPDATE, function() clock = clock + 1 / 30 end)

local bubbles = {}           -- [playerIndex] = { lines = {...}, until = time, colour = {r, g, b} }
local LINE_CHARS, MAX_LINES = 26, 4

local function wrap(text)
    local lines, line = {}, ""
    for word in text:gmatch("%S+") do
        while #word > LINE_CHARS do                  -- a very long word: cut it
            if line ~= "" then lines[#lines + 1] = line; line = "" end
            lines[#lines + 1] = word:sub(1, LINE_CHARS)
            word = word:sub(LINE_CHARS + 1)
        end
        if line == "" then line = word
        elseif #line + 1 + #word <= LINE_CHARS then line = line .. " " .. word
        else lines[#lines + 1] = line; line = word end
    end
    if line ~= "" then lines[#lines + 1] = line end
    if #lines > MAX_LINES then
        lines = { lines[1], lines[2], lines[3], lines[4] }
        lines[MAX_LINES] = lines[MAX_LINES]:sub(1, LINE_CHARS - 3) .. "..."
    end
    return lines
end

local function player_colour(i)
    local s = network_get_player_text_color_string(i) or ""
    local r, g, b = s:match("#(%x%x)(%x%x)(%x%x)")
    if not r then return { 255, 255, 255 } end
    return { tonumber(r, 16), tonumber(g, 16), tonumber(b, 16) }
end

local function say(i, text)
    text = text:gsub("\\#%x+\\", "")                 -- colour codes
    if text:match("^%s*$") then return end
    local lines = wrap(text)
    bubbles[i] = { at = clock, lines = lines, name = gNetworkPlayers[i].name, colour = player_colour(i),
                   untilT = clock + math.min(10, 3.5 + #text * 0.06) }
end
plaza_say = say                                      -- for wheel.lua
_G.plazaSay = say                                    -- for tests

hook_event(HOOK_ON_CHAT_MESSAGE, function(m, msg)
    say(m.playerIndex, msg)
end)

local head, out = { x = 0, y = 0, z = 0 }, { x = 0, y = 0, z = 0 }

-- a world position as a RESOLUTION_DJUI screen position. The game's function measures distances from the middle of
-- the screen in 240-line units in either resolution, so it is only right in N64 resolution: ask there and scale up.
local function to_screen(pos)
    djui_hud_set_resolution(RESOLUTION_N64)
    local ok = djui_hud_world_pos_to_screen_pos(pos, out)
    local w, h = djui_hud_get_screen_width(), djui_hud_get_screen_height()
    djui_hud_set_resolution(RESOLUTION_DJUI)
    if not ok then return false end
    out.x = out.x * djui_hud_get_screen_width() / w
    out.y = out.y * djui_hud_get_screen_height() / h
    return true
end

hook_event(HOOK_ON_HUD_RENDER_BEHIND, function()
    local now = clock
    djui_hud_set_resolution(RESOLUTION_DJUI)
    djui_hud_set_font(FONT_NORMAL)
    local cam = gLakituState and gLakituState.pos
    for i, b in pairs(bubbles) do
        local m = gMarioStates[i]
        if now > b.untilT or not gNetworkPlayers[i].connected then
            bubbles[i] = nil
        elseif i == 0 and plaza_menu_open then           -- your own bubble would cover part of the wheel
        elseif (i == 0 or (is_player_active(m) ~= 0 and same_place(i))) and m.marioObj then
            -- above the head; lower for someone sitting (still clear of a Blue Archive halo)
            head.x, head.y, head.z = m.pos.x, m.pos.y + 190, m.pos.z
            if plaza_seat_of(m) then
                local back = SIT_INFO and SIT_INFO.hipsBehindEdge or 0     -- the body is behind the seat's edge
                head.x, head.y, head.z = m.pos.x - sins(m.faceAngle.y) * back, m.pos.y + 135, m.pos.z - coss(m.faceAngle.y) * back
            end
            if to_screen(head) then
                local dist = 1500
                if cam then
                    local dx, dy, dz = cam.x - head.x, cam.y - head.y, cam.z - head.z
                    dist = math.sqrt(dx * dx + dy * dy + dz * dz)
                end
                if dist < 7000 then
                    local sh = djui_hud_get_screen_height()
                    local scale = math.max(0.35, math.min(0.9, 1100 / math.max(dist, 1))) * sh / 720
                    local alpha = math.min(1, (b.untilT - now) / 0.4)
                    local lineH = 28 * scale
                    local w = djui_hud_measure_text(b.name) * scale * 0.8
                    for _, l in ipairs(b.lines) do w = math.max(w, djui_hud_measure_text(l) * scale) end
                    local pad = 8 * scale
                    local h = lineH * 0.8 + lineH * #b.lines
                    local x = out.x - w / 2 - pad
                    local y = out.y - h - pad * 2 - 10 * scale
                    -- box with a little tail pointing down at the speaker
                    djui_hud_set_color(0, 0, 0, 90 * alpha)
                    djui_hud_render_rect(x - 2, y - 2, w + pad * 2 + 4, h + pad * 2 + 4)
                    djui_hud_set_color(250, 250, 245, 235 * alpha)
                    djui_hud_render_rect(x, y, w + pad * 2, h + pad * 2)
                    djui_hud_render_rect(out.x - 6 * scale, y + h + pad * 2, 12 * scale, 8 * scale)
                    djui_hud_render_rect(out.x - 3 * scale, y + h + pad * 2 + 8 * scale, 6 * scale, 5 * scale)
                    local c = b.colour
                    djui_hud_set_color(c[1] * 0.7, c[2] * 0.7, c[3] * 0.7, 255 * alpha)
                    djui_hud_print_text(b.name, x + pad, y + pad, scale * 0.8)
                    djui_hud_set_color(30, 30, 40, 255 * alpha)
                    for k, l in ipairs(b.lines) do
                        djui_hud_print_text(l, x + pad, y + pad + lineH * 0.8 + lineH * (k - 1), scale)
                    end
                end
            end
        end
    end
    djui_hud_set_color(255, 255, 255, 255)
end)

---------------------------------------------------------------------------------------------------------------
-- sitting: Z next to a free seat sits down on it; moving, jumping or punching stands up

local SIT_REACH = 140

local function seat_taken(k)
    for i = 1, MAX_PLAYERS - 1 do
        local m = gMarioStates[i]
        if is_player_active(m) ~= 0 and plaza_seat_of(m) == k and same_place(i) then
            return true
        end
    end
    return false
end

local function free_seat_near(m)
    if not PLAZA_SEATS or not in_plaza() then return nil end
    local best, bestD = nil, SIT_REACH * SIT_REACH
    for k, s in ipairs(PLAZA_SEATS) do
        local dx, dz = m.pos.x - s.x, m.pos.z - s.z
        local d = dx * dx + dz * dz
        if d < bestD and math.abs(m.pos.y - s.y) < 160 and not seat_taken(k) then best, bestD = k, d end
    end
    return best
end

local function can_sit_from(m)
    return m.action == ACT_IDLE or m.action == ACT_WALKING or m.action == ACT_PANTING
        or m.action == ACT_START_CROUCHING or m.action == ACT_CROUCHING or m.action == ACT_STOP_CROUCHING
        or m.action == ACT_DECELERATING or m.action == ACT_BRAKING
end

-- where seated characters look: at whoever spoke last (while their bubble shows), otherwise small glances around.
-- Degrees from straight ahead, + to the character's left. Worked out on each console, so nothing extra is sent.
local GLANCES = { 0, -30, -8, 0, 38, 12, 0, -48, 0, 22 }
local lookNow = {}

local function look_target(m)
    local speaker, at = nil, -1
    for j, b in pairs(bubbles) do
        if j ~= m.playerIndex and b.at > at and clock < b.untilT and (j == 0 or is_player_active(gMarioStates[j]) ~= 0) then
            speaker, at = gMarioStates[j], b.at
        end
    end
    if speaker then
        local dx, dz = speaker.pos.x - m.pos.x, speaker.pos.z - m.pos.z
        local d = (math.deg(math.atan(dx, dz)) - m.faceAngle.y * 360 / 65536 + 180) % 360 - 180
        -- someone right behind: don't twist round for them
        if dx * dx + dz * dz < 3000 * 3000 and math.abs(d) < 120 then return d end
    end
    return GLANCES[((m.actionTimer // 75) + m.playerIndex * 3) % #GLANCES + 1]
end

local function look_frame(m)
    local max, step = SIT_INFO.headMax, SIT_INFO.headStep
    local i = m.playerIndex
    local now = m.actionTimer > 0 and lookNow[i] or 0
    local target = math.max(-max, math.min(max, look_target(m)))
    now = now + math.max(-6, math.min(6, (target - now) * 0.15))      -- eases towards the target
    lookNow[i] = now
    return math.floor((now + max) / step + 0.5)
end
_G.plazaLook = function(i) return lookNow[i] end      -- for tests

local function act_plaza_sit(m)
    local s = PLAZA_SEATS and PLAZA_SEATS[m.actionArg]
    if not s then return set_mario_action(m, ACT_IDLE, 0) end
    if m.playerIndex == 0 and m.actionTimer > 8 then
        if (m.input & INPUT_A_PRESSED) ~= 0 then
            return set_mario_action(m, ACT_JUMP, 0)
        end
        if (m.input & (INPUT_B_PRESSED | INPUT_Z_PRESSED | INPUT_NONZERO_ANALOG)) ~= 0 then
            return set_mario_action(m, ACT_IDLE, 0)
        end
    end
    m.pos.x, m.pos.y, m.pos.z = s.x, s.y, s.z
    m.vel.x, m.vel.y, m.vel.z = 0, 0, 0
    m.forwardVel = 0
    m.faceAngle.y = s.yaw
    m.marioObj.header.gfx.pos.x, m.marioObj.header.gfx.pos.y, m.marioObj.header.gfx.pos.z = s.x, s.y, s.z
    m.marioObj.header.gfx.angle.x, m.marioObj.header.gfx.angle.y, m.marioObj.header.gfx.angle.z = 0, s.yaw, 0
    -- the chair pose from sit-pose.lua (scripts/world/make_sit_pose.py); the seat spot is its front edge
    set_mario_animation(m, MARIO_ANIM_A_POSE)
    smlua_anim_util_set_animation(m.marioObj, "plaza_sit")
    set_anim_to_frame(m, look_frame(m))
    m.marioBodyState.handState = MARIO_HAND_OPEN
    m.actionTimer = m.actionTimer + 1
    return 0
end
hook_mario_action(ACT_PLAZA_SIT, act_plaza_sit)

-- no shadow while seated (the round shadow lies on the seat and sticks out past it); back on standing up.
-- Runs for every player, so friends' shadows follow too. Only touches shadows this mod has hidden.
local shadowHidden = {}
hook_event(HOOK_MARIO_UPDATE, function(m)
    local i = m.playerIndex
    local sitting = plaza_seat_of(m) ~= nil
    if (sitting or shadowHidden[i]) and m.marioObj then
        m.marioObj.header.gfx.shadowInvisible = sitting
        shadowHidden[i] = sitting
    end
end)

local hintSeat = nil
hook_event(HOOK_BEFORE_MARIO_UPDATE, function(m)
    if m.playerIndex ~= 0 then return end
    hintSeat = nil
    if plaza_menu_open or not in_plaza() or not can_sit_from(m) then return end
    local k = free_seat_near(m)
    if not k then return end
    hintSeat = k
    local c = m.controller
    if (c.buttonPressed & Z_TRIG) ~= 0 then
        plaza_take(c, Z_TRIG)
        set_mario_action(m, ACT_PLAZA_SIT, k)
    end
end)
_G.plazaSit = function(k) return set_mario_action(gMarioStates[0], ACT_PLAZA_SIT, k) end   -- for tests

hook_event(HOOK_ON_HUD_RENDER, function()
    if not hintSeat then return end
    djui_hud_set_resolution(RESOLUTION_DJUI)
    djui_hud_set_font(FONT_NORMAL)
    local sw, sh = djui_hud_get_screen_width(), djui_hud_get_screen_height()
    local s = sh / 720
    local t = "Z: sit"
    local w = djui_hud_measure_text(t) * s
    djui_hud_set_color(0, 0, 0, 140)
    djui_hud_render_rect(sw / 2 - w / 2 - 12 * s, sh - 90 * s, w + 24 * s, 38 * s)
    djui_hud_set_color(255, 255, 255, 255)
    djui_hud_print_text(t, sw / 2 - w / 2, sh - 86 * s, s)
end)

---------------------------------------------------------------------------------------------------------------
-- the stage: with My Dances on, a dance on the stage plays its song for everyone in the plaza.
-- My Dances asks this function for each dancing player: nil = can't hear them, or a volume (0..1).

local function on_stage(m)
    local st = PLAZA_STAGE
    return st and math.abs(m.pos.x - st.x) < 720 and math.abs(m.pos.z - st.z) < 720 and m.pos.y > st.y - 30
end

_G.myDanceListenVolume = function(dancer)
    if not in_plaza() or not in_plaza(dancer.playerIndex) or not on_stage(dancer) then return nil end
    local me, st = gMarioStates[0], PLAZA_STAGE
    local dx, dz = me.pos.x - st.x, me.pos.z - st.z
    local d = math.sqrt(dx * dx + dz * dz)
    return math.max(0.3, math.min(1, 1 - (d - 1800) / 3500))
end
