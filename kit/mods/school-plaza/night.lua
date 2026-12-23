-- day and night. The time comes from the timer that everyone in the plaza shares, so all see the same sky without
-- anything being sent. The level has a plain sky colour, set here; one colour tints everything that is lit; and the
-- parts made for the night (named "Night ..." in scripts/world/make_plaza.py) are shown after dark and hidden by day.
-- The time can be skipped forward for everyone: Pause > Mod Menu, or /plazatime.

local DAY = 12 * 60 * 30                -- frames for a whole day: 12 minutes

-- at: part of the day (0..1); light: tint of characters and buildings; sky: sky colour
local KEYS = {
    { at = 0.00, light = { 255, 226, 205 }, sky = { 246, 200, 170 } },      -- sunrise
    { at = 0.05, light = { 255, 255, 255 }, sky = { 128, 191, 255 } },      -- day
    { at = 0.42, light = { 255, 255, 255 }, sky = { 128, 191, 255 } },
    { at = 0.48, light = { 255, 214, 160 }, sky = { 246, 178, 112 } },      -- sunset
    { at = 0.53, light = { 222, 160, 158 }, sky = { 168, 98, 124 } },       -- dusk
    { at = 0.59, light = { 124, 134, 190 }, sky = { 24, 28, 66 } },         -- night
    { at = 0.92, light = { 124, 134, 190 }, sky = { 24, 28, 66 } },
    { at = 0.96, light = { 190, 160, 186 }, sky = { 140, 104, 146 } },      -- dawn
    { at = 1.00, light = { 255, 226, 205 }, sky = { 246, 200, 170 } },
}

-- when each part of the night is there: from, to. Windows go on and off a few at a time.
local PARTS = {
    { "Night_lamps", 0.500, 0.975 },
    { "Night_pools", 0.500, 0.975 },
    { "Night_windows_1", 0.490, 0.700 },
    { "Night_windows_2", 0.515, 0.800 },
    { "Night_windows_3", 0.535, 0.985 },
    { "Night_stars_1", 0.560, 0.950 },
    { "Night_stars_2", 0.580, 0.930 },
    { "Night_moon", 0.550, 0.955 },
}

-- skipping ahead goes to the next of these
local STOPS = { { 0.05, "morning" }, { 0.46, "sunset" }, { 0.60, "night" } }

local function shift() return tonumber(gGlobalSyncTable.plazaTime) or 0 end

local START = 0.05                      -- the first one in arrives in the morning

local function time_of_day()
    return (START + (get_network_area_timer() + shift()) / DAY) % 1
end
_G.plazaTimeOfDay = time_of_day         -- for tests

local function mix(a, b, f) return math.floor(a + (b - a) * f + 0.5) end

