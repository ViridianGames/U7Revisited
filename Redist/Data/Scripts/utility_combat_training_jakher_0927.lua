--- Tactics training with Jakher. Usecode 0x89F.
---@param training_cost integer The gold cost for the training session
---@param max_stat_value integer The stat checked by the training check
function utility_combat_training_jakher_0927(training_cost, max_stat_value)
    local var_0002, var_0003, var_0004, var_0005, var_0006, var_0007, var_0009, var_000A

    -- -356 for the Avatar, -N for NPC N, 0 for "Nobody".
    var_0002 = utility_select_party_member_for_training_1056()
    var_0003 = utility_get_character_name_1039(var_0002)
    var_0004 = get_player_name()
    if var_0003 == var_0004 then
        var_0003 = "you"
    end
    if var_0002 == 0 then
        return
    end
    var_0005 = 2
    var_0006 = utility_check_training_okay_1058(var_0005, var_0002, training_cost, max_stat_value)
    -- In the original every way out ends with "I look forward to thy return."
    local trained = false
    if var_0006 == 0 then
        add_dialogue("Jakher looks into your eyes, sizing you up intellectually. \"Thou dost need to learn more on the field of battle. If we spoke now I would be wasting my breath. Thou wouldst not understand a word I said.\"")
    elseif var_0006 == 1 and count_objects(-357, 644, -359, -359) < training_cost then
        var_0007 = count_objects(-357, 644, -359, -359)
        add_dialogue("You gather your gold and count it, finding that you have " .. var_0007 .. " gold altogether.")
        add_dialogue("\"Thou dost not seem to have as much gold as I require to train here. Mayhaps at another time, when thy fortunes are more prosperous...\"")
    elseif var_0006 == 2 then
        add_dialogue("\"Thou art already well-versed in the tactics of the battlefield. I am afraid that I am unable to train thee further in this.\"")
    else
        if var_0006 == 1 then
            var_0007 = count_objects(-357, 644, -359, -359)
            add_dialogue("You gather your gold and count it, finding that you have " .. var_0007 .. " gold altogether.")
        end
        trained = true
    end
    if trained then
        remove_party_items(training_cost, 644, -359, -359, true)
        add_dialogue("You pay " .. training_cost .. " gold, and the training session begins.")
        add_dialogue("Jakher's eyes glow bright as he begins to explain some of the strategies used by great military leaders in awesome battles fought in ages past. He whispers to " .. var_0003 .. " conspiratorially as he draws maps in the dirt. After some time, " .. var_0003 .. " can practically feel some of his shrewdness starting to be absorbed.")
        var_0009 = utility_get_training_level_1040(2, var_0002)
        var_000A = utility_get_training_level_1040(0, var_0002)
        if var_0009 < 30 then
            utility_init_training_2_7_1046(1, var_0002)
        end
        if var_000A < 30 then
            utility_init_training_0_3_1044(1, var_0002)
        end
    end
    add_dialogue("\"I look forward to thy return.\"")
end
