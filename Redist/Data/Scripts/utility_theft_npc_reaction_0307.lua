--- Best guess: Handles NPC reactions to theft: after the warning, one in eight times an honest companion leaves the party.
-- Usecode 0x633.
function utility_theft_npc_reaction_0307(eventid, objectref)
    if eventid ~= 1 then
        return
    end
    utility_theft_warning_dialogue_0314(eventid, objectref)
    if random(1, 8) ~= 1 then
        return
    end

    -- Only one companion leaves per theft: Dupre, then Shamino, then Iolo.
    -- Flags match the companions' "I do not join thieves" dialogue:
    -- Iolo 746, Dupre 747. (748 is used by Shamino for Amber, not theft.)
    local dupre = get_npc_name(4)
    if get_item_flag(dupre, 6) and utility_npc_eligibility_check_1079(dupre) then
        item_say("@I am leaving!@", dupre)
        remove_from_party(4)
        utility_remove_npc_from_party_1087(12, 4)
        set_flag(747, true)
        set_flag(365, false)
        return
    end
    local shamino = get_npc_name(3)
    if get_item_flag(shamino, 6) and utility_npc_eligibility_check_1079(shamino) then
        item_say("@I am leaving!@", shamino)
        remove_from_party(3)
        utility_remove_npc_from_party_1087(12, 3)
        return
    end
    local iolo = get_npc_name(1)
    if get_item_flag(iolo, 6) and utility_npc_eligibility_check_1079(iolo) then
        item_say("@I am leaving!@", iolo)
        remove_from_party(1)
        utility_remove_npc_from_party_1087(12, 1)
        set_flag(746, true)
    end
end
