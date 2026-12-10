--- Best guess: Checks if an NPC is in the player's party and not affected by a specific status, returning true if both conditions are met, false otherwise.
---@param npc_id integer The NPC ID to check
---@return boolean is_nearby True if the NPC is nearby and not invisible (item flag 0), false otherwise
function utility_npc_in_party_no_status_1015(npc_id)
    -- Usecode Func08F7: true when the NPC is nearby (on screen) and not invisible.
    local obj = get_npc_object_id(npc_id)
    if not obj or obj == -1 then
        return false
    end
    if not is_near_object(0, obj, 16) then
        return false
    end
    if get_item_flag(obj, 0) == 1 then
        return false
    end
    return true
end
