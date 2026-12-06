--- Best guess: Manages purchase of adventuring gear (e.g., bedroll, torch).
function utility_gear_purchase_0884()
    local var_0000, var_0001, var_0002, var_0003, var_0004, var_0005, var_0006, var_0007, var_0008, var_0009, var_000A, var_000B, var_000C, var_000D, var_000E

    start_conversation()
    save_answers() --- Guess: Saves dialogue answers
    var_0000 = true
    var_0001 = {"nothing", "torch", "backpack", "lockpicks", "bucket", "swamp boots", "bedroll"}
    var_0002 = {0, 595, 801, 627, 810, 588, 583}
    var_0003 = -359
    var_0004 = {0, 4, 12, 8, 2, 40, 15}
    var_0005 = {"a ", "a ", "a ", "some ", "a ", "a pair of ", "a "}
    var_0006 = {0, 0, 0, 1, 0, 1, 0}
    var_0007 = ""
    var_0008 = 1
    while var_0000 do
        add_dialogue("@What wouldst thou like to buy?@")
        var_0009 = utility_select_option_index_1036(var_0001) --- Guess: Shows purchase options
        if var_0009 == 1 then
            add_dialogue("@Fine.@")
            var_0000 = false
        else
            var_000A = utility_shop_1051(var_0007, var_0004[var_0009], var_0006[var_0009], var_0001[var_0009], var_0005[var_0009]) --- Guess: Formats price message
            var_000B = 0
            add_dialogue("@^" .. var_000A .. " Is that acceptable?@")
            if var_0002[var_0009] == 627 or var_0002[var_0009] == 595 then
                var_000C = utility_ask_yes_no_1034() --- Guess: Gets dialogue choice
                if var_000C then
                    add_dialogue("@How many wouldst thou like?@")
                    var_000B = utility_shop_1016(true, 1, 5, var_0004[var_0009], var_0008, var_0003, var_0002[var_0009]) --- Guess: Purchases item
                end
            else
                var_000D = utility_ask_yes_no_1034() --- Guess: Gets dialogue choice
                if var_000D then
                    var_000B = utility_shop_1016(false, 1, 0, var_0004[var_0009], var_0008, var_0003, var_0002[var_0009]) --- Guess: Purchases item
                end
            end
            if var_000B == 1 then
                add_dialogue("@Very good. At last we are getting somewhere!@")
            elseif var_000B == 2 then
                add_dialogue("@Thou hast thine hands full, idiot!@")
            elseif var_000B == 3 then
                add_dialogue("@Thou hast a lot of gall attempting to buy something from my shop without enough gold in thy possession!@")
            end
            add_dialogue("@Anything else for thee today?@")
            var_0000 = utility_ask_yes_no_1034() --- Guess: Gets dialogue choice
        end
    end
    restore_answers() --- Guess: Restores dialogue answers
end