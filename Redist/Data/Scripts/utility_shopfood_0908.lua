--- Best guess: Manages a food shop interaction, allowing the purchase of various meats (e.g., dried meat, trout) with quantity and price validation.
function utility_shopfood_0908()
    local var_0000, var_0001, var_0002, var_0003, var_0004, var_0005, var_0006, var_0007, var_0008, var_0009, var_000A, var_000B, var_000C

    save_answers()
    var_0000 = true
    var_0001 = {"nothing", "mutton", "beef", "fowl", "ham", "trout", "flounder", "meat on a spit", "dried meat"}
    var_0002 = 377
    var_0003 = {-359, 8, 9, 10, 11, 12, 13, 14, 15}
    var_0004 = {0, 3, 20, 3, 20, 5, 7, 3, 2}
    var_0005 = ""
    var_0006 = 0
    var_0007 = {"", " for one portion", " for one portion", " for one", " for one slice", " for one", " for one", " for one portion", " for ten portions"}
    var_0008 = {0, 1, 1, 1, 1, 1, 1, 1, 10}
    add_dialogue("\"What wouldst thou like to buy?\"")
    while var_0000 do
        var_0009 = utility_select_option_index_1036(var_0001)
        if var_0009 == 1 then
            add_dialogue("\"Fine.\"")
            var_0000 = false
        else
            var_000A = utility_shop_1051(var_0007[var_0009], var_0004[var_0009], var_0006, var_0001[var_0009], var_0005)
            var_000B = 0
            add_dialogue("\"^" .. var_000A .. " Does that sound like a fair price?\"")
            var_000C = ask_yes_no()
            if var_000C then
                var_000A = "How many "
                if var_0008[var_0009] > 1 then
                    var_000A = var_000A .. "sets "
                end
                var_000A = var_000A .. "wouldst thou like?"
                add_dialogue("\"" .. var_000A .. "\"")
                var_000B = utility_shop_1016(true, 1, 20, var_0004[var_0009], var_0008[var_0009], var_0003[var_0009], var_0002)
            end
            if var_000B == 1 then
                add_dialogue("\"Done!\"")
            elseif var_000B == 2 then
                add_dialogue("\"Thou cannot possibly carry that much!\"")
            elseif var_000B == 3 then
                add_dialogue("\"Thou dost not have enough gold for that!\"")
            end
            add_dialogue("\"Wouldst thou like something else?\"")
            var_0000 = ask_yes_no()
        end
    end
    restore_answers()
end