--- Best guess: Handles potion purchase with flag-based pricing adjustments and dialogue.
function utility_potion_purchase_1097()
    local var_0000, var_0001, var_0002, var_0003, var_0004, var_0005, var_0006, var_0007, var_0008, var_0009, var_000A, var_000B, var_000C, var_000D, var_000E

    start_conversation()
    save_answers() --- Guess: Saves dialogue answers
    var_0000 = true
    var_0001 = {"nothing", "blue potion", "purple potion", "red potion", "orange potion"}
    var_0002 = {0, 340, 340, 340, 340}
    var_0003 = {-359, 0, 5, 2, 4}
    var_0004 = {0, 30, 150, 150, 10}
    var_0005 = {0, 120, 600, 600, 45}
    var_0006 = {"", "a ", "a ", "a ", "a "}
    var_0007 = 0
    var_0008 = ""
    var_0009 = 1
    add_dialogue("@To want what item?@")
    while var_0000 do
        var_000A = utility_select_option_index_1036(var_0001) --- Guess: Shows purchase options
        if var_000A == 1 then
            if get_flag(3) then
                add_dialogue("@To understand.@")
            else
                add_dialogue("@To be good. To want to sell nothing to you.@")
            end
            var_0000 = false
        else
            var_000D = 0
            if get_flag(3) then
                var_000B = var_0004[var_000A]
                var_000C = utility_shop_1052(var_0008, var_000B, var_0007, var_0001[var_000A], var_0006[var_000A])
            else
                var_000B = utility_haggle_price_1099(-216, var_0005[var_000A])
                var_000C = utility_shop_1052(var_0008, var_000B, var_0007, var_0001[var_000A], var_0006[var_000A])
            end
            -- A haggle that ends with no price skips the sale.
            if var_000B ~= 0 then
                add_dialogue("@" .. var_000C .. " To accept the price?@")
                var_000E = utility_ask_yes_no_1034()
                if var_000E then
                    var_000D = utility_shop_1016(false, 1, 0, var_000B, var_0009, var_0003[var_000A], var_0002[var_000A])
                end
                if var_000D == 1 then
                    add_dialogue("@To be agreed!@")
                elseif var_000D == 2 then
                    add_dialogue("@To be unable to carry that much, human!@")
                elseif var_000D == 3 then
                    add_dialogue("@To have not enough gold for that!@")
                end
            end
            add_dialogue("@To want something else?@")
            var_0000 = utility_ask_yes_no_1034() --- Guess: Gets dialogue choice
        end
    end
    restore_answers() --- Guess: Restores dialogue answers
end