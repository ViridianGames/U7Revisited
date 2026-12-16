--- Best guess: Manages a combat training session with Sentri, teaching sword techniques, potentially increasing dexterity, with gold and experience checks.
function utility_combat_training_sentri_0997(var_0000, var_0001)
    start_conversation()
    local var_0002, var_0003, var_0004, var_0005, var_0006, var_0007, var_0008, var_0009, var_0010, var_0011, var_0012, var_0013, var_0014

    -- Original 0x8E5 passes Sentri so he is left out when he is in the party.
    var_0002 = utility_select_training_member_1057(-7)
    var_0003 = (var_0002 == -8 or var_0002 == -5 or var_0002 == -9)
    if var_0002 == 0 then
        return
    end
    var_0004 = 1
    var_0005 = utility_check_training_okay_1058(var_0004, var_0002, var_0000, var_0001)
    if var_0005 == 0 then
        add_dialogue("\"I am sorry, but thou dost not have enough practical experience to train at this time. Return another day after thou hast slain a few more creatures.\"")
        return
    elseif var_0005 == 1 then
        var_0006 = get_party_gold()
        if var_0006 < var_0000 then
            add_dialogue("\"I regret that thou dost not seem to have enough gold to train here. Mayhaps at another time, when thy fortunes are more prosperous.\"")
            return
        end
    elseif var_0005 == 2 then
        add_dialogue("\"Thou art already as proficient as I! I am afraid that thou cannot be trained further by me!\"")
        return
    end
    var_0007 = remove_party_items(true, 359, 359, 644, var_0000)
    var_0008 = get_npc_name(var_0002)
    -- The picker returns -356 for the Avatar (original: v02 == -356).
    if var_0002 == -356 then
        var_0008 = "you"
        var_0009 = "are"
        var_0010 = "have"
        var_0011 = "you"
        var_0012 = "your"
        var_0013 = "manage"
    else
        if var_0003 then
            var_0008 = "she"
            var_0011 = "her"
            var_0012 = "her"
        else
            var_0008 = "he"
            var_0011 = "him"
            var_0012 = "his"
        end
        var_0009 = "is"
        var_0010 = "has"
        var_0013 = "manages"
    end
    -- The original marks these sentence starts (^) to be capitalised.
    local function cap(word)
        return (word:gsub("^%l", string.upper))
    end
    add_dialogue("\"On guard!\" Sentri cries as he draws his sword. " .. cap(var_0008) .. " " .. var_0009 .. " forced to respond with the most easily readied weapon " .. var_0008 .. " " .. var_0010 .. ". Without a word, Sentri advances upon " .. var_0011 .. ", swinging his blade in a seemingly wild, yet entirely controlled manner. " .. cap(var_0008) .. " " .. var_0009 .. " forced to block his blows to the best of " .. var_0012 .. " ability. Luckily, Sentri stops just short of striking " .. var_0011 .. ", which he is often able to do. Slowly but surely, over the course of the training session, " .. var_0012 .. " blocking improves and " .. var_0008 .. " " .. var_0013 .. " to get in a few thrusts of " .. var_0012 .. " own. " .. cap(var_0012) .. " agility improves, and the improvement is tangibly perceptible.")
    add_dialogue("\"I enjoyed that!\" Sentri exclaims after it is all over.")
    var_0014 = utility_get_training_level_1040(1, var_0002)
    if var_0014 < 30 then
        utility_train_dexterity_1045(1, var_0002)
    end
    return
end