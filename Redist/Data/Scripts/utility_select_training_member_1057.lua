--- Best guess: Displays party member names for training selection, returning the selected NPC ID or 0 if "Nobody" is chosen.
-- Usecode 0x921. arg1 is the trainer, who is left out when the trainer is in the party.
-- Returns -356 for the Avatar, -N for NPC N, or 0.
function utility_select_training_member_1057(arg1)
    add_dialogue("\"One of you wishes to train?\"")
    if not ask_yes_no() then
        add_dialogue("\"Perhaps at a later time.\"")
        return 0
    end
    add_dialogue("\"Which of you wishes to train?\"")
    local exclude = arg1
    if exclude and exclude < 0 then
        exclude = -exclude
    end
    return utility_select_party_member_1038(exclude)
end
