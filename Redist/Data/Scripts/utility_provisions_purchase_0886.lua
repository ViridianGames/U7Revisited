--- Best guess: Handles purchase of provisions (e.g., milk, mutton rations).
function utility_provisions_purchase_0886()
    local var_0000, var_0001, var_0002, var_0003, var_0004, var_0005, var_0006, var_0007, var_0008, var_0009, var_000A, var_000B, var_000C, var_000D, var_000E

    start_conversation()
    var_0000 = utility_milord_milady_1033()
    save_answers() --- Guess: Saves dialogue answers
    var_0001 = true
    var_0002 = {"nothing", "mutton rations", "bread", "trout", "ham", "cake", "grapes", "cheese", "mead", "wine", "ale", "milk"}
    var_0003 = {0, 377, 377, 377, 377, 377, 377, 377, 616, 616, 616, 616}
    var_0004 = {-359, 15, 0, 12, 11, 5, 19, 26, 0, 5, 3, 7}
    var_0005 = {0, 16, 6, 3, 15, 1, 3, 3, 10, 5, 2, 4}
    var_0006 = {0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0}
    var_0007 = {"", " for 10 pieces", " for one loaf", " for one portion", " for one slice", " for one piece", " for a bunch", " for a hunk", " for a bottle", " for a bottle", " for a bottle", " for a bottle"}
    var_0008 = {0, 10, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1}
    while var_0001 do
        add_dialogue("@What wouldst thou choose to buy, " .. var_0000 .. "?@")
        var_0009 = utility_select_option_index_1036(var_0002) --- Guess: Shows purchase options
        if var_0009 == 1 then
            add_dialogue("@Very well, " .. var_0000 .. ".@")
            var_0001 = false
        else
            var_000A = ""
            var_000B = 0
            var_000C = utility_shop_1051(var_0007[var_0009], var_0005[var_0009], var_0006[var_0009], var_0002[var_0009], var_000A) --- Guess: Formats price message
            add_dialogue("@^" .. var_000C .. ". Dost thou find the price acceptable?@")
            var_000D = utility_ask_yes_no_1034() --- Guess: Gets dialogue choice
            if var_000D then
                if var_0003[var_0009] == 616 then
                    var_000B = utility_shop_1016(true, 1, 0, var_0005[var_0009], var_0008[var_0009], var_0004[var_0009], var_0003[var_0009]) --- Guess: Purchases item
                else
                    add_dialogue("@How many dost thou want to purchase?@")
                    var_000B = utility_shop_1016(true, 1, 20, var_0005[var_0009], var_0008[var_0009], var_0004[var_0009], var_0003[var_0009]) --- Guess: Purchases item
                end
            end
            if var_000B == 1 then
                add_dialogue("@Very good, " .. var_0000 .. ".@")
            elseif var_000B == 2 then
                add_dialogue("@I believe thou cannot carry that much, " .. var_0000 .. ".@")
            elseif var_000B == 3 then
                add_dialogue("@It would appear thou dost not have enough gold for that!@")
            end
            add_dialogue("@Wouldst thou care to buy something else?@")
            var_0001 = utility_ask_yes_no_1034() --- Guess: Gets dialogue choice
        end
    end
    restore_answers() --- Guess: Restores dialogue answers
end