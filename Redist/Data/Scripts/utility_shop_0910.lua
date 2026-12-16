--- Best guess: Manages a clothing shop interaction, allowing the purchase of apparel (e.g., swamp boots, tunic) with price validation.
function utility_shop_0910()
    local var_0000, var_0001, var_0002, var_0003, var_0004, var_0005, var_0006, var_0007, var_0008, var_0009, var_000A, var_000B, var_000C

    save_answers()
    var_0000 = true
    var_0001 = {"nothing", "shoes", "kidney belt", "leather boots", "tunic", "dress", "pants", "swamp boots"}
    var_0002 = {0, 585, 584, 587, 249, 249, 738, 588}
    var_0003 = {-359, -359, -359, -359, 0, 1, 0, -359}
    var_0004 = {0, 20, 20, 40, 30, 30, 30, 50}
    var_0005 = {"", "", "a ", "", "a ", "a ", "", ""}
    var_0006 = {0, 1, 0, 1, 0, 0, 1, 1}
    var_0007 = {"", " for one pair", "", " for one pair", "", "", " for one pair", " for one pair"}
    var_0008 = 1
    add_dialogue("\"What wouldst thou like to buy?\"")
    while var_0000 do
        var_0009 = utility_select_option_index_1036(var_0001)
        if var_0009 == 1 then
            add_dialogue("\"Fine.\"")
            var_0000 = false
        else
            var_000A = utility_shop_1051(var_0007[var_0009], var_0004[var_0009], var_0006[var_0009], var_0001[var_0009], var_0005[var_0009])
            var_000B = 0
            add_dialogue("\"^" .. var_000A .. " Is that acceptable?\"")
            var_000C = ask_yes_no()
            if var_000C then
                var_000B = utility_shop_1016(true, 1, 0, var_0004[var_0009], var_0008, var_0003[var_0009], var_0002[var_0009])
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