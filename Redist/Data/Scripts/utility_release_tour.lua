--- Release video flythrough. In Sandbox mode, Ctrl+Shift+V starts or stops it.
--- The file is reloaded each time, so edit, save and press Ctrl+Shift+V again.
--- Ctrl+Shift+K saves the current view to tour_shots.txt as a line to paste here.
---
--- Moving the camera (angles in degrees, hours on a 24-hour clock):
---   fly(x, z, zoom, angle, seconds)
---       Fly there from wherever the camera is, near or far.
---   fly_clock(x, z, zoom, angle, seconds, from_hour, to_hour)
---       The same, with the clock running forward on the way.
---   cut_to(x, z, zoom, angle, hour)
---       Fade to black, jump there, fade back in.
---
--- Keep angles diagonal, so walls and buildings are seen corner-on:
---   0 from the southeast (the original view), 90 northeast, 180 northwest,
---   270 southwest. 45, 135 and so on look straight along the walls.
---
--- Showing people indoors:
---   open_roof(x, z)    Take the roof off the building at that tile.
---   close_roof(x, z)   Put it back. A cut puts every roof back.
---   camera_follow_npc(npc, zoom, angle, seconds)
---       Move to someone and stay with them until the next camera move.
--- Ctrl+Shift+B does the same to the building under the mouse, and saves its
--- open_roof line to tour_shots.txt.

-- 0 plays the whole tour. Set a stop's number to play just that one.
local ONLY_STOP = 0

local function fly(x, z, zoom, angle, seconds)
    camera_fly_to(x, z, zoom, angle, seconds)
    wait(seconds)
end

-- Runs the clock from from_hour to to_hour over seconds while the camera moves.
-- events, if given, is a list of { seconds, function } run on the way.
local function run_clock(seconds, from_hour, to_hour, events)
    local start = get_ticks()
    local elapsed = 0
    local next_event = 1
    while elapsed < seconds do
        while events and events[next_event] and events[next_event][1] <= elapsed do
            events[next_event][2]()
            next_event = next_event + 1
        end
        local hours = from_hour + (to_hour - from_hour) * (elapsed / seconds)
        local whole = math.floor(hours)
        set_time_of_day(whole % 24, math.floor((hours - whole) * 60))
        wait(0.05)
        elapsed = get_ticks() - start
    end
    set_time_of_day(to_hour % 24, 0)
end

local function fly_clock(x, z, zoom, angle, seconds, from_hour, to_hour, events)
    camera_fly_to(x, z, zoom, angle, seconds)
    run_clock(seconds, from_hour, to_hour, events)
end

