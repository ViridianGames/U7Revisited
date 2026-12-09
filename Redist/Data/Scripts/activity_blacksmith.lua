-- Activity 13: Blacksmith
-- Port of Exult's Forge_schedule (schedule.cc), using the smithy's own
-- firepit (739), bellows (431), anvil (991) and trough (719) within 24
-- tiles. One cycle: go to the firepit, work the bellows (the fire glows
-- brighter), hammer at the anvil, fill the trough if it is empty, quench.
-- (The old version walked to the nearest anvil anywhere in the world.)
--
-- Not ported: Exult also carries a sword blank (668) from the firepit to the
-- anvil to the trough, and puts tongs (994) and a hammer (623) in his hand.

local FIREPIT_SHAPE = 739
local BELLOWS_SHAPE = 431
local ANVIL_SHAPE = 991
local TROUGH_SHAPE = 719

local FRAME_STAND = 0
local FRAME_REACH = 1
local FRAME_BOW = 11
-- One-handed swing: raise, reach, strike.
local HAMMER_FRAMES = { 4, 5, 6 }

local function walk_near(npc_id, object_id, dx, dz)
    local tx, ty, tz = object_tile(object_id)
    if not tx then
        return false
    end
    tx, tz = tx + (dx or 0), tz + (dz or 0)
    walk_to_pos(npc_id, tx + 0.5, ty, tz + 0.5, 1.5)
    local x, _, z = get_npc_position(npc_id)
    return x and math.abs(math.floor(x) - tx) <= 1 and math.abs(math.floor(z) - tz) <= 1
end

local function reach(npc_id, object_id)
    face_npc(npc_id, object_id)
    npc_frame(npc_id, FRAME_REACH)
    wait(0.25)
    npc_frame(npc_id, FRAME_STAND)
end

-- Exult use_bellows: bow and pump seven times; the fire comes up to frame 3.
local function work_bellows(npc_id, bellows, firepit)
    if not walk_near(npc_id, bellows, 3, 0) then
        return false
    end
    face_npc(npc_id, bellows)
    for i = 1, 7 do
        npc_frame(npc_id, FRAME_BOW)
        for f = 1, 2 do
            set_object_frame(bellows, f)
            wait(0.1)
        end
        set_object_frame(bellows, 0)
        npc_frame(npc_id, FRAME_STAND)
        if i <= 3 then
            set_object_frame(firepit, i)
        end
        wait(0.1)
    end
    set_object_frame(bellows, 0)
    return true
end

local function hammer(npc_id, anvil)
    if not walk_near(npc_id, anvil, 0, 1) then
        return false
    end
    face_npc(npc_id, anvil)
    for _ = 1, 3 do
        for f = 1, #HAMMER_FRAMES do
            npc_frame(npc_id, HAMMER_FRAMES[f])
            wait(0.15)
        end
        npc_frame(npc_id, FRAME_STAND)
        wait(0.3)
    end
    return true
end

-- Exult walk_to_trough / fill_trough: an empty trough (frame 0) is filled.
local function fill_trough(npc_id, trough)
    if (get_object_frame(trough) or 0) ~= 0 then
        return
    end
    if not walk_near(npc_id, trough, 0, 2) then
        return
    end
    face_npc(npc_id, trough)
    set_object_frame(trough, 3)
    npc_frame(npc_id, FRAME_BOW)
    wait(0.25)
    npc_frame(npc_id, FRAME_STAND)
end

-- Exult use_trough: from the anvil to the trough, bow over it; the water
-- level drops a frame.
local function quench(npc_id, anvil, trough)
    if not walk_near(npc_id, anvil, 0, 1) then
        return
    end
    reach(npc_id, anvil)
    if not walk_near(npc_id, trough, 0, 2) then
        return
    end
    face_npc(npc_id, trough)
    npc_frame(npc_id, FRAME_BOW)
    wait(0.25)
    set_object_frame(trough, math.max(0, (get_object_frame(trough) or 0) - 1))
    npc_frame(npc_id, FRAME_STAND)
end

function activity_blacksmith(npc_id)
    debug_npc(npc_id, "working as blacksmith")
    npc_frame(npc_id, FRAME_STAND)

    while true do
        local firepit = find_closest_of_shapes(npc_id, FIREPIT_SHAPE, 24)
        local bellows = find_closest_of_shapes(npc_id, BELLOWS_SHAPE, 24)
        local anvil = find_closest_of_shapes(npc_id, ANVIL_SHAPE, 24)
        local trough = find_closest_of_shapes(npc_id, TROUGH_SHAPE, 24)

        if not firepit or not bellows or not anvil then
            -- Exult: "uh-oh... try again in a few seconds".
            wait(2.5)
        else
            if walk_near(npc_id, firepit, 0, 0) then
                reach(npc_id, firepit)
                if work_bellows(npc_id, bellows, firepit) then
                    if walk_near(npc_id, firepit, 0, 0) then
                        reach(npc_id, firepit)
                    end
                    if hammer(npc_id, anvil) and trough then
                        fill_trough(npc_id, trough)
                        quench(npc_id, anvil, trough)
                    end
                end
            end
            wait(0.25)
        end
        coroutine.yield()
    end
end
