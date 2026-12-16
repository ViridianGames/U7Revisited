-- Activity 6: Farm
-- Port of Exult's Farmer_schedule (schedule.cc). The farmer goes to the
-- nearest uncut crops (shape 423, within 24 tiles; frame 3 of each group of
-- four is "cut"), swings the scythe at them until they are cut, and every
-- so often some of the farther crops of that kind grow a stage. Now and then
-- he wanders within 12 tiles of where he started, and says one of the
-- original lines (TEXT.FLX 0x43F-0x441 while cutting, 0x460-0x462 while
-- looking for crops).
-- (The old version wandered at random around wherever the farmer stood.)
--
-- Not ported: Exult puts a scythe (618) in the farmer's hand.

local CROP_SHAPE = 423

local CUT_LINES = {
    "Blast!",
    "Ouch - cut myself!",
    "These crops are tough!",
}
local WORK_LINES = {
    "Whew!  'Tis hot!",
    "Work...work...work...",
    "We need rain...",
}

local FRAME_STAND = 0
-- Two-handed swing: ready, raise, reach, strike.
local SWING_FRAMES = { 3, 7, 8, 9 }

local function say(npc_id, lines)
    if can_speak and not can_speak(npc_id) then
        return
    end
    if bark_npc then
        bark_npc(npc_id, lines[math.random(#lines)])
    end
end

-- Crops within 24 tiles, nearest first (Exult find_closest list).
local function crops_by_distance(npc_id)
    local npc_obj = get_npc_object_id(npc_id)
    if not npc_obj or npc_obj < 0 then
        return {}
    end
    local found = find_nearby(npc_obj, CROP_SHAPE, 24, 0) or {}
    local list = {}
    for i = 1, #found do
        list[#list + 1] = { id = found[i], d = distance_to(npc_id, found[i]) or 1e9 }
    end
    table.sort(list, function(a, b) return a.d < b.d end)
    return list
end

-- Exult Grow_crops: each of the farther half of the crops, one time in four,
-- grows a stage if it belongs to the group being cut (never to "cut").
local function grow_crops(npc_id, group0)
    local list = crops_by_distance(npc_id)
    for i = math.floor(#list / 2) + 1, #list do
        if math.random(4) == 1 then
            local id = list[i].id
            local f = get_object_frame(id) or 0
            local growth = ((f % 4) + 1) % 4
            if f - f % 4 == group0 and growth ~= 3 then
                set_object_frame(id, f - f % 4 + growth)
            end
        end
    end
end

function activity_farm(npc_id)
    debug_npc(npc_id, "farming")
    npc_frame(npc_id, FRAME_STAND)

    local cx, cy, cz = get_npc_position(npc_id)
    if not cx then
        while true do
            coroutine.yield()
        end
        return
    end

    local grow_count = 0
    local wandering = false

    while true do
        if wandering then
            loiter_step(npc_id, cx, cy, cz, 12)
            if math.random(2) == 1 then
                wandering = false
            end
        else
            -- find_crop
            if math.random(5) == 1 then
                say(npc_id, WORK_LINES)
            end
            local crop = nil
            local list = crops_by_distance(npc_id)
            for i = 1, #list do
                if (get_object_frame(list[i].id) or 0) % 4 ~= 3 then
                    crop = list[i].id
                    if math.random(3) == 1 then
                        break
                    end
                end
            end

            local reached = false
            if crop then
                walk_to_object(npc_id, crop, 1.5)
                reached = (distance_to(npc_id, crop) or 99) <= 2.5
            end

            if not reached then
                wandering = true
                wait(1.0 + math.random())
            else
                -- attack_crop / crop_attacked until it is cut.
                local group0 = (get_object_frame(crop) or 0)
                group0 = group0 - group0 % 4
                while true do
                    if (distance_to(npc_id, crop) or 99) > 2.5 then
                        break
                    end
                    face_npc(npc_id, crop)
                    for f = 1, #SWING_FRAMES do
                        npc_frame(npc_id, SWING_FRAMES[f])
                        wait(0.1)
                    end
                    npc_frame(npc_id, FRAME_STAND)
                    if math.random(8) == 1 then
                        say(npc_id, CUT_LINES)
                    end
                    if math.random(3) == 1 then
                        -- Cut down: frame 3 of the group.
                        local f = get_object_frame(crop) or 0
                        set_object_frame(crop, f - f % 4 + 3)
                        if math.random(4) == 1 then
                            wandering = true
                        end
                        if grow_count < 4 and math.random(2) == 1 then
                            grow_crops(npc_id, group0)
                            grow_count = grow_count + 1
                        end
                        wait(0.5 + math.random() * 2.0)
                        break
                    end
                    wait(0.25)
                end
            end
        end
        coroutine.yield()
    end
end
