--- Release video flythrough. In Sandbox mode, Ctrl+Shift+V starts or stops it.
--- The file is reloaded each time, so edit, save and press Ctrl+Shift+V again.
--- Ctrl+Shift+K saves the current view to tour_shots.txt as a line to paste here.
---
--- Moving the camera (angles in degrees, hours on a 24-hour clock):
---   fly(x, z, zoom, angle, seconds)
---       Fly there from wherever the camera is, near or far.
---   fly_clock(x, z, zoom, angle, seconds, from_hour, to_hour)
---       The same, with the clock running forward on the way.
---   orbit(x, z, zoom, turn, seconds)
---       Fly there while swinging around by turn degrees; 360 is all the way.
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
---
--- The voiceover: one short recording per line, in Audio/Trailer, named as in
--- VOICE_LINES below: 01_intro.wav and so on (wav, ogg or mp3). A line with no
--- recording is skipped. Recordings are read afresh each time the tour starts,
--- so record one again and press Ctrl+Shift+V to hear it.
--- Until then a computer voice can stand in: after changing any words, run
---   python3 Tools/make_trailer_voice.py
--- A recording of your own is always played instead of its stand-in.

-- 0 plays the whole tour. Set a stop's number to play just that one.
local ONLY_STOP = 0

-- The music for each stop: NN of Audio/Music/NNbg.ogg, or 0 for none. It loops,
-- fades out for the next one, and drops while a line is spoken. Give two stops in
-- a row the same number and it plays straight through both.
local MUSIC = {
    22,   -- 1. Trinsic: the title screen's theme
    22,   -- 2. Gaye's shop
    0,    -- 3. The Blue Boar: the harpsichord has the room to itself
    0,    -- 4. The storm and the mill: the rain uses the music channel
    25,   -- 5. The flight: Dragon's Flight
    33,   -- 6. The telescope: what plays at the observatory
    23,   -- 7. Lord British and the backpack: what plays at his castle
    11,   -- 8. The dungeon: one of the original's two combat tunes
    12,   -- 9. The dragon: the other one
    22,   -- 10. The finale
}

-- What to say, in order. The tour itself only uses the names; the words are for
-- reading from, and for make_trailer_voice.py. Say each at your own pace: a
-- scene waits for its line to end.
local VOICE_LINES = {
    { "01_intro",     "Hello!  I'm Anthony Salter, and this is Ultima VII: Revisited, a new engine for one of the greatest role-playing games ever made." },
    { "02_gaye",      "One of Ultima VII's most amazing features was its world simulation.  This is Gaye. She's a tailor in Britain. She spins the wool into thread, weaves the thread into cloth, and sews the cloth into clothing. These are not canned animations.  She is actually manipulating these objects in the world." },
    { "03_shops",     "And anything a villager can do, the player can do as well." },
    { "04_blue_boar", "And when the day is over, you can visit the Blue Boar, and maybe catch a performance of the Avatars!" },
    { "05_storm",     "There are new effects for rain, snow and fog." },
    { "06_mill",      "And our artists have done amazing work creating 3D versions of the 2D sprites.  Just look at this mill in Paws!" },
    { "07_world",     "The entire world is open to you. Go anywhere." },
    { "08_castle",    "Talk to anyone. And try to use everything" },
    { "09_cove",      "While we're very proud of this release, it's not fully tested." },
    { "10_vesper",    "Our next goal is to ensure that the story can be played to completion." },
    { "11_moonglow",  "We'd love for you to help us with that." },
    { "12_telescope", "There is also a first-person mode that will finally allow you to see the moons, stars and planets of Britannia." },
    { "12a_talk",     "We've also added plenty of quality-of-life improvements.  Conversations are easier to read." },
    { "12b_sort",     "And yes, you can finally sort your backpack." },
    { "13_dungeon",   "Combat has been improved.  A larger viewing area and the ability to pause at any time allows greater control." },
    { "14_dragon",    "And if that's not enough, there's finally a real turn-based combat option." },
    { "15_finale",    "I'd like to thank all my contributors for their amazing work putting this release together.  Ultima VII: Revisited. Come home to Brittania." },
}

