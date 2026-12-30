--- Usecode 0x624: roll up a laid-out bedroll.
---@param eventid integer 1 go to it; 7 the Avatar is beside it; 2 turn it back into a roll
---@param objectref integer The laid-out bedroll (shape 1011, frame 17)
function utility_retrieve_bedroll_0292(eventid, objectref)
    if eventid == 1 then
        close_gumps()
        halt_scheduled(-356)
        local there, walking = walk_to_bed(objectref, 1011, 8, 3, 5)
        if there then
            utility_retrieve_bedroll_0292(7, objectref)
        elseif not walking then
            utility_retrieve_bedroll_0292(2, objectref)
        end
    elseif eventid == 7 then
        execute_usecode_array(-356, {8033, 1, 17447, 17516, 17456, 7769})
        execute_usecode_array(objectref, {1572, 8021, 2, 7719})
    elseif eventid == 2 then
        set_object_shape(objectref, 583)
        set_object_frame(objectref, 0)
    end
end
