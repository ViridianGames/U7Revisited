--- Best guess: Manages a shop dialogue for purchasing food and drink items, handling item selection, pricing, and inventory checks with quantity prompts.
function utility_shopfood_0973()
    start_conversation()
    local var_0000, var_0001, var_0002, var_0003, var_0004, var_0005, var_0006, var_0007, var_0008, var_0009, var_0010, var_0011, var_0012

    save_answers()
    var_0000 = true
    var_0001 = {"nothing", "jerky", "mead", "grapes", "cheese", "bread", "ale", "wine"}
    var_0002 = {0, 377, 616, 377, 377, 377, 616, 616}
    var_0003 = {359, 15, 0, 19, 27, 0, 3, 5}
    var_0004 = {0, 12, 4, 1, 4, 2, 1, 2}
    var_0005 = ""
    var_0006 = {0, 0, 0, 1, 0, 0, 0}
    var_0007 = {"", " for 10 pieces", " for a bottle", " for one bunch", " per wedge", " for a loaf", " for a bottle", " for a bottle"}
    var_0008 = {0, 10, 1, 1, 1, 1, 1, 1}
    add_dialogue("\"What wouldst thou like to buy?\"")
    while var_0000 do
        var_0009 = utility_select_option_index_1036(var_0001)
        if var_0009 == 1 then
            add_dialogue("\"All right.\"")
            var_0000 = false
        else
            var_0010 = utility_shop_1051(var_0007[var_0009], var_0004[var_0009], var_0006[var_0009], var_0001[var_0009], var_0005)
            var_0011 = 0
            add_dialogue("^" .. var_0010 .. " Canst thou afford my price?")
            var_0012 = ask_yes_no()
            if var_0012 then
                if var_0002[var_0009] == 616 then
                    var_0011 = utility_shop_1016(true, 1, 0, var_0004[var_0009], var_0008[var_0009], var_0003[var_0009], var_0002[var_0009])
                else
                    local prompt = "How many "
                    if var_0008[var_0009] > 1 then
                        prompt = prompt .. "sets "
                    end
                    prompt = prompt .. "wouldst thou like?"
                    add_dialogue("^" .. prompt)
                    var_0011 = utility_shop_1016(true, 1, 20, var_0004[var_0009], var_0008[var_0009], var_0003[var_0009], var_0002[var_0009])
                end
            end
            if var_0011 == 1 then
                add_dialogue("\"Excellent.\"")
            elseif var_0011 == 2 then
                add_dialogue("\"Thou cannot carry that much of a load.\"")
            elseif var_0011 == 3 then
                add_dialogue("\"Thou dost not have the gold for that!\"")
            end
            add_dialogue("\"Is there something else thou mayest wish to buy?\"")
            var_0000 = ask_yes_no()
        end
    end
    restore_answers()
    return
end