--- Best guess: Gives experience to every party member (usecode 0x911).
---@param value integer Experience reward; like the original, each member gains half of it.
function utility_set_party_quest_prop8_1041(value)
    for _, npc_id in ipairs(get_party_list2()) do
        add_npc_experience(npc_id, value)
    end
end
