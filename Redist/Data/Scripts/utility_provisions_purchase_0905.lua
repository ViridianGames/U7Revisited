--- Best guess: Manages purchase of provisions (e.g., wine, cheese) with a unique dialogue style.
function utility_provisions_purchase_0905()
    local var_0000, var_0001, var_0002, var_0003, var_0004, var_0005, var_0006, var_0007, var_0008, var_0009, var_000A, var_000B, var_000C, var_000D

    start_conversation()
    save_answers() --- Guess: Saves dialogue answers
    var_0000 = true
    var_0001 = {"nothing", "jerky", "flounder", "ham", "bread", "cheese", "grapes", "milk", "mead", "ale", "wine"}
    var_0002 = {0, 377, 377, 377, 377, 377, 377, 616, 616, 616, 616}
    var_0003 = {-359, 15, 13, 11, 0, 27, 19, 7, 0, 3, 5}
    var_0004 = {0, 12, 2, 9, 1, 3, 1, 3, 7, 1, 2}
    var_0005 = {"", "", "", "", "", "", "", "", "", "", ""}
    var_0006 = {0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1}
    var_0007 = {"", " for ten pieces", " for one portion", " for a slice", " for a loaf", " per wedge", " for a bunch", " for a bottle", " for a bottle", " for a bottle", " for a bottle"}
    var_0008 = {0, 10, 1, 1, 1, 1, 1, 1, 1, 1, 1}
    while var_0000 do
        add_dialogue("@To desire what item?@")
        var_0009 = utility_select_option_index_1036(var_0001) --- Guess: Shows purchase options
        if var_0009 == 1 then
            add_dialogue("@To understand.@")
            var_0000 = false
        else
            var_000A = utility_shop_1052(var_0007[var_0009], var_0004[var_0009], var_0006[var_0009], var_0001[var_0009], var_0005[var_0009]) --- Guess: Formats price message
            var_000B = 0
            add_dialogue("@^" .. var_000A .. " To agree to the price?@")
            var_000C = utility_ask_yes_no_1034() --- Guess: Gets dialogue choice
            if var_000C then
                if var_0002[var_0009] == 616 then
                    var_000B = utility_shop_1016(true, 1, 0, var_0004[var_0009], var_0008[var_0009], var_0003[var_0009], var_0002[var_0009]) --- Guess: Purchases item
                else
                    add_dialogue("@To request how many?@")
                    var_000B = utility_shop_1016(true, 1, 20, var_0004[var_0009], var_0008[var_0009], var_0003[var_0009], var_0002[var_0009]) --- Guess: Purchases item
                end
            end
            if var_000B == 1 then
                add_dialogue("@To be done!@")
            elseif var_000B == 2 then
                add_dialogue("@To carry too much already!@")
            elseif var_000B == 3 then
                add_dialogue("@To be without enough gold!@")
            end
            add_dialogue("@To request something else?@")
            var_0000 = utility_ask_yes_no_1034() --- Guess: Gets dialogue choice
        end
    end
    restore_answers() --- Guess: Restores dialogue answers
end