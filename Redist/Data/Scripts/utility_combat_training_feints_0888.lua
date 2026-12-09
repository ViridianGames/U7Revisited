--- Combat training with De Snel: sleight of hand and strike feints.
-- Usecode 0x878. cost is the price; stat is passed through to the training check.
function utility_combat_training_feints_0888(cost, stat)
    -- -356 for the Avatar, -N for NPC N, 0 for "Nobody".
    local npc = utility_select_party_member_for_training_1056()
    if npc == 0 then
        return
    end

    local result = utility_check_training_okay_1058(2, npc, cost, stat)
    if result == 0 then
        add_dialogue("\"Thou dost not have enough practical experience to study fighting with me at this time!\" he scoffs.")
        return
    elseif result == 1 then
        local gold = count_objects(-357, 644, -359, -359)
        add_dialogue("You gather your gold and count it, finding that you have " .. gold .. " gold altogether.")
        if gold < cost then
            add_dialogue("\"Hmmm... it appears thou art without the necessary amount of gold. When thy coffers are more full, I might be able to help thee.\" He smirks.")
            return
        end
    elseif result == 2 then
        add_dialogue("\"Thou art already close in skill to me! Thou hast peaked in thine own potential. There is nothing further I can do for thee.\"")
        return
    end

    remove_party_items(cost, 644, -359, -359, true)
    add_dialogue("You pay " .. cost .. " gold, and the training session begins.")
    local name = utility_get_character_name_1039(npc)
    if name == get_player_name() then
        name = "you"
    end
    add_dialogue("The session, which consists of various techniques involving sleight of hand and strike feints, takes a fairly short amount of time.~ De Snel straightens suddenly and sheathes his blade. \"That is all for now. If thou dost wish more training, thou couldst most assuredly benefit from mine experience.\" He looks " .. name .. " up and down insolently. \"Thou seemest to be an apt pupil. Thou mayest return at a later time and advance thy training.\"")
    if utility_get_training_level_1040(4, npc) < 30 then
        utility_train_combat_skill_1047(2, npc)
    end
end
