--- Usecode 0x2B8: a bed with its head to the west.
---@param eventid integer 1 used; 7 the Avatar has walked up to sleep in it
---@param objectref integer The bed
function object_bed_0696(eventid, objectref)
    if eventid == 1 then
        item_bed_rest_0768(objectref)
    elseif eventid == 7 then
        utility_clock_0290(1, objectref)
    end
end
