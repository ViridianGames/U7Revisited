--- Usecode 0x3F3: a bed with its head to the north, or a bedroll laid out (frame 17).
---@param eventid integer 1 used; 7 the Avatar has walked up to sleep in it;
--- 8 the Avatar has walked up to roll it up (a bedroll)
---@param objectref integer The bed
function object_bed_1011(eventid, objectref)
    if eventid == 1 then
        item_bed_rest_0768(objectref)
    elseif eventid == 7 then
        utility_clock_0290(1, objectref)
    elseif eventid == 8 then
        utility_retrieve_bedroll_0292(7, objectref)
    end
end
