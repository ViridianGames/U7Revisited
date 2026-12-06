--- Best guess: Manages a food shop interaction, allowing the purchase of items (e.g., ham, trout) with quantity and price validation, handling inventory and gold checks.
function utility_shopfood_0861()
    local var_0000, var_0001, var_0002, var_0003, var_0004, var_0005, var_0006, var_0007, var_0008, var_0009, var_000A, var_000B, var_000C, var_000D

    var_0000 = get_lord_or_lady()
    save_answers()
    var_0001 = true
    var_0002 = {"nothing", "mutton rations", "trout", "Silverleaf", "cake", "ham"}
    var_0003 = {0, 377, 377, 377, 377, 377}
    var_0004 = {-359, 15, 12, 31, 5, 11}
    var_0005 = {0, 12, 2, 25, 2, 10}
    var_0006 = ""
    var_0007 = {0, 1, 0, 0, 0, 0}
    var_0008 = {"", " for ten portions", " for one portion", " for one portion", " per piece", " for a slice"}
    var_0009 = {0, 10, 1, 1, 1, 1}
    add_dialogue("\"What wouldst thou like to buy?\"")
    while var_0001 do
        var_000A = utility_select_option_index_1036(var_0002)
        if var_000A == 1 then
            add_dialogue("\"Very well, " .. var_0000 .. ".\"")
            var_0001 = false
        elseif var_000A == 4 and not get_flag(299) then
            add_dialogue("\"Phearcy has said that we can no longer sell Silverleaf because we have no more and cannot again acquire the meal. I am truly sorry. Perhaps thou wouldst be interested in something else.\"")
        else
            var_000B = utility_shop_1051(var_0008[var_000A], var_0005[var_000A], var_0007[var_000A], var_0002[var_000A], var_0006)
            var_000C = 0
            add_dialogue("\"^" .. var_000B .. " Dost thou accept my price?\"")
            var_000D = ask_yes_no()
            if var_000D then
                var_000B = "How many "
                if var_0004[var_000A] == 15 then
                    var_000B = var_000B .. "sets "
                end
                var_000B = var_000B .. "dost thou want?"
                add_dialogue("\"" .. var_000B .. "\"")
                var_000C = utility_shop_1016(true, 1, 20, var_0005[var_000A], var_0009[var_000A], var_0004[var_000A], var_0003[var_000A])
            end
            if var_000C == 1 then
                add_dialogue("\"Agreed.\"")
            elseif var_000C == 2 then
                add_dialogue("\"Thou cannot carry that much!\"")
            elseif var_000C == 3 then
                add_dialogue("\"Thou hast not the gold for that!\"")
            end
            add_dialogue("\"Wouldst thou like something else?\"")
            var_0001 = ask_yes_no()
        end
    end
    restore_answers()
end