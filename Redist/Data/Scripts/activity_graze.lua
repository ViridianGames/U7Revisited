-- Activity 17: Graze
-- Port of Exult's Graze_schedule (schedule.cc): a Loiter_schedule with a
-- 12-tile roam around where grazing started. The animal walks to a random
-- tile in that box, stands, then eats (frames 14 and 15, head down) a few
-- times before moving on. Fish (shape 0x1FD) only flick now and then.
-- (The old version walked to the nearest "grass" shapes 25-27, which were
-- placeholder IDs.)

local FISH_SHAPE = 0x1FD
local FRAME_STAND = 0
local FRAME_EAT_A = 14
local FRAME_EAT_B = 15

function activity_graze(npc_id)
    debug_npc(npc_id, "grazing")
    npc_frame(npc_id, FRAME_STAND)

    local cx, cy, cz = get_npc_position(npc_id)
    if not cx then
        while true do
            coroutine.yield()
        end
        return
    end

    local npc_obj = get_npc_object_id(npc_id)
    local is_fish = npc_obj and npc_obj >= 0 and get_object_shape and
        get_object_shape(npc_obj) == FISH_SHAPE

    local dist = 12
    local phase = 0

    while true do
        if phase == 0 then
            -- Exult: center - dist + rand() % (2 * dist), after a 0-2 s pause.
            wait(math.random() * 2.0)
            for _ = 1, 8 do
                local dest_x = cx - dist + math.random(0, 2 * dist - 1)
                local dest_z = cz - dist + math.random(0, 2 * dist - 1)
                if not (same_building and not same_building(cx, cz, dest_x, dest_z)) then
                    walk_to_pos(npc_id, dest_x, cy, dest_z, 1.5)
                    break
                end
            end
            phase = 1
        elseif phase <= 2 then
            if is_fish then
                if math.random(12) == 1 then
                    npc_frame(npc_id, FRAME_EAT_A)
                    wait(0.1)
                    npc_frame(npc_id, FRAME_EAT_B)
                    wait(0.1)
                    npc_frame(npc_id, FRAME_STAND)
                end
            else
                npc_frame(npc_id, FRAME_STAND)
            end
            phase = phase + 1
            wait(0.2)
        elseif phase == 3 and is_fish then
            phase = 0
        else
            -- Head down: frame 14 for 2-5 steps, then 15 for 2-5 more.
            local first = 2 + math.random(0, 3)
            local second = 2 + math.random(0, 3)
            for _ = 1, first do
                npc_frame(npc_id, FRAME_EAT_A)
                wait(0.1)
            end
            for _ = 1, second do
                npc_frame(npc_id, FRAME_EAT_B)
                wait(0.1)
            end
            npc_frame(npc_id, FRAME_STAND)
            -- Exult: keep grazing here until 4 + rand(4) < phase, then move on.
            if 4 + math.random(0, 3) < phase then
                phase = 0
            else
                phase = phase + 1
            end
            wait(0.2)
        end
        coroutine.yield()
    end
end
