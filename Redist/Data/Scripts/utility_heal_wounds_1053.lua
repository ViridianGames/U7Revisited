--- Healer heal service: restores health to full if hurt, then takes the fee.
---@param cost integer The gold cost for the healing service
---@param npc_id integer The patient (-356 Avatar, -N or N)
---@param say table|nil Healer's own lines: healed, healthy_self, healthy_other (%s = name)
function utility_heal_wounds_1053(cost, npc_id, say)
    say = say or {}
    local max_health = utility_get_training_level_1040(0, npc_id)
    local health = utility_get_training_level_1040(3, npc_id)
    if max_health > health then
        utility_set_training_level_1042(max_health - health, 3, npc_id)
        if cost and cost > 0 then
            remove_party_items(true, -359, -359, 644, cost)
        end
        add_dialogue(say.healed or "\"The wounds have been healed.\"")
    elseif npc_id == -356 or npc_id == 356 then
        add_dialogue(say.healthy_self or "\"Thou seemest quite healthy!\"")
    else
        add_dialogue(string.format(say.healthy_other or "\"%s is already healthy!\"", healer_patient_name(npc_id)))
    end
end