-- One unbroken flight through several views, { x, z, zoom, angle } each: no
-- slowing down at the ones on the way, only at the end.
local function fly_path_clock(views, seconds, from_hour, to_hour, events)
    local args = {}
    for _, v in ipairs(views) do
        for i = 1, 4 do args[#args + 1] = v[i] end
    end
    camera_fly_path(seconds, table.unpack(args))
    run_clock(seconds, from_hour, to_hour, events)
end

-- The wait is a touch shorter than the fade: the engine drops the black as
-- soon as a fade-out finishes.
-- setup, if given, runs while the screen is black, after the clock is set.
local function cut_to(x, z, zoom, angle, hour, setup)
    fade_out(1)
    wait(1.05)   -- fully black before anything moves
    close_all_roofs()
    set_time_of_day(hour, 0)
    camera_fly_to(x, z, zoom, angle, 0)
    if setup then
        setup()
    end
    fade_in(1)
end

-- Gaye the tailor (npc 53) at the start of a fresh garment. Only her starting
-- place is staged: from here on activity_sew runs just as it does in the game.
-- One garment takes about 30 seconds.
local GAYE = 53

local function start_gaye_sewing()
    local gaye = get_npc_object_id(GAYE)
    set_npc_pos(GAYE, 889, 0, 1429)

    -- Restarting her halfway through a garment would leave her thread or cloth
    -- lying about.
    for _, shape in ipairs({ 654, 851 }) do
        for _, object in ipairs(find_nearby(gaye, shape, 24, 0) or {}) do
            if get_object_quality(object) == 60 then   -- made by activity_sew
                destroy_object(object)
            end
        end
    end

    set_schedule_type(GAYE, 19)   -- 19 is Sew
end

-- Her neighbours at 8 am, from SCHEDULE.DAT: npc, where they work, and what
-- they do there. The tour's clock jump would leave them walking in from home.
local NEIGHBOURS = {
    { 52, 871, 1413, 18 },   -- Willy, baking
    { 54, 878, 1446, 7 },    -- Coop, minding his shop
    { 55, 879, 1461, 7 },    -- Grayson, minding his shop
    { 59, 884, 1478, 7 },    -- Sean, minding his shop
}

-- Put people where their schedule sends them and start what they do there.
local function start_at_work(list)
    for _, n in ipairs(list) do
        set_npc_pos(n[1], n[2], 0, n[3])
        set_schedule_type(n[1], n[4])
    end
end

local function start_neighbours()
    start_at_work(NEIGHBOURS)
    for _, n in ipairs(NEIGHBOURS) do
        open_roof(n[2], n[3])   -- false, harmlessly, if they work outdoors
    end
end

-- Everyone at the Blue Boar at 9 pm, from SCHEDULE.DAT. The Avatars are
-- Judith, Neno and Coop. 23 is waiter, 26 eat at the inn, 16 sit, 10 stand.
local BLUE_BOAR_9PM = {
    { 37, 908, 1367, 23 },   -- Lucy, waiting tables
    { 47, 914, 1367, 23 },   -- Jeanette, waiting tables
    { 40, 885, 1384, 16 },   -- Judith
    { 39, 893, 1382, 16 },   -- Neno
    { 54, 896, 1381, 10 },   -- Coop
    { 7, 896, 1371, 26 },    -- Sentri
    { 44, 888, 1371, 26 },   -- Carrocio
    { 52, 881, 1364, 26 },   -- Willy
    { 56, 881, 1371, 26 },   -- Diane
    { 60, 889, 1371, 16 },   -- Brownie
    { 28, 901, 1380, 16 },   -- Jesse
    { 30, 900, 1381, 16 },   -- Amber
    { 29, 901, 1386, 16 },   -- Stuart
    { 27, 906, 1385, 16 },   -- Raymundo
}

-- The Blue Boar's harpsichord, found from Judith's seat beside it. (The harp,
-- shape 745 with track 58, is left out.)
-- Same calls as using them in play: the tune, and notes rising over them.
local INSTRUMENTS = { { 689, 57 } }   -- shape, music track

local function blue_boar_instruments()
    local judith = get_npc_object_id(40)
    local found = {}
    for _, inst in ipairs(INSTRUMENTS) do
        for _, object in ipairs(find_nearby(judith, inst[1], 10, 0) or {}) do
            table.insert(found, { object, inst[2] })
            break
        end
    end
    return found
end

-- The party for the dungeon, the fight and the spells: Iolo, Shamino and Dupre
-- join whoever is already there. Everyone goes home when the tour ends, and
-- nobody in the party can fall while it runs.
local AVATAR = 0

local function place_party(x, z)
    for _, npc in ipairs({ 1, 3, 4 }) do
        add_to_party(npc)
    end
    teleport_party(x, 0, z)
end

-- Where the Avatar stood when the tour began, on the surface.
local tour_home = nil

-- Back to where the tour began. Nothing on the surface draws while the party
-- is underground, so do this before going back up into the open.
local function party_home()
    if tour_home then
        place_party(tour_home[1], tour_home[2])
    end
end

-- Wait until the Avatar is within a tile of (x, z), or `limit` seconds pass.
local function wait_for_avatar(x, z, limit)
    local id = get_npc_object_id(AVATAR)
    local start = get_ticks()
    while get_ticks() - start < limit do
        local pos = get_object_position(id)
        if pos and math.abs(pos[1] - x) <= 1 and math.abs(pos[3] - z) <= 1 then
            return
        end
        wait(0.1)
    end
end

-- Cast a spell (its number in spells.json), then wait. Mana is topped up.
local function cast(seconds, spell, x, z)
    set_npc_property(AVATAR, 5, 100)
    if x then
        tour_cast(AVATAR, spell, x, z)
    else
        tour_cast(AVATAR, spell)
    end
    wait(seconds)
end

-- Each stop:
--   start  where it begins: x, z, zoom, angle, hour
--   cut    true: cut to the start. Leave it out and the stop carries straight
--          on from the one before, so start should match where that one ended.
--          (Played alone with ONLY_STOP, every stop cuts to its start.)
--   play   the moves
-- Where the push-in at the telescope ends: on its eyepiece.
local EYEPIECE = { 2880, 1453 }

local stops = {
    -- 1. Trinsic, morning: the opening shot.
    {
        start = { 1071, 2209, 20, 0, 8 }, cut = true,
        play = function()
            fly(1030, 2227, 34, 0, 11.2)
        end,
    },

    -- 2. Gaye's shop in Britain, in view by 0:14. The camera stays with her
    --    from the raw wool to the finished clothes.
    {
        start = { 886, 1428, 26, 0, 8 }, cut = true,
        play = function()
            start_gaye_sewing()
            start_neighbours()
            open_roof(884, 1430)
            camera_follow_npc(GAYE, 19, 0, 4)
            wait(32)
            -- Pull back along the row: the baker and the other shops are open too.
            fly(880, 1445, 34, 0, 5)
        end,
    },

    -- 3. Straight on to the Blue Boar the same evening: the same people,
    --    living the rest of their day. Walking can't be sped up, so everyone
    --    due at 9 pm is put in place, and the roof taken off, while the
    --    screen is still black.
    {
        start = { 896, 1374, 30, 0, 21 }, cut = true,
        setup = function()
            wait(0.3)   -- let the 9 o'clock schedules start first
            start_at_work(BLUE_BOAR_9PM)
            open_roof(908, 1367)
        end,
        play = function()
            camera_fly_to(894, 1374, 20, 0, 9)
            wait(9)     -- the push-in ends here
            local instruments = blue_boar_instruments()
            for _, inst in ipairs(instruments) do
                play_instrument(inst[1], inst[2])
            end
            wait(7.8)
            for _, inst in ipairs(instruments) do
                stop_instrument(inst[1])
            end
        end,
    },

    -- 4. Straight on from the Blue Boar: south over the river to Paws as night
    --    turns to morning (to_hour past 24 runs on into the next day), through
    --    a thunderstorm that clears with the dawn. The mill's roof comes off on
    --    arrival, seen from the angle that shows the whole works: wheel,
    --    shaft, gears and millstone.
    {
        start = { 894, 1374, 20, 0, 21 },
        play = function()
            close_roof(908, 1367)   -- or it rains inside the inn
            clear_barks()           -- the inn's chatter goes with it
            fly_clock(892, 1702, 34, 0, 14, 21, 32, {
                { 0.5, function() set_weather(2, 0, 2, true) end },   -- heavy rain, at once
                { 3.5, lightning },
                { 7.0, lightning },
                { 10.5, function() set_weather(255) end },      -- clears at dawn
            })
            open_roof(897, 1716)
            fly(894, 1715, 24, 0, 5)
            wait(4)
        end,
    },

    -- 5. The whole world is open: one unbroken swoop from Paws up through
    --    the middle of Britain and over the castle, east to Cove, over the
    --    hills to Vesper in the desert, then the short crossing to Moonglow
    --    town and on to the observatory, the day passing on the way. It keeps
    --    to towns and land rather than open sea and mountain tops. Every roof
    --    stays off from here to the telescope, so the swoop looks into every
    --    building on the way.
    {
        start = { 894, 1715, 24, 0, 8 },
        play = function()
            open_all_roofs(true)
            fly_path_clock({
                { 870, 1440, 36, 0 },      -- Britain, through the middle
                { 937, 1236, 36, 0 },      -- Lord British's castle
                { 1605, 1297, 36, 90 },    -- Cove
                { 1880, 1080, 36, 90 },    -- inland, round the bay
                { 2155, 1139, 36, 90 },    -- Vesper
                { 2620, 1340, 36, 180 },   -- the shortest crossing, to Moonglow's north shore
                { 2711, 1505, 36, 180 },   -- Moonglow town
                { 2890, 1424, 26, 180 },   -- the observatory, orrery and all
            }, 40, 8, 19)   -- slow enough to take in what there is to explore
        end,
    },

    -- 6. Brion's telescope at the Moonglow observatory: push in as the
    --     picture fades, then the sky through the Avatar's eyes. The planets,
    --     stars and moons only show in first person.
    {
        start = { 2890, 1424, 26, 180, 19 },
        play = function()
            open_all_roofs(true)   -- already on in the full tour
            -- Early evening, sun still up: from the open observatory, glide
            -- over to the telescope slowly enough to take it in, then push in
            -- on the eyepiece and fade.
            camera_fly_to(2872, 1452, 22, 180, 4)
            wait(4)
            camera_fly_to(EYEPIECE[1], EYEPIECE[2], 8, 180, 4)
            wait(1)
            fade_out(3)
            wait(3.05)
            open_all_roofs(false)
            -- Night falls under the black.
            set_time_of_day(4, 0)
            -- Under the black: stand the Avatar on the east side of the
            -- balcony, the telescope behind them, eyes popped up above the
            -- rooftops. At 4 AM six planets are up in the east-north-east
            -- (yaw 310-355, 15-57 degrees up). Yaw 270 is north, 0 is east.
            teleport_party(2877, 0, 1452)
            tour_first_person(true, 345, 20)
            tour_first_person_look(345, 20, 0, 12)
            wait(0.5)
            fade_in(1.5)
            -- Drift up through the planets, a shooting star crossing the
            -- view left to right a few seconds in.
            tour_first_person_look(325, 40, 11)
            wait(4)
            tour_shooting_star(-25, 14, 45, 12, 1.6)
            wait(8)
        end,
    },

    -- 7. Into a dungeon with the party.
    {
        start = { 2222, 1671, 26, 0, 12 }, cut = true,
        play = function()
            place_party(2216, 1671)
            camera_follow_npc(AVATAR, 22, 0, 2)
            wait(2)
            set_npc_dest(AVATAR, 2228, 0, 1671)
            wait_for_avatar(2228, 1671, 6)
            wait(1)   -- a moment to take in the horror of the room
            -- Just inside the room: original combat, the Avatar opening with
            -- Energy Mist.
            tour_fight_original(60)
            local start = get_ticks()
            while tour_enemies_left() > 0 and get_ticks() - start < 20 do
                wait(0.5)
            end
            wait(2)
            tour_stop_fight()
        end,
    },

    -- 8. Turn-based combat: a dragon in its lair. Both sides play themselves,
    --     and the Avatar casts the listed spells, one a turn. It is a real
    --     fight, so it goes differently every time.
    {
        start = { 2692, 898, 24, 0, 12 }, cut = true,
        play = function()
            place_party(2690, 902)
            tour_spawn_monster(504, 2692, 888)
            camera_fly_to(2692, 892, 20, 0, 12)
            wait(1.5)
            tour_fight(43, 57, 33)   -- Explosion, Death Bolt, Lightning
            local start = get_ticks()
            while tour_enemies_left() > 0 and get_ticks() - start < 32 do
                wait(0.5)
            end
            wait(2)
            tour_stop_fight()
        end,
    },

    -- 9. Finale at the castle gate: fireworks either side, then fade out.
    {
        start = { 937, 1240, 28, 0, 21 }, cut = true,   -- dusk: lamps lit, sky not yet black
        setup = function()
            party_home()                      -- up from the dragon's lair
            tour_light_all(937, 1240, 30)     -- every lamp and candle round the gate
        end,
        play = function()
            camera_fly_to(937, 1236, 24, 0, 16)
            wait(1)
            -- Fireworks either side all the way to black: alternating, each a
            -- tile or two from the last so they don't repeat, then both
            -- sides together as the picture fades.
            local left, right = { 929, 1245 }, { 945, 1245 }
            local function burst(side)
                set_off_firework(side[1] + math.random(-2, 2), side[2] + math.random(-2, 1), 0)
            end
            for i = 1, 18 do   -- through the push-in and the hold on the gate
                burst((i % 2 == 1) and left or right)
                wait(0.8)
            end
            fade_out(2)
            for _ = 1, 3 do
                burst(left)
                burst(right)
                wait(0.6)
            end
            wait(0.3)   -- fully black before the tour ends
        end,
    },
}

local function play_stop(stop, alone)
    if stop.cut or alone then
        local s = stop.start
        cut_to(s[1], s[2], s[3], s[4], s[5], stop.setup)
    end
    stop.play()
end

function utility_release_tour()
    block_input()
    hide_ui_elements()
    local home = get_object_position(get_npc_object_id(AVATAR))
    if home then
        tour_home = { home[1], home[3] }
    end
    if ONLY_STOP > 0 then
        play_stop(stops[ONLY_STOP], true)
        return
    end
    for _, stop in ipairs(stops) do
        play_stop(stop, false)
    end
end
