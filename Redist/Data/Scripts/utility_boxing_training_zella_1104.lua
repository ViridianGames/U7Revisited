--- Boxing training with Zella. Usecode 0x950.
---@param training_cost integer The gold cost for the training session
---@param max_stat_value integer The stat checked by the training check
function utility_boxing_training_zella_1104(training_cost, max_stat_value)
    local var_0002, var_0003, var_0004, var_0005, var_0006, var_0007, var_0008, var_0009, var_000A, var_000B, var_000C, var_000D, var_000E, var_000F, var_0011, var_0012

    start_conversation()
    -- -356 for the Avatar, -N for NPC N, 0 for "Nobody".
    var_0002 = utility_select_party_member_for_training_1056()
    var_0003 = utility_get_character_name_1039(var_0002)
    -- The original takes a companion's he/she from the Avatar's gender.
    var_0004 = is_player_female()
    if var_0002 == -356 then
        var_0003 = "you"
        var_0005 = "You"
        var_0006 = "mimic"
        var_0007 = "develop"
        var_0008 = "you"
        var_0009 = "you"
        var_000A = "feel"
        var_000B = "have"
        var_000C = "learn"
    else
        if var_0004 then
            var_0005 = "She"
            var_0009 = "she"
        else
            var_0005 = "He"
            var_0009 = "he"
        end
        var_0006 = "mimics"
        var_0007 = "develops"
        var_0008 = "them"
        var_000A = "feels"
        var_000B = "has"
        var_000C = "learns"
    end
    if var_0002 == 0 then
        return
    end
    var_000D = 2
    var_000E = utility_check_training_okay_1058(var_000D, var_0002, training_cost, max_stat_value)
    if var_000E == 0 then
        add_dialogue("\"It appears that thou dost not have enough practical experience to train at this time. If thou couldst return later after thou hast gained more experience, I can help thee.\"")
        return
    elseif var_000E == 1 then
        var_000F = count_objects(-357, 644, -359, -359)
        add_dialogue("You gather your gold and count it, finding that you have " .. var_000F .. " gold altogether.")
        if var_000F < training_cost then
            add_dialogue("\"It appears that thou dost not seem to have enough gold to train here. If thou couldst return later after thy pockets are filled...\"")
            return
        end
    elseif var_000E == 2 then
        add_dialogue("\"It appears that thou art already as proficient as I! I am afraid that thou cannot be trained further here.\"")
        return
    end
    add_dialogue("You pay " .. training_cost .. " gold.")
    remove_party_items(training_cost, 644, -359, -359, true)
    add_dialogue("Zella begins the session by showing " .. var_0003 .. " the proper stance when 'boxing'.~~\"'Tis all contingent on balance. Use thy weight to control thy movement. Step lightly. 'Tis almost like a dance.\" Zella shows " .. var_0003 .. " some steps, sparring into the air. " .. var_0005 .. " " .. var_0006 .. " him and slowly " .. var_0007 .. " a feel for the technique. After a while it becomes second nature. The two of " .. var_0008 .. " take jabs at each other, and " .. var_0003 .. " " .. var_000C .. " proper defensive maneuvers. When the session is over, " .. var_0009 .. " " .. var_000A .. " " .. var_0009 .. " " .. var_000B .. " a better grip on the concept of 'boxing'.")
    var_0011 = utility_get_training_level_1040(1, var_0002)
    var_0012 = utility_get_training_level_1040(4, var_0002)
    if var_0011 < 30 then
        utility_train_dexterity_1045(1, var_0002)
    end
    if var_0012 < 30 then
        utility_train_combat_skill_1047(1, var_0002)
    end
end
