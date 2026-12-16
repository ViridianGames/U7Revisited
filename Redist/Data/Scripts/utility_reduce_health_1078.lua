--- Best guess: Damages an object or NPC by a number of hit points.
-- Usecode 0x936: reduce_health(item, hp, 0).
---@param hp integer Hit points to take away
---@param item integer The object or NPC to hurt
function utility_reduce_health_1078(hp, item)
    reduce_health(item, hp, 0)
end
