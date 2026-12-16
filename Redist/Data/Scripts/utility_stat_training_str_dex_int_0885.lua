--- Best guess: Provides training in dexterity, intelligence and magic, with detailed dialogue and stat improvements.
-- Usecode 0x875 (Denby). cost is the price; stat is passed through to the training check.
function utility_stat_training_str_dex_int_0885(cost, stat)
    -- -356 for the Avatar, -N for NPC N, 0 for "Nobody".
    local npc = utility_select_party_member_for_training_1056()
    local name = utility_get_character_name_1039(npc)
    if name == get_player_name() then
        name = "you"
    end
    if npc == 0 then
        return
    end

    local result = utility_check_training_okay_1058(3, npc, cost, stat)
    if result == 0 then
        add_dialogue("\"I am sorry, but thou dost not have enough practical experience to train at this time. If thou couldst return at a later date, I would be most happy to train thee.\"")
        return
    elseif result == 1 then
        local gold = count_objects(-357, 644, -359, -359)
        add_dialogue("You gather your gold and count it, finding that you have " .. gold .. " gold altogether.")
        if gold < cost then
            add_dialogue("\"I regret that thou dost not seem to have enough gold to train here. Mayhaps at another time, when thy fortunes are more prosperous...\"")
            return
        end
    elseif result == 2 then
        add_dialogue("\"Thou art already as proficient as I! I am afraid that thou cannot be trained further in this.\"")
        return
    end

    remove_party_items(cost, 644, -359, -359, true)
    add_dialogue("You pay " .. cost .. " gold, and the training session begins.")
    local completes, feels, their, spends, them
    if name == "you" then
        completes, feels, their, spends, them = "complete", "feel", "your", "spend", "you"
    else
        completes, feels, their, spends, them = "completes", "feels", "their", "spends", "them"
    end
    add_dialogue("Denby hands " .. name .. " a chart with runes printed on it. \"Study these runes and memorize them,\" he says. After " .. name .. " " .. completes .. " this task, " .. name .. " " .. feels .. " that there is a bit of knowledge in " .. their .. " mind that was not there earlier.")
    add_dialogue("\"Now we shall exercise. Practice what I teach thee at least twice a day. Then thou shalt become more agile and limber.\"")
    -- The original capitalises this sentence start (^).
    add_dialogue("^" .. name .. " " .. spends .. " a while mimicking the movements which Denby shows " .. them .. ". Finally, Denby teaches " .. them .. " a few magic words to intone for meditational purposes. When the training session is complete, " .. name .. " " .. feels .. " much more energized and ready for anything that might come " .. their .. " way...")
    local dex = utility_get_training_level_1040(1, npc)
    local intel = utility_get_training_level_1040(2, npc)
    local magic = utility_get_training_level_1040(6, npc)
    if dex < 30 then
        utility_train_dexterity_1045(1, npc)
    end
    if intel < 30 then
        utility_init_training_2_7_1046(1, npc)
    end
    if magic < 30 then
        utility_train_intelligence_1048(1, npc)
    end
end
