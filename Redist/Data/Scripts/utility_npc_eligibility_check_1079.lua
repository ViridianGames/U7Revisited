--- Best guess: Checks multiple NPC properties and flags, returning true if all conditions are met (e.g., for eligibility or state validation).
-- Usecode 0x937: true when the NPC is awake and well enough to speak or act:
-- intelligence at least 10, not asleep (flag 1), paralyzed (7) or dead (4),
-- health above 0, and really an NPC.
function utility_npc_eligibility_check_1079(npc)
    if get_npc_property(npc, 2) >= 10 and
       not get_item_flag(npc, 1) and
       not get_item_flag(npc, 7) and
       not get_item_flag(npc, 4) and
       get_npc_property(npc, 3) > 0 and
       is_npc(npc) then
        return true
    end
    return false
end
