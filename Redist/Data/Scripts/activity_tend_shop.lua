-- Activity 7: Tend Shop
-- Exult runs tend shop as a Loiter_schedule with a 3-tile roam (actors.cc
-- set_schedule_type), so a shopkeeper keeps to the few tiles around the
-- spot in schedule.dat: behind the counter, in front of it, among the goods.
-- (The old version walked to the nearest shape 890/891 anywhere in the
-- world, which sent the shopkeepers of a whole row of shops into one corner.)
function activity_tend_shop(npc_id)
    debug_npc(npc_id, "tending shop")
    npc_frame(npc_id, 0)

    -- The activity starts on arrival, so this is the schedule spot.
    local cx, cy, cz = get_npc_position(npc_id)
    if not cx then
        while true do
            coroutine.yield()
        end
        return
    end

    local dist = 3

    while true do
        -- Exult loiter: about 1 in 3 cycles, tend a nearby shutter or lamp.
        if math.random(3) == 1 and try_street_maintenance then
            try_street_maintenance(npc_id)
        end

        -- Exult: walk_to_tile(..., delay = rand() % 2000 ms)
        local pause = math.random() * 2.0
        if wait then
            wait(pause)
        else
            coroutine.yield()
        end

        -- Exult: center - dist + rand() % (2 * dist), a tile in [-3, +2].
        local walked = false
        for _ = 1, 8 do
            local dest_x = cx - dist + math.random(0, 2 * dist - 1)
            local dest_z = cz - dist + math.random(0, 2 * dist - 1)

            local nx, _, nz = get_npc_position(npc_id)
            if nx and math.floor(dest_x) == math.floor(nx) and math.floor(dest_z) == math.floor(nz) then
                -- Same tile as now; pick another.
            elseif same_building and not same_building(cx, cz, dest_x, dest_z) then
                -- Stay inside the shop.
            else
                walk_to_pos(npc_id, dest_x, cy, dest_z, 1.5)
                walked = true
                break
            end
        end

        if not walked then
            coroutine.yield()
        end

        coroutine.yield()
    end
end
