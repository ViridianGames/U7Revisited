--- Best guess: Manages a magic shop interaction, allowing the purchase of spells from various circles, with spellbook and gold checks.
function utility_shop_1100()
    local var_0000, var_0001, var_0002, var_0003, var_0004, var_0005, var_0006, var_0007, var_0008, var_0009

    save_answers()
    var_0000 = true
    var_0001 = {30, 50, 70, 90, 120, 140}
    while var_0000 do
        add_dialogue("\"To be interested in which circle?\"")
        var_0002 = _SelectIndex({"none", "First", "Second", "Third", "Fourth", "Fifth", "Sixth"}) - 1
        if var_0002 == 0 then
            if get_flag(3) then
                add_dialogue("\"To understand.\"")
            else
                add_dialogue("\"To wonder why you bother me so!\"")
            end
            break
        elseif var_0002 == 1 then
            var_0003 = {"nothing", "Great Ignite", "Great Douse", "Locate", "Light"}
            var_0004 = {0, 12, 11, 14, 13}
        elseif var_0002 == 2 then
            var_0003 = {"nothing", "Fire Blast", "Enchant", "Destroy Trap", "Great Light"}
            var_0004 = {0, 18, 17, 16, 19}
        elseif var_0002 == 3 then
            var_0003 = {"nothing", "Paralyze", "Poison", "Curse", "Swarm"}
            var_0004 = {0, 28, 30, 24, 26}
        elseif var_0002 == 4 then
            var_0003 = {"nothing", "Lightning", "Mass Curse", "Reveal", "Conjure"}
            var_0004 = {0, 33, 35, 37, 32}
        elseif var_0002 == 5 then
            var_0003 = {"nothing", "Mass Sleep", "Explosion", "Dispel Field", "Fire Field"}
            var_0004 = {0, 47, 43, 42, 46}
        else
            var_0003 = {"nothing", "Fire Ring", "Clone", "Flame Strike", "Tremor"}
            var_0004 = {0, 50, 49, 51, 55}
        end
        add_dialogue("\"To buy which spell?\"")
        var_0005 = _SelectIndex(var_0003)
        if var_0005 == 1 then
            add_dialogue("\"To be fine.\"")
            break
        end
        var_0006 = var_0004[var_0005]
        var_0007 = var_0001[var_0002]
        var_0008 = var_0003[var_0005]
        add_dialogue("\"To cost " .. var_0007 .. " gold for " .. var_0008 .. " spell.\"")
        var_0009 = spell_similar_to_func_0923_handles_s_1060(var_0007, var_0006)
        if var_0009 == 1 then
            add_dialogue("\"To agree!\"")
        elseif var_0009 == 2 then
            add_dialogue("\"To be without a spellbook, human.\"")
            break
        elseif var_0009 == 3 then
            add_dialogue("\"To have not have enough gold for that!\"")
        elseif var_0009 == 4 then
            add_dialogue("\"To see you already have that spell.\"")
        end
        add_dialogue("\"To be interested in another spell?\"")
        var_0000 = select_option()
    end
    restore_answers()
end