local function colours(t)
    for k = 2, #KEYS do
        local a, b = KEYS[k - 1], KEYS[k]
        if t <= b.at then
            local f = (t - a.at) / (b.at - a.at)
            local l, s = {}, {}
            for i = 1, 3 do l[i] = mix(a.light[i], b.light[i], f); s[i] = mix(a.sky[i], b.sky[i], f) end
            return l, s
        end
    end
    return KEYS[#KEYS].light, KEYS[#KEYS].sky
end

-- An umbrella top between the camera and the player is hidden, only on this console. It comes back a little later than
-- it went (a wider margin), or it would flicker at the edge.
local hidden = {}
_G.plazaHiddenUmbrellas = function() local s = ""; for k in ipairs(PLAZA_UMBRELLAS) do s = s .. (hidden[k] and k or "-") end; return s end

local function umbrella_in_view(u, margin)
    local c, p = gLakituState.pos, gMarioStates[0].pos
    local r = u.radius + margin
    local function over(px, pz) return (px - u.x) ^ 2 + (pz - u.z) ^ 2 < r * r end
    if math.abs(c.y - u.y) < 40 + margin and over(c.x, c.z) then return true end      -- the camera is right at it
    for h = 0, 120, 60 do                                                             -- lines to the feet, body and head
        local y = p.y + h
        if (c.y - u.y) * (y - u.y) < 0 then
            local f = (c.y - u.y) / (c.y - y)
            if over(c.x + (p.x - c.x) * f, c.z + (p.z - c.z) * f) then return true end
        end
    end
    return false
end

local function check_umbrellas()
    local changed = false
    for k, u in ipairs(PLAZA_UMBRELLAS) do
        local h = umbrella_in_view(u, hidden[k] and 70 or 30)
        if h ~= (hidden[k] or false) then hidden[k] = h; changed = true end
    end
    return changed
end

-- Goes through the level's parts each time rather than remembering them: they are rebuilt on every visit.
local seen = 0
local function walk(first, t, sky, depth)
    local node = first
    for _ = 1, 64 do
        if not node then return end
        if node.type == GRAPH_NODE_TYPE_BACKGROUND then
            cast_graph_node(node).background = sky
            seen = seen + 1
        elseif node.type == GRAPH_NODE_TYPE_DISPLAY_LIST then
            local dl = cast_graph_node(node).displayList
            local name = dl and gfx_get_name(dl)
            local k = name and tonumber(name:match("_umbrella_(%d)"))
            if k then
                if hidden[k] then node.flags = node.flags & ~GRAPH_RENDER_ACTIVE
                else node.flags = node.flags | GRAPH_RENDER_ACTIVE end
            elseif name and name:find("Night_", 1, true) then
                for _, p in ipairs(PARTS) do
                    if name:find(p[1], 1, true) then
                        if t >= p[2] and t < p[3] then node.flags = node.flags | GRAPH_RENDER_ACTIVE
                        else node.flags = node.flags & ~GRAPH_RENDER_ACTIVE end
                        seen = seen + 1
                    end
                end
            end
        elseif node.children and depth < 12 then
            walk(node.children, t, sky, depth + 1)
        end
        node = node.next
        if node == first then return end
    end
end
_G.plazaNightParts = function() return seen end     -- for tests: 9 when everything was found

local tinted, wait = false, 0

local function tint(l)
    for i = 0, 2 do
        set_lighting_color(i, l[i + 1])
        -- for models with painted-on light; half as strong. Some Blue Archive characters take the light (Hina's hair), some don't (Serika).
        set_vertex_color(i, (l[i + 1] + 255) // 2)
    end
end

-- Set at the end of the frame, so it wins over a day and night mod that sets the same light earlier.
hook_event(HOOK_ON_HUD_RENDER_BEHIND, function()
    if not plaza_in() then
        if tinted then tint({ 255, 255, 255 }); tinted = false; wait = 0 end
        return
    end
    local t = time_of_day()
    local l, s = colours(t)
    tint(l)
    tinted = true
    wait = wait - 1
    if check_umbrellas() then wait = 0 end
    if wait > 0 then return end
    wait = 10
    local area = gMarioStates[0].area
    local root = area and area.root
    if not root then wait = 1; return end
    seen = 0
    walk(root.node.children, t, ((s[1] >> 3) << 11) | ((s[2] >> 3) << 6) | ((s[3] >> 3) << 1) | 1, 0)
end)
hook_event(HOOK_ON_LEVEL_INIT, function() wait = 0 end)
hook_event(HOOK_ON_WARP, function() wait = 0 end)

---------------------------------------------------------------------------------------------------------------
-- skipping ahead, for everyone in the plaza

local function skip(want)
    if not plaza_in() then
        djui_chat_message_create("\\#ffe080\\School Plaza\\#dcdcdc\\: go to the plaza first.")
        return
    end
    local t, best, ahead = time_of_day(), nil, 2
    for _, s in ipairs(STOPS) do
        local d = (s[1] - t) % 1
        if (not want or want == s[2]) and d < ahead and (want or d > 0.01) then best, ahead = s, d end
    end
    if not best then
        djui_chat_message_create("\\#ffe080\\School Plaza\\#dcdcdc\\: /plazatime, or with morning, sunset or night.")
        return
    end
    gGlobalSyncTable.plazaTime = (shift() + math.floor(ahead * DAY + 0.5)) % DAY
    djui_chat_message_create("\\#ffe080\\School Plaza\\#dcdcdc\\: it's " .. best[2] .. " now.")
end
_G.plazaSkipTime = skip                 -- for tests

hook_on_sync_table_change(gGlobalSyncTable, "plazaTime", 0, function() wait = 0 end)
hook_mod_menu_button("Plaza: skip to the next time of day", function() skip() end)
hook_chat_command("plazatime", "[morning|sunset|night] - change the time of day in the School Plaza for everyone", function(msg)
    msg = (msg or ""):lower():match("%a+")
    skip(msg)
    return true
end)