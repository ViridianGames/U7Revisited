--- Prompts the player to choose a party member to train.
-- Usecode 0x920: "Which of you wishes to train?", then the party list with
-- "Nobody". Returns -356 for the Avatar, -N for NPC N, or 0 for "Nobody"
-- (the same as utility_select_party_member_1038, which it calls).
function utility_select_party_member_for_training_1056()
    add_dialogue("\"Which of you wishes to train?\"")
    return utility_select_party_member_1038(nil)
end
