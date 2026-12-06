--- Best guess: Manages armor purchases (e.g., crested helm, plate armor) with dialogue and inventory checks.
function utility_armor_purchase_1107()
    local var_0000, var_0001, var_0002, var_0003, var_0004, var_0005, var_0006, var_0007, var_0008, var_0009, var_000A, var_000B, var_000C, var_000D

    start_conversation()
    save_answers() --- Guess: Saves dialogue answers
    var_0000 = true
    var_0001 = {"nothing", "chain coif", "chain armour", "chain leggings", "gauntlets", "great helm", "plate armour", "plate leggings", "crested helm"}
    var_0002 = {0, 539, 571, 575, 580, 541, 573, 576, 542}
    var_0003 = {0, 80, 100, 50, 20, 150, 300, 120, 60}
    var_0004 = -359
    var_0005 = {"", "a ", "", "", "", "a ", "", "", "a "}
    var_0006 = {0, 0, 0, 1, 1, 0, 0, 1, 0}
    var_0007 = {"", "", "", " for a pair", " for a pair", "", "", " for a pair", ""}
    var_0008 = 1
    add_dialogue("@What wouldst thou like to buy?@")
    while var_0000 do
        var_0009 = utility_select_option_index_1036(var_0001) --- Guess: Shows purchase options
        if var_0009 == 1 then
            add_dialogue("@Fine.@")
            var_0000 = false
        else
            var_000A = utility_shop_1051(var_0007[var_0009], var_0003[var_0009], var_0006[var_0009], var_0001[var_0009], var_0005[var_0009]) --- Guess: Formats price message
            var_000B = 0
            add_dialogue("@^" .. var_000A .. " Is that acceptable?@")
            var_000C = utility_ask_yes_no_1034() --- Guess: Gets dialogue choice
            if var_000C then
                var_000B = utility_shop_1016(false, 1, 0, var_0003[var_0009], var_0008, var_0004, var_0002[var_0009]) --- Guess: Purchases item
            end
            if var_000B == 1 then
                add_dialogue("@Done!@")
            elseif var_000B == 2 then
                add_dialogue("@Thou cannot possibly carry that much!@")
            elseif var_000B == 3 then
                add_dialogue("@Thou dost not have enough gold for that!@")
            end
            add_dialogue("@Wouldst thou like something else?@")
            var_0000 = utility_ask_yes_no_1034() --- Guess: Gets dialogue choice
        end
    end
    restore_answers() --- Guess: Restores dialogue answers
end