-- Activity 25: Kid Games
-- Port of Exult's Kid_games_schedule (schedule.cc): a game of tag. The
-- child makes a list of the other children playing within 16 tiles and
-- chases them one at a time (only those still within 16 tiles). Between
-- chases it loiters within 10 tiles of where it started playing.
-- (The old version ran to random spots around wherever the child stood.)

local KID_GAMES = 25

function activity_kid_games(npc_id)
    debug_npc(npc_id, "playing tag")
    npc_frame(npc_id, 0)

    local cx, cy, cz = get_npc_position(npc_id)
    if not cx then
        while true do
            coroutine.yield()
        end
        return
    end

    local kids = {}

    local function distance_to_npc(other)
        local x1, _, z1 = get_npc_position(npc_id)
        local x2, _, z2 = get_npc_position(other)
        if not x1 or not x2 then
            return 99
        end
        return math.max(math.abs(math.floor(x1) - math.floor(x2)),
            math.abs(math.floor(z1) - math.floor(z2)))
    end

    while true do
        -- Take the next child off the list, skipping any who ran too far.
        local kid = nil
        while #kids > 0 do
            local k = table.remove(kids)
            if distance_to_npc(k) < 16 then
                kid = k
                break
            end
        end

        local chased = false
        if kid then
            -- Chase: run to where the other child is now.
            local kx, ky, kz = get_npc_position(kid)
            if kx then
                local before = distance_to_npc(kid)
                walk_to_pos(npc_id, kx, ky, kz, 1.0)
                chased = distance_to_npc(kid) < before or distance_to_npc(kid) <= 1
                wait(0.25)
            end
        else
            -- Nobody left to chase: look for children playing nearby.
            local near = find_nearby_npcs(npc_id, 16, KID_GAMES) or {}
            for i = 1, #near do
                kids[#kids + 1] = near[i]
            end
        end

        -- Exult: no chase this turn (or it failed), so wander around the start.
        if not chased then
            loiter_step(npc_id, cx, cy, cz, 10)
        end
        coroutine.yield()
    end
end
