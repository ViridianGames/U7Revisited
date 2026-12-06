--- Best guess: Handles a purchase interaction for food/drink items (e.g., ale, wine, ham), with price and quantity prompts.
function utility_food_drink_purchase_0833()
    local var_0000, var_0001, var_0002, var_0003, var_0004, var_0005, var_0006, var_0007, var_0008, var_0009, var_000A, var_000B, var_000C, var_000D, var_000E

    save_answers() --- Guess: Saves dialogue answers
    var_0000 = true
    var_0001 = {"nothing", "mutton rations", "cake", "ham", "wine", "ale"}
    var_0002 = {0, 377, 377, 377, 616, 616}
    var_0003 = {-359, 15, 5, 11, 5, 3}
    var_0004 = {0, 14, 5, 10, 9, 2, 1}
    var_0005 = ""
    var_0006 = {0, 1, 0, 0, 0, 0}
    var_0007 = {"", " for 10 pieces", " per portion", " per slice", " per bottle", " per bottle"}
    var_0008 = {0, 10, 1, 1, 1, 1}
    add_dialogue("\"To make what purchase?\"")
    while var_0000 do
        var_0009 = utility_select_option_index_1036(var_0001) --- Guess: Shows purchase options
        if var_0009 == 1 then
            add_dialogue("\"To be all right.\"")
            var_0000 = false
        else
            var_000A = utility_shop_1052(var_0007[var_0009], var_0004[var_0009], var_0006[var_0009], var_0001[var_0009], var_0005) --- Guess: Formats price message
            var_000B = 0
            add_dialogue("^" .. var_000A .. " To be an acceptable price?") --- Guess: Concatenates price message
            var_000C = utility_ask_yes_no_1034() --- Guess: Gets dialogue choice
            if var_000C then
                if var_0002[var_0009] == 616 then
                    var_000B = utility_shop_1016(true, 1, 0, var_0004[var_0009], var_0008[var_0009], var_0003[var_0009], var_0002[var_0009]) --- Guess: Purchases item
                else
                    add_dialogue("\"To want how many?\"")
                    var_000B = utility_shop_1016(true, 1, 20, var_0004[var_0009], var_0008[var_0009], var_0003[var_0009], var_0002[var_0009]) --- Guess: Purchases item
                end
            end
            if var_000B == 1 then
                add_dialogue("\"To be agreed!\"")
            elseif var_000B == 2 then
                add_dialogue("\"To have not the ability to carry that much!\"")
            elseif var_000B == 3 then
                add_dialogue("\"To be without enough gold!\"")
            end
            add_dialogue("\"To want another item?\"")
            var_0000 = utility_ask_yes_no_1034() --- Guess: Gets dialogue choice
        end
    end
    restore_answers() --- Guess: Restores dialogue answers
end