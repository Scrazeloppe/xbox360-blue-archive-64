-- the vending machines by the cafe tables: Z in front of one opens its menu; what you pick appears in your right hand.
-- B takes a bite or a sip (standing or seated), and after a few it's gone. Everything is free.
-- Shared by all players: gPlayerSyncTable[i].plazaItem = item number * 10 + bites left, or 0. Every console draws the
-- items in all players' hands itself. Models: scripts/world/make_items.py. Bite and sip: emotes 9 and 10 (emotes.lua).

local function stages(name) return { name .. "_1", name .. "_2", name .. "_3", name .. "_4" } end      -- by bites left
-- The order is what the consoles tell each other (item number): add new ones at the end.
-- centre: moved in front of the mouth while in use; up: raised to it, by bites left.
-- tip: how far a drink is tipped back. lean: food that stands upright in the hand leans to the mouth this far
local ITEMS = {
    { machine = "drinks", title = "Canned coffee", emote = 10, bites = 4, tip = 0x3000, models = { "plaza_coffee" } },
    { machine = "food", title = "Pizza slice", emote = 9, bites = 4, models = stages("plaza_pizza") },
    { machine = "drinks", title = "Soda", emote = 10, bites = 4, tip = 0x3000, models = { "plaza_soda" } },
    { machine = "drinks", title = "Melon soda", emote = 10, bites = 4, tip = 0x3000, models = { "plaza_melonsoda" } },
    { machine = "drinks", title = "Milk tea", emote = 10, bites = 4, tip = 0x0800, centre = true, models = { "plaza_milktea" } },
    { machine = "food", title = "Melon bread", emote = 9, bites = 4, lean = 0x1400, models = stages("plaza_bread") },
    { machine = "food", title = "Onigiri", emote = 9, bites = 4, lean = 0x1400, models = stages("plaza_onigiri") },
    { machine = "food", title = "Ice cream", emote = 9, bites = 4, lean = 0x1400, centre = true, up = { 4, 4, 3, 3 },
      models = stages("plaza_icecream") },
}
local TITLES = { drinks = "Drinks machine", food = "Food machine" }
local VERBS = { [9] = "eat", [10] = "drink" }
local EMOTE_EAT, EMOTE_DRINK, HOLD_POSE = 9, 10, 11
local BITE_FRAME = { [EMOTE_EAT] = 16, [EMOTE_DRINK] = 24 }
local REACH = 115
local GRIP = 7                 -- how far past the wrist the item sits

local menu = nil               -- { machine = {...}, list = {...}, at = n, wait = frames } while open
local near = nil               -- the machine in front of the player
local coming = nil             -- { item = n, frames = n }: on its way out of the machine

