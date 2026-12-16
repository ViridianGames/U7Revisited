--- Best guess: Can kill an NPC outright: if it fails an intelligence roll, it loses all but one hit point and then 50 more.
-- Usecode 0x689.
function utility_damage_npc_0393(eventid, objectref)
    local intelligence = get_npc_property(objectref, 2)
    local health = get_npc_property(objectref, 3)
    if roll_to_win(intelligence, 16) then
        utility_reduce_health_1078(health - 1, objectref)
        utility_reduce_health_1078(50, objectref)
    end
end