local voices = {}          -- name -> { path, seconds }, for the lines recorded
local speaking_until = 0   -- when the line playing now will be over

-- A line's recording, or its computer-voice stand-in if it has none yet.
local function find_voice(name)
    for _, file in ipairs({ name .. ".wav", name .. ".ogg", name .. ".mp3", "standin/" .. name .. ".wav" }) do
        local path = "Audio/Trailer/" .. file
        local seconds = tour_load_voice(path)
        if seconds > 0 then
            return { path, seconds }
        end
    end
    return nil
end

local function load_voices()
    voices = {}
    speaking_until = 0
    for _, line in ipairs(VOICE_LINES) do
        voices[line[1]] = find_voice(line[1])
    end
end

-- Start a line and carry straight on.
local function say(name)
    local voice = voices[name]
    if voice and tour_play_voice(voice[1]) then
        speaking_until = get_ticks() + voice[2]
    end
end

-- Hold the shot until the line is over, with a breath after it.
local function finish_line()
    if speaking_until > 0 then
        local left = speaking_until + 0.4 - get_ticks()
        if left > 0 then
            wait(left)
        end
        speaking_until = 0
    end
end

local function fly(x, z, zoom, angle, seconds)
    camera_fly_to(x, z, zoom, angle, seconds)
    wait(seconds)
end

-- Swings around while flying there. turn is in degrees: 360 goes once all the
-- way round and ends at the angle it began with, -360 does it the other way.
local function orbit(x, z, zoom, turn, seconds)
    camera_orbit(x, z, zoom, turn, seconds)
    wait(seconds)
end

-- The logo and the web address, ready for tour_show_title. Only for a stop's
-- setup, while the screen is black: it takes a moment.
local function load_title()
    tour_load_title("Images/trailer_logo.png", "U7Revisited.com")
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

