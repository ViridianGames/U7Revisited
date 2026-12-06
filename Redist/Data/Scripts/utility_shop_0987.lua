--- Best guess: Manages a shop dialogue for purchasing spells from different magical circles, handling spell selection, pricing, and spellbook checks, similar to func_08BB, func_08C3, and func_08C5.
function utility_shop_0987()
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
            var_0003 = {"nothing", "Cure", "Detect Trap", "Light", "Awaken All"}
            var_0004 = {0, 9, 10, 13, 15}
        elseif var_0002 == 2 then
            var_0003 = {"nothing", "Destroy Trap", "Fire Blast", "Great Light", "Telekinesis"}
            var_0004 = {0, 16, 18, 19, 22}
        elseif var_0002 == 3 then
            var_0003 = {"nothing", "Curse", "Heal", "Paralyze", "Poison"}
            var_0004 = {0, 24, 25, 28, 30}
        elseif var_0002 == 4 then
            var_0003 = {"nothing", "Lightning", "Mark", "Recall", "Seance"}
            var_0004 = {0, 33, 34, 36, 38}
        elseif var_0002 == 5 then
            var_0003 = {"nothing", "Charm", "Dance", "Explosion", "Great Heal"}
            var_0004 = {0, 40, 41, 43, 44}
        elseif var_0002 == 6 then
            var_0003 = {"nothing", "Clone", "Magic Storm", "Poison Field", "Sleep Field"}
            var_0004 = {0, 49, 52, 53, 54}
        elseif var_0002 == 7 then
            var_0003 = {"nothing", "Create Gold", "Delayed Blast", "Mass Charm", "Restoration"}
            var_0004 = {0, 56, 58, 61, 63}
        else
            var_0003 = {"nothing", "Armageddon", "Resurrect", "Summon", "Swordstrike"}
            var_0004 = {0, 64, 68, 69, 70}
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