--- Best guess: Manages a human healer's services (heal, cure poison, resurrect), selecting a party member and applying effects based on gold or party status.
---@param resurrect_cost integer The gold cost for resurrection service
---@param cure_poison_cost integer The gold cost for cure poison service
---@param heal_cost integer The gold cost for healing service
function utility_human_healer_services_0926(resurrect_cost, cure_poison_cost, heal_cost)
    local var_0000, var_0001, var_0002, var_0003, var_0004, var_0005, var_0006, var_0007, var_0008, var_0009, var_000A, var_000B, var_000C, var_000D, var_000E, var_000F, var_0010, var_0011, var_0012, var_0013, var_0014, var_0015, var_0016, var_0017

    var_0003 = get_npc_name(-5)
    var_0004 = get_party_members()
    add_dialogue("\"I am able to heal, cure poison, and resurrect. Art thou interested in one of these services?\"")
    save_answers()
    var_0005 = select_option()
    if var_0005 then
        add_dialogue("\"Which of my services dost thou have need of?\"")
        var_0006 = {"resurrect", "cure poison", "heal"}
        var_0007 = var_0006[select_option(var_0006)]
        if var_0007 == "heal" or var_0007 == "cure poison" then
            var_0008 = var_0007 == "heal" and "healed" or "cured of poison"
            var_0009 = var_0007 == "heal" and heal_cost or cure_poison_cost
            add_dialogue("\"Who dost thou wish to be " .. var_0008 .. "?\"")
            var_000A = get_player_name(get_party_list2())
            var_000B = get_party_list2()
            var_000C = {}
            var_000D = {}
            for var_000E = 1, #var_0004 do
                var_0010 = var_0004[var_000E]
                if var_0010 ~= var_0003 then
                    table.insert(var_000C, get_player_name(var_0010))
                    table.insert(var_000D, var_0010)
                end
            end
            var_0011 = {0, 0}
            var_0012 = _SelectIndex(table.insert(var_000C, "Nobody"))
            var_0013 = var_0011[var_0012]
            var_0014 = var_0013 == 0 and 0 or get_npc_number(var_0013)
            if var_0014 == 0 then
                add_dialogue("\"Avatar! Thou dost tell me to prepare to heal and then thou dost tell me 'Nobody'! Is this thine idea of a joke? Healing is a serious business!\"")
                restore_answers()
                return
            end
        elseif var_0007 == "resurrect" then
            var_0015 = get_avatar_ref()
            var_0016 = find_nearest(25, 400, var_0015)
            if var_0016 == 0 then
                var_0016 = find_nearest(25, 414, var_0015)
                if var_0016 == 0 then
                    add_dialogue("\"I do believe I am going blind. I do not see anyone who is in need of resurrection. Art thou fooling me again, or art thou hiding the injured one? I must be able to see the person to help them. If thou art carrying thy friend in thy pack, pray lay them on the ground so that I may perform my duties as thou hast requested.\"")
                    abort()
                end
            end
            add_dialogue("\"Indeed, thy friend is grievously wounded. Make room here, and I will heal them to the best of mine abilities.\"")
            var_0000 = false
            var_0001 = 1
            while var_0001 <= #var_0004 do
                if var_0004[var_0001] == var_0003 then
                    var_0000 = true
                    break
                end
                var_0001 = var_0001 + 1
            end
            var_0009 = var_0000 and 0 or resurrect_cost
        end
        if var_0000 then
            add_dialogue("\"Since I am travelling in thy group, I shall waive my fee.\"")
            if var_0007 == "heal" then
                utility_heal_wounds_1053(var_0009, var_0014)
                set_flag(41, true)
                set_timer(10)
            elseif var_0007 == "cure poison" then
                utility_cure_poison_1054(var_0009, var_0014)
                set_flag(41, true)
                set_timer(10)
            elseif var_0007 == "resurrect" then
                utility_resurrect_1055(var_0009, var_0016)
                set_flag(41, true)
                set_timer(10)
            end
        else
            add_dialogue("\"My price is " .. var_0009 .. " gold. Is this price agreeable?\"")
            var_0005 = select_option()
            if var_0005 then
                var_0017 = count_objects(-359, -359, 644, -357)
                if var_0017 >= var_0009 then
                    if var_0007 == "heal" then
                        utility_heal_wounds_1053(var_0009, var_0014)
                    elseif var_0007 == "cure poison" then
                        utility_cure_poison_1054(var_0009, var_0014)
                    elseif var_0007 == "resurrect" then
                        utility_resurrect_1055(var_0009, var_0016)
                    end
                else
                    add_dialogue("\"Thou dost not have that much gold! Mayhaps thou couldst return with more and purchase the service then.\"")
                end
            else
                add_dialogue("\"Then thou must look elsewhere for that service.\"")
            end
        end
    else
        add_dialogue("\"If thou hast need of my services later, I will be here.\"")
    end
    restore_answers()
end