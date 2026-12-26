--- Usecode function 0x60E, "Resurrect": what happens when the Avatar dies.
--- The screen goes black, the party's dead come back to life, and everyone
--- wakes in the Fellowship shelter in Paws, where Feridwyn or Brita explains
--- (utility_ship_0272). Dying before leaving Trinsic starts the game over.
---
--- The engine runs this with event 4 when the Avatar is truly dead, which only
--- happens once nobody else in the party is standing (MainState::StartDeathScene).
--- It blocks input until this returns, and holds the screen black between
--- fade_out and fade_in.
---
--- The original ran this function twice, the second time as event 2 a moment
--- later. Here it is one script with waits.

local FERIDWYN = 167
local BRITA = 168

-- The bed the Avatar wakes in. Every spot below is counted from it (x, z).
local BED = { 836, 1733 }

-- Where the others stand, facing the Avatar: x, z, direction (0 north, 2 east, 6 west).
-- The original's places around the bed, spread out a little: one tile apart
-- they hide each other here, and one of them was on the next cot.
local STANDING = {
    { -4, 0, 2 }, { 4, 0, 6 }, { 0, 2, 0 }, { -4, 2, 2 }, { 4, 2, 6 },
    { -4, -2, 2 }, { 4, -2, 6 }, { 2, 3, 0 }, { -2, 3, 0 },
}

-- The shelter's other beds, for companions who were unconscious.
local BEDS = {
    { -7, 0 }, { 8, 0 }, { 0, 8 }, { -7, 8 }, { 8, 8 }, { -17, 0 }, { -17, 8 },
}

-- The bed standing on this tile (the covers are the same shape, one lift up).
local function find_bed(x, z)
    for _, shape in ipairs({ 1011, 696 }) do
        for _, id in ipairs(find_nearby(get_avatar_ref(), shape, 30, 0)) do
            local pos = get_object_position(id)
            if math.floor(pos.x) == x and math.floor(pos.z) == z and pos.y < 0.5 then
                return id
            end
        end
    end
end

-- Lie in the bed on this tile. Getting up puts them on the floor beside it.
local function put_to_bed(npc, x, z)
    place_npc(npc, x + 1, 0, z - 2, 6)
    local bed = find_bed(x, z)
    if bed then
        lie_down(npc, bed)
    end
end

-- Dying close to the shelter: whatever killed the party must not follow it in.
local function end_fighting_nearby()
    for _, id in ipairs(find_nearby(get_avatar_ref(), 359, 40, 0)) do
        if is_npc(id) then
            local npc = get_npc_number(id)
            if get_schedule_type(npc) == 0 and not npc_id_in_party(npc) then
                set_schedule_type(npc, 12)
            end
        elseif is_creature(id) and get_team(id) == 1 then
            destroy_object(id)
        end
    end
end

-- Full health and mana, and free of everything but sleep.
local function heal(npc)
    for _, flag in ipairs({ 8, 7, 3, 2, 0, 9 }) do
        clear_item_flag(get_npc_object_id(npc), flag)
    end
    set_npc_property(npc, 3, get_npc_property(npc, 0))
    set_npc_property(npc, 5, get_npc_property(npc, 6))
end

local function can_come(npc)
    local id = get_npc_object_id(npc)
    return not is_dead(id) and get_npc_property(npc, 3) > 0
        and not get_item_flag(id, 1) and not get_item_flag(id, 7)
end

function utility_music_0270(eventid, objectref)
    if eventid ~= 4 then
        return
    end

    wait(1) -- see the Avatar fall
    fade_out(2)
    wait(2.1)

    -- Flag 87: a gate of Trinsic has been opened. Sandbox games never open it.
    if not get_flag(87) and not is_sandbox_mode() then
        restart_game()
        return
    end

    play_music(17)

    -- Flag 58: the party fell in or around Paws.
    local x, y, z = get_npc_position(0)
    local near_paws = x >= 753 and x < 900 and z >= 1595 and z < 1792 and y < 1
    set_flag(57, false)
    set_flag(58, near_paws)
    if near_paws then
        end_fighting_nearby()
    end

    for _, body in ipairs(get_dead_party(objectref)) do
        resurrect(body)
    end
    resurrect(objectref)

    -- The Avatar goes first, so that the camera and the search for beds are there.
    heal(0)
    clear_item_flag(objectref, 1)
    put_to_bed(0, BED[1], BED[2])

    local stood = 0
    local function stand_by(npc)
        stood = stood + 1
        local spot = STANDING[stood]
        if spot then
            place_npc(npc, BED[1] + spot[1], 0, BED[2] + spot[2], spot[3])
        end
    end

    local sleepers = {}
    for _, npc in ipairs(get_party_list2()) do
        if npc ~= 0 then
            local id = get_npc_object_id(npc)
            local asleep = get_item_flag(id, 1) or get_npc_property(npc, 3) <= 0
            heal(npc)
            clear_item_flag(id, 1)
            if asleep and #sleepers < #BEDS then
                sleepers[#sleepers + 1] = npc
                local bed = BEDS[#sleepers]
                put_to_bed(npc, BED[1] + bed[1], BED[2] + bed[2])
            else
                stand_by(npc)
            end
        end
    end

    -- The couple who run the shelter, unless they are fighting or in no state to.
    local hosts = {}
    if get_schedule_type(FERIDWYN) ~= 0 and get_schedule_type(BRITA) ~= 0 then
        for _, npc in ipairs({ FERIDWYN, BRITA }) do
            if can_come(npc) and not npc_id_in_party(npc) then
                stop_npc_schedule(npc)
                stand_by(npc)
                hosts[#hosts + 1] = npc
            end
        end
    end

    wait(1.5)
    fade_in(3)
    wait(2)
    for _, npc in ipairs(sleepers) do
        wait(random(1, 10) / 10)
        clear_npc_override_frame(npc)
    end
    wait(1.5)

    utility_ship_0272(hosts)

    clear_npc_override_frame(0)
    for _, npc in ipairs(hosts) do
        start_npc_schedule(npc)
        set_schedule_type(npc, 11)
    end
end
