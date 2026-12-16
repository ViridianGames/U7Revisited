--- Best guess: Manages a shop dialogue for purchasing spells from different magical circles, handling spell selection, pricing, and spellbook checks, similar to func_08BB and func_08C3.
function utility_shop_0965()
    start_conversation()
    local var_0000, var_0001, var_0002, var_0003, var_0004, var_0005, var_0006, var_0007, var_0008, var_0009

    save_answers()
    var_0000 = true
    var_0001 = {35, 55, 85, 95, 125, 145, 165, 195}
    while var_0000 do
        add_dialogue("\"In which circle dost thou wish to study?\"")
        var_0002 = utility_select_option_index_1036({"none", "First", "Second", "Third", "Fourth", "Fifth", "Sixth", "Seventh", "Eighth"})
        var_0002 = var_0002 - 1
        if var_0002 == 0 then
            break
        elseif var_0002 == 1 then
            var_0003 = {"nothing", "Create Food", "Great Douse", "Light", "Locate"}
            var_0004 = {0, 8, 11, 13, 14}
        elseif var_0002 == 2 then
            var_0003 = {"nothing", "Enchant", "Mass Cure", "Protection", "Telekinesis"}
            var_0004 = {0, 17, 20, 21, 22}
        elseif var_0002 == 3 then
            var_0003 = {"nothing", "Heal", "Swarm", "Protect All", "Sleep"}
            var_0004 = {0, 25, 26, 27, 31}
        elseif var_0002 == 4 then
            var_0003 = {"nothing", "Conjure", "Mass Curse", "Reveal", "Unlock Magic"}
            var_0004 = {0, 32, 35, 37, 39}
        elseif var_0002 == 5 then
            var_0003 = {"nothing", "Dispel Field", "Great Heal", "Invisibility", "Fire Field"}
            var_0004 = {0, 42, 44, 45, 46}
        elseif var_0002 == 6 then
            var_0003 = {"nothing", "Cause Fear", "Fire Ring", "Flame Strike", "Sleep Field"}
            var_0004 = {0, 48, 50, 51, 54}
        elseif var_0002 == 7 then
            var_0003 = {"nothing", "Death Bolt", "Energy Field", "Energy Mist", "Mass Might"}
            var_0004 = {0, 57, 59, 60, 62}
        else
            var_0003 = {"nothing", "Death Vortex", "Mass Death", "Invisible All", "Time Stop"}
            var_0004 = {0, 65, 66, 67, 71}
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
        add_dialogue("\"Would you like another spell?\"")
        var_0000 = ask_yes_no()
    end
    restore_answers()
    return
end