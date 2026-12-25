--- Healer cure-poison service. Clears flag 8 (poison) when the patient is poisoned.
---@param cost integer Gold cost
---@param npc_id integer NPC id (or object ref) to cure
---@param say table|nil Healer's own lines: cured, not_poisoned
function utility_cure_poison_1054(cost, npc_id, say)
    say = say or {}
    local obj = get_npc_object_id(npc_id)
    if not obj or obj == -1 then
        obj = npc_id
    end

    -- get_item_flag returns 0/1; only nil/false are falsy in Lua, so compare to 0.
    if get_item_flag(obj, 8) then
        clear_item_flag(obj, 8)
        clear_item_flag(obj, 7)
        if cost and cost > 0 then
            remove_party_items(true, -359, -359, 644, cost)
        end
        add_dialogue(say.cured or "\"The wounds have been healed.\"")
    else
        add_dialogue(say.not_poisoned or "\"That individual does not need curing!\"")
    end
end