local function item_of(i)
    local v = gPlayerSyncTable[i].plazaItem
    if type(v) ~= "number" or v <= 0 then return nil end
    return ITEMS[v // 10], v % 10, v // 10
end

local function set_item(n, left) gPlayerSyncTable[0].plazaItem = left > 0 and n * 10 + left or 0 end

local function eating(m)
    if m.action ~= ACT_PLAZA_EMOTE then return nil end
    local e = m.actionArg % 100
    return (e == EMOTE_EAT or e == EMOTE_DRINK) and e or nil
end

---------------------------------------------------------------------------------------------------------------
-- the item in the hand

local modelIds = {}
local function model(name)
    if not modelIds[name] then modelIds[name] = smlua_model_util_get_id(name .. "_geo") end
    return modelIds[name]
end

local drawn = {}               -- [playerIndex] = frame its object last ran
local last = {}                -- [playerIndex] = the hand as last seen, from the character's position and direction
local frame = 0
local hand, arm = { x = 0, y = 0, z = 0 }, { x = 0, y = 0, z = 0 }

local function bhv_item_init(o)
    o.oFaceAngleRoll = 0
    o.hookRender = 1                                                     -- HOOK_ON_OBJECT_RENDER below
end

local function bhv_item_loop(o)
    local i = o.oBehParams
    local m = gMarioStates[i]
    local item, left = item_of(i)
    if not item or not m.marioObj or not plaza_in() or (i ~= 0 and is_player_active(m) == 0) or drawn[i] == frame then
        obj_mark_for_deletion(o)
        return
    end
    drawn[i] = frame
    obj_set_model_extended(o, model(item.models[left] or item.models[1]))
    o.oPosX, o.oPosY, o.oPosZ = m.pos.x, m.pos.y + 50, m.pos.z
end

-- The item is placed at the moment it's drawn. The characters come before it, so their hands are already where they
-- are in this very frame. (Placed in bhv_item_loop it was a frame behind, and visibly left the hand in quick moves.)
local function place_item(o)
    local i = o.oBehParams
    local m = gMarioStates[i]
    local item, left = item_of(i)
    if not item or not m.marioObj then return end
    local gfx = m.marioObj.header.gfx
    local yaw = gfx.angle.y
    local s, c = sins(yaw), coss(yaw)
    local p = last[i]
    if not p then
        p = { x = -40, y = 53, z = 0 }
        last[i] = p
    end
    get_mario_anim_part_pos(m, MARIO_ANIM_PART_RIGHT_HAND, hand)
    get_mario_anim_part_pos(m, MARIO_ANIM_PART_RIGHT_FOREARM, arm)
    local ax, ay, az = hand.x - arm.x, hand.y - arm.y, hand.z - arm.z
    local len = math.sqrt(ax * ax + ay * ay + az * az)
    if len > 1 then
        local k = GRIP / len
        local x, y, z = hand.x + ax * k - gfx.pos.x, hand.y + ay * k - gfx.pos.y, hand.z + az * k - gfx.pos.z
        -- a character off screen isn't drawn and its hand is old news: keep the last good one
        if x * x + y * y + z * z < 250 * 250 then p.x, p.y, p.z = x * c - z * s, y, z * c + x * s end
    end
    -- turned towards the mouth while eating or drinking
    local e, w, tip = eating(m), 0, 0
    if e then
        local t, n = m.actionTimer, PLAZA_EMOTES[e].frames
        w = math.max(0, math.min(1, t / 11, (n - 1 - t) / 11))
        if e == EMOTE_DRINK then tip = math.max(0, math.min(1, (t - 9) / 8, (40 - t) / 8)) end
    end
    -- in front of the mouth: a few units at most, so that it stays in the hand
    local side = item.centre and p.x + math.max(-4, math.min(4, -p.x)) * w or p.x
    local up = item.up and item.up[left] * w or 0
    local x, y, z = gfx.pos.x + side * c + p.z * s, gfx.pos.y + p.y + up, gfx.pos.z + p.z * c - side * s
    local turn, rise = yaw, math.floor((item.tip or 0) * tip + (item.lean or 0) * w)
    if item.emote == EMOTE_EAT and not item.lean then
        -- pizza: the tip points ahead and a little up; while eating it turns to the mouth, the topping side out.
        -- Held by the crust: moved along the slice, so the hand is at its edge
        turn, rise = yaw + math.floor(0x7800 * w), math.floor(0x0C00 + 0x1200 * w)
        x, y, z = x + sins(turn) * coss(rise) * 4, y + sins(rise) * 4, z + coss(turn) * coss(rise) * 4
    end
    local g = o.header.gfx
    g.pos.x, g.pos.y, g.pos.z = x, y, z
    g.angle.x, g.angle.y, g.angle.z = -rise, turn, 0
end
local id_bhvPlazaItem = hook_behavior(nil, OBJ_LIST_DEFAULT, true, bhv_item_init, bhv_item_loop)

hook_event(HOOK_ON_OBJECT_RENDER, function(o)
    if get_id_from_behavior(o.behavior) == id_bhvPlazaItem then place_item(o) end
end)

hook_event(HOOK_UPDATE, function()
    frame = frame + 1
    if not plaza_in() then return end
    for i = 0, MAX_PLAYERS - 1 do
        local m = gMarioStates[i]
        if item_of(i) and m.marioObj and (i == 0 or is_player_active(m) ~= 0) and (drawn[i] or -10) < frame - 3 then
            drawn[i] = frame - 1                                          -- one at a time; not "already ran this frame"
            last[i] = nil
            local item, left = item_of(i)
            spawn_non_sync_object(id_bhvPlazaItem, model(item.models[left] or item.models[1]), m.pos.x, m.pos.y + 60, m.pos.z,
                function(o) o.oBehParams = i end)
        end
    end
end)

hook_event(HOOK_ON_LEVEL_INIT, function()
    drawn, last = {}, {}
    menu, coming = nil, nil
    if not plaza_in() then gPlayerSyncTable[0].plazaItem = 0 end           -- food stays in the plaza
end)

-- for every player: a closed hand round the item, and the sound of a bite
hook_event(HOOK_MARIO_UPDATE, function(m)
    local i = m.playerIndex
    local item, left, n = item_of(i)
    if not item or not plaza_in() then return end
    m.marioBodyState.handState = MARIO_HAND_FISTS
    -- standing about: held in front. Some characters' own idle pose has the hands up by the head, food and all
    if m.action == ACT_IDLE and PLAZA_EMOTES and PLAZA_EMOTES[HOLD_POSE] then
        set_mario_animation(m, MARIO_ANIM_A_POSE)
        smlua_anim_util_set_animation(m.marioObj, "plaza_stand_hold")
        set_anim_to_frame(m, frame % PLAZA_EMOTES[HOLD_POSE].frames)
    end
    local e = eating(m)
    if e and m.actionTimer == BITE_FRAME[e] then
        play_sound(e == EMOTE_EAT and SOUND_OBJ2_PIRANHA_PLANT_BITE or SOUND_GENERAL_QUIET_BUBBLE, m.marioObj.header.gfx.cameraToObject)
        if i == 0 then
            -- the last bite of pizza goes at once; the empty can when the arm comes down again
            if left > 1 or e == EMOTE_EAT then set_item(n, left - 1) else coming = { empty = true, frames = 22 } end
        end
    end
end)

---------------------------------------------------------------------------------------------------------------
-- the machines' menus, and B for a bite

local function machine_near(m)
    if not PLAZA_MACHINES or m.pos.y > 60 then return nil end
    local best, bestD = nil, REACH * REACH
    for _, v in ipairs(PLAZA_MACHINES) do
        local dx, dz = m.pos.x - v.x, m.pos.z - v.z
        local d = dx * dx + dz * dz
        if d < bestD then best, bestD = v, d end
    end
    return best
end

local function close()
    menu = nil
    plaza_menu_open = false
    plaza_take_stick()
end

local function open_menu(v)
    local list = {}
    for n, item in ipairs(ITEMS) do
        if item.machine == v.kind then list[#list + 1] = { title = item.title, item = n } end
    end
    list[#list + 1] = { title = "Nothing, thanks" }
    menu = { machine = v, list = list, at = 1, wait = 0 }
    plaza_menu_open = true
    play_sound(SOUND_MENU_MESSAGE_APPEAR, gGlobalSoundSource)
end

local function pick(n)
    coming = { item = n, frames = 20 }
    play_sound(SOUND_GENERAL_BUTTON_PRESS_2_LOWPRIO, gGlobalSoundSource)
end
_G.plazaPick = pick                                       -- for tests
_G.plazaItem = function(i) return gPlayerSyncTable[i].plazaItem end

hook_event(HOOK_BEFORE_MARIO_UPDATE, function(m)
    if m.playerIndex ~= 0 then return end
    near = nil
    if not plaza_in() then
        if menu then close() end
        return
    end
    if coming then
        coming.frames = coming.frames - 1
        if coming.frames == 8 and coming.item then play_sound(SOUND_ACTION_METAL_LANDING, m.marioObj.header.gfx.cameraToObject) end
        if coming.frames <= 0 then
            if coming.item then set_item(coming.item, ITEMS[coming.item].bites) else gPlayerSyncTable[0].plazaItem = 0 end
            coming = nil
        end
    end
    local c = m.controller
    if not menu then
        if plaza_menu_open or is_game_paused() then return end
        if item_of(0) and not coming and (c.buttonPressed & B_BUTTON) ~= 0 then
            -- already having a bite: B again doesn't start over
            if eating(m) or plaza_emote(item_of(0).emote) then
                plaza_take(c, B_BUTTON)
                if eating(m) and m.actionTimer == 0 then plaza_take_stick() end
            end
            return
        end
        if (m.action & ACT_FLAG_STATIONARY) == 0 and m.action ~= ACT_WALKING and m.action ~= ACT_DECELERATING
            and m.action ~= ACT_BRAKING and m.action ~= ACT_CROUCH_SLIDE then return end
        if coming or eating(m) then return end
        near = machine_near(m)
        if near and (plaza_unused(c) & Z_TRIG) ~= 0 then          -- held counts too, as at the jukebox
            plaza_take(c, Z_TRIG)
            open_menu(near)
        end
        return
    end
    local pressed, y = c.buttonPressed, c.stickY
    c.stickX, c.stickY, c.stickMag = 0, 0, 0
    plaza_take(c, 0xFFFF & ~START_BUTTON)
    if is_game_paused() then close(); return end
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
        local n = menu.list[menu.at].item
        close()
        if n then pick(n) else play_sound(SOUND_MENU_MESSAGE_DISAPPEAR, gGlobalSoundSource) end
    elseif (pressed & (B_BUTTON | Z_TRIG)) ~= 0 then
        play_sound(SOUND_MENU_MESSAGE_DISAPPEAR, gGlobalSoundSource)
        close()
    end
end)

hook_event(HOOK_ON_HUD_RENDER, function()
    if not plaza_in() then return end
    local item, left = item_of(0)
    if not menu and not near and (not item or plaza_menu_open) then return end
    djui_hud_set_resolution(RESOLUTION_DJUI)
    djui_hud_set_font(FONT_NORMAL)
    local sw, sh = djui_hud_get_screen_width(), djui_hud_get_screen_height()
    local s = sh / 720
    local function hint(t, y)
        local w = djui_hud_measure_text(t) * s
        djui_hud_set_color(0, 0, 0, 140)
        djui_hud_render_rect(sw / 2 - w / 2 - 12 * s, sh - y * s, w + 24 * s, 38 * s)
        djui_hud_set_color(255, 255, 255, 255)
        djui_hud_print_text(t, sw / 2 - w / 2, sh - (y - 4) * s, s)
    end
    if not menu then
        if near then hint("Z: " .. TITLES[near.kind]:lower(), 90) end
        if item and not plaza_menu_open then hint("B: " .. VERBS[item.emote] .. " (" .. left .. " left)", 46) end
        return
    end
    local n = #menu.list
    local w, h = 400 * s, (n * 40 + 96) * s
    local x, y = sw / 2 - w / 2, sh * 0.45 - h / 2
    djui_hud_set_color(20, 26, 44, 220)
    djui_hud_render_rect(x, y, w, h)
    djui_hud_set_color(255, 224, 128, 255)
    djui_hud_print_text(TITLES[menu.machine.kind], x + 18 * s, y + 8 * s, 1.15 * s)
    for i, e in ipairs(menu.list) do
        local ry = y + (54 + (i - 1) * 40) * s
        if i == menu.at then
            djui_hud_set_color(255, 208, 80, 240)
            djui_hud_render_rect(x + 10 * s, ry, w - 20 * s, 38 * s)
            djui_hud_set_color(30, 26, 20, 255)
        else
            djui_hud_set_color(255, 255, 255, 255)
        end
        djui_hud_print_text(e.title, x + 22 * s, ry + 3 * s, s)
    end
    djui_hud_set_color(225, 225, 225, 255)
    djui_hud_print_text("A: take it   B: close", x + 18 * s, y + h - 34 * s, 0.8 * s)
    djui_hud_set_color(255, 255, 255, 255)
end)