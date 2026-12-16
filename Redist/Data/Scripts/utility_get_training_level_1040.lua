--- Best guess: Retrieves an NPC's training level for a given property.
-- Usecode 0x910: get_npc_prop(npc, property).
---@param property_id integer The property ID to retrieve (0=strength, 1=dexterity, 2=intelligence, 3=health, 4=combat, 5=mana, 6=magic, 7=training, 8=exp, 9=food_level, 10=sex_flag)
---@param npc integer|string NPC reference (-356/356 Avatar, -N or N, the NPC's object id, or a party member name)
---@return integer value The property value
function utility_get_training_level_1040(property_id, npc)
    if type(npc) == "string" then
        npc = get_npc_id_from_name(npc)
    end
    return get_npc_property(npc, property_id)
end
