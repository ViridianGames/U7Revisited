--- Usecode 0x93B: give an NPC back 2 points an hour of something, up to its maximum.
---@param hours integer
---@param max_property integer The property that is the maximum (0 strength, 6 magic)
---@param property integer The property to raise (3 health, 5 mana)
---@param npc integer The NPC number
function utility_adjust_npc_property_1083(hours, max_property, property, npc)
    local value = get_npc_property(npc, property) + hours * 2
    set_npc_property(npc, property, math.min(value, get_npc_property(npc, max_property)))
end
