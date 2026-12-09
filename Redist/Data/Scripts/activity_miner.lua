-- Activity 8: Miner
-- Port of Exult's Miner_schedule (schedule.cc). The miner picks one of the
-- ore pieces (shapes 915, 916) within 24 tiles that is not yet dust
-- (frame 3), walks up and works it with a pick. Now and then a blow breaks
-- the ore down a stage, until it is dust; sometimes the piece turns out to
-- hold a gold nugget (645) or, past the first stage, a gem (760), which is
-- left lying where the ore was. Between pieces he may loiter within 12 tiles
-- of where he started. Lines are the original's (TEXT.FLX 0x442-0x447).
-- (The old version only cycled frames 0-3 where the miner stood.)
--
-- Not ported: Exult puts a pick (624) in the miner's hand, and marks the
-- nugget or gem temporary, so it is gone when the area is next unloaded.

local ORE_SHAPES = { 915, 916 }
local GOLD_SHAPE = 645
local GEM_SHAPE = 760

local MINER_LINES = {
    "Still no gold!",
    "Whew!",
    "Am I not worthy?",
}
local MINER_GOLD_LINES = {
    "Eureka!",
    "I am rich!",
    "I must be worthy!",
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

-- Ore within 24 tiles that is not yet dust.
local function find_ore(npc_id)
    local npc_obj = get_npc_object_id(npc_id)
    if not npc_obj or npc_obj < 0 then
        return nil
    end
    local ores = {}
    for s = 1, #ORE_SHAPES do
        local found = find_nearby(npc_obj, ORE_SHAPES[s], 24, 0) or {}
        for i = 1, #found do
            if (get_object_frame(found[i]) or 0) < 3 then
                ores[#ores + 1] = found[i]
            end
        end
    end
    if #ores == 0 then
        return nil
    end
    return ores[math.random(#ores)]
end

-- The ore was hiding a nugget or a gem: replace it with one.
local function strike_it_rich(npc_id, ore, frame)
    say(npc_id, MINER_GOLD_LINES)
    local pos = get_object_position(ore)
    local shape, new_frame
    if frame == 0 then
        shape, new_frame = GOLD_SHAPE, math.random(0, 1)
    else
        shape, new_frame = GEM_SHAPE, math.random(0, 9)
    end
    remove_item(ore)
    if not pos then
        return
    end
    local item = create_new_object(shape)
    if item then
        set_object_frame(item, new_frame)
        update_last_created({ pos.x, pos.y, pos.z })
    end
end

function activity_miner(npc_id)
    debug_npc(npc_id, "mining")
    npc_frame(npc_id, FRAME_STAND)

    local cx, cy, cz = get_npc_position(npc_id)
    if not cx then
        while true do
            coroutine.yield()
        end
        return
    end

    while true do
        local ore = find_ore(npc_id)
        local reached = false
        if ore then
            walk_to_object(npc_id, ore, 1.5)
            reached = (distance_to(npc_id, ore) or 99) <= 2.5
        end

        if not reached then
            -- Exult wander: half the time loiter, else look again.
            wait(1.0 + math.random())
            if math.random(2) == 1 then
                loiter_step(npc_id, cx, cy, cz, 12)
            end
        else
            -- attack_ore / ore_attacked until this piece is done.
            while true do
                if not get_object_position(ore) or (distance_to(npc_id, ore) or 99) > 2.5 then
                    break
                end
                face_npc(npc_id, ore)
                for f = 1, #SWING_FRAMES do
                    npc_frame(npc_id, SWING_FRAMES[f])
                    wait(0.1)
                end
                npc_frame(npc_id, FRAME_STAND)

                local done = false
                if math.random(6) == 1 then
                    -- Break up a piece.
                    local frame = get_object_frame(ore) or 0
                    if frame >= 3 then
                        done = true
                    elseif math.random(0, 3 + 2 * frame) == 0 then
                        strike_it_rich(npc_id, ore, frame)
                        done = true
                    else
                        set_object_frame(ore, frame + 1)
                        done = (frame + 1 >= 3)
                    end
                end
                if math.random(4) == 1 then
                    say(npc_id, MINER_LINES)
                end
                wait(0.5 + math.random() * 2.0)
                if done then
                    break
                end
            end
        end
        coroutine.yield()
    end
end
