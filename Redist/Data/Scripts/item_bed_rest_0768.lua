--- Usecode 0x800: the Avatar uses a bed or a laid-out bedroll. Someone objects if
--- there is fighting to do; otherwise the Avatar walks up to it and sleeps
--- (utility_clock_0290).

-- Tiles a bed covers, west and north of its own tile.
local BED_SIZE = { [1011] = { 3, 5 }, [696] = { 5, 3 } }

--- Send the Avatar to the nearest free tile beside a bed. The bed's own script gets
--- the event on arrival. (path_run_usecode only finds scripts of shapes, so the
--- original's function numbers for this are events of the bed here.)
---@param bed integer The bed or bedroll
---@param shape integer The shape whose script is to run
---@param event integer The event to run it with
---@param width integer Tiles covered, west from its own tile
---@param depth integer Tiles covered, north from its own tile
---@return boolean there True if the Avatar is beside it already: nothing will be run
---@return boolean walking True if the Avatar is on the way
function walk_to_bed(bed, shape, event, width, depth)
    local pos = get_object_position(bed)
    local me = get_object_position(get_avatar_ref())
    local east, south = math.floor(pos[1]) + 1, math.floor(pos[3]) + 1
    local west, north = east - width - 1, south - depth - 1
    local my_x, my_z = math.floor(me[1]), math.floor(me[3])

    if my_x >= west and my_x <= east and my_z >= north and my_z <= south
        and math.abs(me[2] - pos[2]) < 1 then
        return true, false
    end

    -- path_run_usecode counts anyone this close as arrived, and would run the bed's
    -- script from inside itself. Leave that case to the caller.
    local ARRIVED = 0.8

    local beside = {}
    for x = west, east do
        for z = north, south do
            local edge = x == west or x == east or z == north or z == south
            if edge and not is_blocked(x, pos[2], z) then
                local far = math.max(math.abs(x + 0.5 - me[1]), math.abs(z + 0.5 - me[3]))
                if far <= ARRIVED and math.abs(me[2] - pos[2]) < 1 then
                    return true, false
                end
                beside[#beside + 1] = { x = x, z = z, far = far }
            end
        end
    end
    table.sort(beside, function(a, b) return a.far < b.far end)

    -- A few tries are enough: each one that fails is a full search for a way.
    for i = 1, math.min(#beside, 4) do
        local spot = { beside[i].x + 0.5, pos[2], beside[i].z + 0.5 }
        if path_run_usecode(spot, shape, bed, event, true) then
            return false, true
        end
    end
    return false, false
end

--- Who speaks for the party about sleeping (fn_0900).
---@return integer|nil npc The companion's NPC number, nil if the Avatar is to speak
---@return string|nil name The companion's name
function rest_speaker()
    local npc = utility_random_npc_id_0901_0902_1024()
    if npc == 0 or npc == 356 or npc == -356 then
        return nil
    end
    npc = math.abs(npc)
    local names = get_party_members()
    for i, id in ipairs(get_party_list2()) do
        if id == npc then
            return npc, names[i]
        end
    end
    return nil
end

-- The covers are the same shape as the bed, and lie on top of it.
local function bed_under(objectref)
    if get_object_frame(objectref) < 3 or utility_is_bedroll_0769(objectref) then
        return objectref
    end
    local pos = get_object_position(objectref)
    for _, id in ipairs(find_nearby(objectref, get_object_shape(objectref), 2, 0)) do
        local at = get_object_position(id)
        if get_object_frame(id) < 3
            and math.floor(at[1]) == math.floor(pos[1])
            and math.floor(at[3]) == math.floor(pos[3])
            and at[2] < pos[2] and pos[2] - at[2] < 2 then
            return id
        end
    end
    return objectref
end

function item_bed_rest_0768(objectref)
    close_gumps()
    set_flag(744, false)

    if in_combat() then
        local npc, name = rest_speaker()
        start_conversation()
        if npc then
            switch_talk_to(npc)
            add_dialogue(name .. " glares. \"This is no time to sleep! Look alive!\"")
        else
            switch_talk_to(0, is_player_female() and 1 or 0)
            add_dialogue("\"This is no time to sleep! Look alive!\"")
        end
        end_conversation()
        if utility_is_bedroll_0769(objectref) then
            utility_retrieve_bedroll_0292(1, objectref)
        end
        return
    end

    local bed = bed_under(objectref)
    local shape = get_object_shape(bed)
    local size = BED_SIZE[shape]
    halt_scheduled(-356)
    local there, walking = walk_to_bed(bed, shape, 7, size[1], size[2])
    if there then
        utility_clock_0290(1, bed)
    elseif not walking then
        flash_mouse(0)
    end
end
