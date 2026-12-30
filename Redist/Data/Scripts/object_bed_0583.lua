--- Usecode 0x247: a rolled-up bedroll. Used on the ground, it is laid out as a
--- bed (shape 1011, frame 17), if there is room.
---@param eventid integer 1 used; 7 the Avatar has walked up to it; 2 lay it out
---@param objectref integer The bedroll

-- Laid out, it covers 3 x 5 tiles, west and north of its own tile.
local WIDTH, DEPTH = 3, 5

local function has_room(pos)
    local x, z = math.floor(pos[1]), math.floor(pos[3])
    for dx = 0, WIDTH - 1 do
        for dz = 0, DEPTH - 1 do
            if is_blocked(x - dx, pos[2], z - dz) then
                return false
            end
        end
    end
    return true
end

function object_bed_0583(eventid, objectref)
    if eventid == 1 then
        if get_container(objectref) or get_object_frame(objectref) ~= 0 then
            return
        end
        -- Off the map for a moment, so that it is not in its own way.
        local pos = get_object_position(objectref)
        if not set_last_created(objectref) then
            return
        end
        local room = has_room(pos)
        update_last_created(pos)
        if not room then
            utility_apply_value_action_alt_1023("@There is no room for thy bedroll there.@")
            return
        end
        close_gumps()
        halt_scheduled(-356)
        if walk_to_bed(objectref, 583, 7, WIDTH, DEPTH) then
            object_bed_0583(7, objectref)
        end
    elseif eventid == 7 then
        execute_usecode_array(-356, {17505, 17516, 17456, 7769})
        execute_usecode_array(objectref, {583, 8021, 2, 7719})
    elseif eventid == 2 then
        set_object_shape(objectref, 1011)
        set_object_frame(objectref, 17)
    end
end
