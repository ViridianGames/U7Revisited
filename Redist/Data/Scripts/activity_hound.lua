-- Activity 9: Hound
-- Port of Exult's Hound_schedule (schedule.cc): keep close to the Avatar.
-- Within 20 tiles the NPC walks to about 1-2 tiles from him (a tile off
-- at random); within 3 tiles it just faces him. Farther than 20 it waits.
-- (The old version wandered at random around wherever the NPC stood.)

local AVATAR = 0

local function tile_distance(npc_id, other_id)
    local x1, _, z1 = get_npc_position(npc_id)
    local x2, _, z2 = get_npc_position(other_id)
    if not x1 or not x2 then
        return nil
    end
    return math.max(math.abs(math.floor(x1) - math.floor(x2)),
        math.abs(math.floor(z1) - math.floor(z2)))
end

function activity_hound(npc_id)
    debug_npc(npc_id, "hounding the Avatar")
    npc_frame(npc_id, 0)

    while true do
        local dist = tile_distance(npc_id, AVATAR)
        if not dist or dist > 20 then
            -- Too far (or no Avatar): check again soon.
            wait(0.5 + math.random())
        elseif dist < 3 then
            -- Close enough: face him and check again soon.
            face_npc(npc_id, AVATAR)
            npc_frame(npc_id, 0)
            wait(0.5 + math.random())
        else
            -- Aim for 1-2 tiles from the Avatar, a tile off at random.
            local ax, ay, az = get_npc_position(AVATAR)
            local tx = math.floor(ax) + math.random(-1, 1)
            local tz = math.floor(az) + math.random(-1, 1)
            local before = dist
            walk_to_pos(npc_id, tx + 0.5, ay, tz + 0.5, 1 + math.random(0, 1))
            local after = tile_distance(npc_id, AVATAR)
            if after and after >= before then
                -- Could not get closer: try again in a few seconds.
                wait(2.0 + math.random() * 3.0)
            end
        end
        coroutine.yield()
    end
end
