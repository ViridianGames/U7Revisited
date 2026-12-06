--- Best guess: Manages a shop dialogue for purchasing spells from different magical circles, similar to func_08BB, with different spell selections and pricing.
function utility_shop_0963()
    start_conversation()
    local var_0000, var_0001, var_0002, var_0003, var_0004, var_0005, var_0006, var_0007, var_0008, var_0009

    save_answers()
    var_0000 = true
    var_0001 = {25, 45, 65, 85, 115, 135, 155, 185}
    while var_0000 do
        add_dialogue("\"In which circle dost thou wish to study?\"")
        var_0002 = utility_select_option_index_1036({"none", "First", "Second", "Third", "Fourth", "Fifth", "Sixth", "Seventh", "Eighth"})
        var_0002 = var_0002 - 1
        if var_0002 == 0 then
            break
        elseif var_0002 == 1 then
            var_0003 = {"nothing", "Cure", "Detect Trap", "Great Ignite", "Locate"}
            var_0004 = {0, 9, 10, 12, 14}
        elseif var_0002 == 2 then
            var_0003 = {"nothing", "Destroy Trap", "Enchant", "Protection", "Wizard Eye"}
            var_0004 = {0, 16, 17, 21, 23}
        elseif var_0002 == 3 then
            var_0003 = {"nothing", "Swarm", "Paralyze", "Peer", "Poison"}
            var_0004 = {0, 26, 28, 29, 30}
        elseif var_0002 == 4 then
            var_0003 = {"nothing", "Mark", "Recall", "Seance", "Unlock Magic"}
            var_0004 = {0, 34, 36, 38, 39}
        elseif var_0002 == 5 then
            var_0003 = {"nothing", "Dispel Field", "Explosion", "Invisibility", "Mass Sleep"}
            var_0004 = {0, 42, 43, 45, 47}
        elseif var_0002 == 6 then
            var_0003 = {"nothing", "Fire Ring", "Magic Storm", "Poison Field", "Tremor"}
            var_0004 = {0, 50, 52, 53, 55}
        elseif var_0002 == 7 then
            var_0003 = {"nothing", "Death Bolt", "Delayed Blast", "Energy Field", "Energy Mist"}
            var_0004 = {0, 57, 58, 59, 60}
        else
            var_0003 = {"nothing", "Death Vortex", "Mass Death", "Summon", "Swordstrike"}
            var_0004 = {0, 65, 66, 69, 70}
        end
        add_dialogue("\"What spell wouldst thou like to buy?\"")
        var_0005 = utility_select_option_index_1036(var_0003)
        if var_0005 == 1 then
            add_dialogue("\"Fine.\"")
            break
        end
        var_0006 = var_0004[var_0005]
        var_0007 = var_0001[var_0002]
        var_0008 = var_0003[var_0005]
        add_dialogue("\"The " .. var_0008 .. " spell will cost " .. var_0007 .. " gold.\"")
        var_0009 = spell_declined_1059(var_0007, var_0006)
        if var_0009 == 1 then
            add_dialogue("\"Done!\"")
        elseif var_0009 == 2 then
            add_dialogue("\"Thou dost not have a spellbook.\"")
            var_0000 = false
        elseif var_0009 == 3 then
            add_dialogue("\"Thou dost not have enough gold for that!\"")
        elseif var_0009 == 4 then
            add_dialogue("\"Thou dost already have that spell!\"")
        end
        add_dialogue("\"Wouldst thou like another spell?\"")
        var_0000 = ask_yes_no()
    end
    restore_answers()
    return
end