-- A flight along a list of views, { x, z, zoom, angle, ... } each, with the
-- clock running from from_hour to to_hour over the whole of it. A view can have:
--   fly    seconds to get there from the last view with one. A view without it
--          is only passed through, shaping the way to the next.
--   stop   seconds to rest there (longer if its line isn't over)
--   say    a voice line, starting just before the camera arrives,
--   early  or this many seconds before (default 1)
-- Lines never cut each other off: a late one holds up the next.
local function fly_tour(views, from_hour, to_hour)
    local events = {}
    local clock, line_over = 0, 0   -- seconds from the start of the flight
    local path = {}                 -- the views since the last stop
    for _, v in ipairs(views) do
        for i = 1, 4 do path[#path + 1] = v[i] end
        if v.fly then
            local leg, seconds = path, v.fly
            path = {}
            events[#events + 1] = { clock, function() camera_fly_path(seconds, table.unpack(leg)) end }
            local arrive = clock + seconds
            clock = arrive + (v.stop or 0)
            if v.say then
                local at = math.max(arrive - (v.early or 1), line_over, 0)
                events[#events + 1] = { at, function() say(v.say) end }
                if voices[v.say] then
                    line_over = at + voices[v.say][2] + 0.3
                end
                if v.stop then
                    clock = math.max(clock, line_over)
                end
            end
        end
    end
    table.sort(events, function(a, b) return a[1] < b[1] end)
    run_clock(clock, from_hour, to_hour, events)
end

-- The wait is a touch shorter than the fade: the engine drops the black as
-- soon as a fade-out finishes.
-- setup, if given, runs while the screen is black, after the clock is set.
local function cut_to(x, z, zoom, angle, hour, setup)
    fade_out(1)
    wait(1.05)   -- fully black before anything moves
    tour_stop_fight()   -- if one was still going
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
-- One garment takes about 26 seconds.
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

    sew_next_garment = { shape = 249, frame = 2, cloth = 0 }   -- the shiny blue dress, from blue cloth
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

-- Lord British on his throne at once, wherever he was. Left to the Sit activity
-- he walks up from the foot of the dais, or goes back to whatever chair he was
-- already using.
local LORD_BRITISH = 23

local function seat_lord_british()
    local x, z = 935, 1136   -- his throne, shape 292
    set_npc_pos(LORD_BRITISH, x, 1, z)   -- 1: on top of the dais
    npc_frame(LORD_BRITISH, 0)   -- up from any other chair
    for _, throne in ipairs(find_nearby(get_npc_object_id(LORD_BRITISH), 292, 3, 0) or {}) do
        local at = get_object_position(throne)
        if at and math.floor(at.x) == x and math.floor(at.z) == z then
            sit_down(LORD_BRITISH, throne)
        end
    end
    set_schedule_type(LORD_BRITISH, 16)   -- 16 is Sit: he stays there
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

-- Coop sings with the band, facing south to the room. These are his own
-- frames, facing south: standing, hands to his heart, a hand held out, one
-- raised, an arm swept wide. Each is a frame and how long he holds it.
local COOP = 54
local COOP_STANDING = 16
local COOP_SINGING = {
    { 23, 0.9 }, { 22, 0.8 }, { 16, 0.4 }, { 24, 0.9 }, { 23, 0.6 },
    { 19, 1.0 }, { 16, 0.4 }, { 22, 0.8 }, { 24, 0.8 }, { 23, 1.0 },
}

local function coop_sings(seconds)
    set_npc_facing(COOP, 4)
    local over = get_ticks() + seconds
    local next_pose = 1
    while get_ticks() < over do
        local pose = COOP_SINGING[next_pose]
        set_npc_override_frame(COOP, pose[1])
        wait(math.min(pose[2], over - get_ticks()))
        next_pose = next_pose % #COOP_SINGING + 1
    end
    -- Not clear_npc_override_frame: that has him step aside, as if off a chair.
    set_npc_override_frame(COOP, COOP_STANDING)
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

-- lightning() is only the flash. The storm thunders by itself too, but at
-- random, and in a storm this short it mostly doesn't.
local function thunderbolt()
    lightning()
    play_sound_effect(62)
end

-- What's in the prop backpack before it is sorted: shape, frame, and where in
-- the pack it lies.
local MESSY_PACK = {
    { 340, 1, 60, 30 }, { 340, 3, 12, 8 }, { 340, 4, 40, 38 }, { 340, 0, 75, 12 },   -- potions
    { 377, 0, 30, 20 }, { 377, 16, 55, 5 }, { 377, 4, 5, 35 }, { 377, 9, 68, 40 },   -- food
    { 616, 9, 22, 30 }, { 595, 0, 48, 16 }, { 595, 0, 8, 22 }, { 642, 3, 64, 20 },
    { 797, 1, 34, 6 }, { 797, 0, 78, 34 }, { 760, 2, 18, 42 }, { 760, 5, 52, 44 },
    { 641, 4, 84, 24 }, { 641, 9, 28, 46 }, { 644, 7, 72, 2 }, { 627, 2, 2, 2 },
}

-- Glide the pointer to an answer (or the pack's "sort"), and click it.
local function pick(what, seconds)
    if tour_point_at(what, seconds) then
        wait(seconds + 0.4)
    end
    tour_click()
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
    -- 1. Trinsic, morning: the opening shot. It holds the original's fixed view
    --    just long enough to look familiar, then turns all the way around the
    --    crossroads, with the logo and the web address over the first half.
    {
        start = { 1071, 2209, 20, 0, 8 }, cut = true,
        setup = load_title,
        play = function()
            camera_fly_to(1058, 2214, 24, 0, 3.2)
            wait(1)     -- the picture is up
            say("01_intro")
            wait(2.3)
            camera_orbit(1050, 2218, 32, 360, 9)
            tour_show_title(1.2)   -- as he names the game
            wait(5.5)
            tour_hide_title(1.2)   -- the rest of the turn has the screen to itself
            wait(3.5)
            finish_line()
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
            wait(1.5)
            say("02_gaye")
            wait(24.5)   -- the clothes are on the table and the scraps picked up
            -- Pull back along the row: the baker and the other shops are open too.
            finish_line()
            say("03_shops")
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
            set_npc_facing(COOP, 4)   -- south, to the room
            open_roof(908, 1367)
        end,
        play = function()
            camera_fly_to(894, 1374, 20, 0, 9)
            wait(0.8)
            say("04_blue_boar")
            wait(8.2)   -- the push-in ends here
            finish_line()   -- the harpsichord has the room to itself
            local instruments = blue_boar_instruments()
            for _, inst in ipairs(instruments) do
                play_instrument(inst[1], inst[2])
            end
            coop_sings(7.8)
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
                { 3.0, thunderbolt },
                { 5.0, function() say("05_storm") end },
                { 9.2, thunderbolt },   -- once the line is over
                { 10.5, function() set_weather(255) end },      -- clears at dawn
            })
            open_roof(897, 1716)
            finish_line()
            say("06_mill")
            fly(894, 1715, 24, 0, 5)
            wait(4)
        end,
    },

    -- 5. The whole world is open: up from Paws to the middle of Britain and
    --    on to the castle, east to Cove, over the hills to Vesper in the
    --    desert, then the short crossing to Moonglow town and on to the
    --    observatory, resting a moment at each, the day passing on the way.
    --    It keeps to towns and land rather than open sea and mountain tops.
    --    Every roof stays off from here to the telescope, so the flight looks
    --    into every building on the way.
    {
        start = { 894, 1715, 24, 0, 8 },
        play = function()
            open_all_roofs(true)
            fly_tour({
                -- Britain, through the middle
                { 890, 1400, 56, 0, fly = 5.5, stop = 1.5, say = "07_world", early = 4 },
                -- Lord British's castle
                { 937, 1212, 56, 0, fly = 4, stop = 1.5, say = "08_castle" },
                -- Cove
                { 1592, 1294, 56, 90, fly = 8, stop = 1.5, say = "09_cove" },
                -- inland, round the bay, to Vesper
                { 1880, 1080, 44, 90 },
                { 2154, 1160, 56, 90, fly = 8, stop = 1.5, say = "10_vesper" },
                -- the shortest crossing, to Moonglow's north shore, and the town
                { 2620, 1340, 44, 180 },
                { 2685, 1543, 56, 180, fly = 8.5, stop = 1.5, say = "11_moonglow" },
                -- the observatory, orrery and all
                { 2890, 1424, 26, 180, fly = 4 },
            }, 8, 19)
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
            say("12_telescope")
            wait(4)
            camera_fly_to(EYEPIECE[1], EYEPIECE[2], 8, 180, 4)
            wait(1)
            fade_out(3)
            wait(3.05)
            finish_line()   -- silence for the planets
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

    -- 7. Quality of life: a word with Lord British on his throne, in the new
    --    lettering, then a jumbled backpack put straight with one click. The
    --    world stands still while people talk, the camera and the fade too, so
    --    the picture has to be up before he starts.
    {
        start = { 928, 1141, 18, 0, 12 }, cut = true,
        setup = function()
            place_party(930, 1143)
            seat_lord_british()   -- as at noon
            open_roof(935, 1142)
            tour_set_flag(152, false)   -- so he greets the Avatar as if for the first time
        end,
        play = function()
            wait(1.2)
            tour_pointer(330, 250)
            say("12a_talk")
            npc_interact(23, 1)
            wait(4.5)      -- "You see your old friend Lord British..."
            tour_click()
            wait(4)        -- "Welcome, my friend..."
            tour_click()   -- the answers come up
            wait(0.8)
            pick("bye", 1)
            wait(3.5)      -- "Must we go through this formality?"
            finish_line()
            tour_end_talk()

            wait(0.5)
            tour_open_pack(200, 130, MESSY_PACK)
            say("12b_sort")
            wait(1.5)
            pick("sort", 1.2)
            wait(2.5)
            finish_line()
            tour_close_pack()
            tour_pointer()
        end,
    },

    -- 8. Into a dungeon with the party.
    {
        start = { 2222, 1671, 26, 0, 12 }, cut = true,
        play = function()
            place_party(2216, 1671)
            say("13_dungeon")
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

    -- 9. Turn-based combat: a dragon in its lair. Both sides play themselves,
    --     and the Avatar casts the listed spells, one a turn. It is a real
    --     fight, so it goes differently every time, but it always ends a few
    --     seconds after the last spell is begun, dead dragon or not.
    {
        start = { 2692, 898, 24, 0, 12 }, cut = true,
        play = function()
            place_party(2690, 902)
            tour_spawn_monster(504, 2692, 888)
            camera_fly_to(2692, 892, 20, 0, 12)
            say("14_dragon")
            wait(1.5)
            tour_fight(43, 57)   -- Explosion, then Death Bolt (Corp Por)
            local start = get_ticks()
            while tour_spells_left() > 0 and tour_enemies_left() > 0 and get_ticks() - start < 27 do
                wait(0.1)
            end
            -- The bolt lands about three seconds after the Avatar begins it.
            -- The fight carries on into the fade, and the cut ends it.
            wait(4)
        end,
    },

    -- 10. Finale at the castle gate: fireworks either side, the logo and the web
    --     address halfway through, then fade out.
    {
        start = { 937, 1240, 28, 0, 21 }, cut = true,   -- dusk: lamps lit, sky not yet black
        setup = function()
            party_home()                      -- up from the dragon's lair
            tour_light_all(937, 1240, 30)     -- every lamp and candle round the gate
            load_title()
        end,
        play = function()
            camera_fly_to(937, 1236, 24, 0, 16)
            wait(1)
            say("15_finale")
            -- Fireworks either side all the way to black: alternating, each a
            -- tile or two from the last so they don't repeat, then both
            -- sides together as the picture fades.
            local left, right = { 929, 1245 }, { 945, 1245 }
            local function burst(side)
                set_off_firework(side[1] + math.random(-2, 2), side[2] + math.random(-2, 1), 0)
            end
            for i = 1, 18 do   -- through the push-in and the hold on the gate
                if i == 8 then   -- about 6.5 seconds in, on "Ultima VII: Revisited"
                    tour_show_title(1.5)
                end
                burst((i % 2 == 1) and left or right)
                wait(0.8)
            end
            fade_out(2)
            tour_music(0, 2)   -- the music goes with the picture
            for _ = 1, 3 do
                burst(left)
                burst(right)
                wait(0.6)
            end
            wait(0.3)   -- fully black before the tour ends
        end,
    },
}

local playing = nil   -- the track of the stop before

local function play_stop(number, alone)
    local stop = stops[number]
    local track = MUSIC[number] or 0
    if stop.cut or alone then
        -- New music goes with the new picture: the old fades out as the screen
        -- does, and the new starts as it fades back in.
        if track ~= playing then
            tour_music(0, 1)
        end
        local s = stop.start
        cut_to(s[1], s[2], s[3], s[4], s[5], function()
            if stop.setup then
                stop.setup()
            end
            tour_music(track, 0)   -- plays straight on if it's the same one
        end)
    else
        tour_music(track, 1)
    end
    playing = track
    stop.play()
    finish_line()   -- never cut away in the middle of a sentence
end

function utility_release_tour()
    block_input()
    hide_ui_elements()
    local home = get_object_position(get_npc_object_id(AVATAR))
    if home then
        tour_home = { home[1], home[3] }
    end
    playing = nil
    load_voices()   -- before anything moves: reading the files takes a moment
    if ONLY_STOP > 0 then
        play_stop(ONLY_STOP, true)
        return
    end
    for number = 1, #stops do
        play_stop(number, false)
    end
end
