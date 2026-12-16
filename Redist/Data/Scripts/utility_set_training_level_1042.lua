--- Best guess: Changes an NPC's property by an amount.
-- Usecode 0x912: set_npc_prop(npc, property, delta). Like the original, the
-- value is added to the current one; experience goes through add_npc_experience.
---@param delta integer Amount to add (negative to subtract)
---@param property_id integer The property ID (0=strength, 1=dexterity, 2=intelligence, 3=health, 4=combat, 5=mana, 6=magic, 7=training, 8=exp, 9=food_level, 10=sex_flag)
---@param npc integer|string NPC reference (-356/356 Avatar, -N or N, the NPC's object id, or a party member name)
function utility_set_training_level_1042(delta, property_id, npc)
    if type(npc) == "string" then
        npc = get_npc_id_from_name(npc)
    end
    if property_id == 8 then
        add_npc_experience(npc, delta)
        return
    end
    set_npc_property(npc, property_id, get_npc_property(npc, property_id) + delta)
end
