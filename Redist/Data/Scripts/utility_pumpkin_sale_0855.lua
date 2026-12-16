--- Best guess: Processes a pumpkin-selling transaction, checking inventory and rewarding gold.
function utility_pumpkin_sale_0855()
    local var_0000, var_0001, var_0002, var_0003, var_0004, var_0005, var_0006, var_0007, var_0008

    start_conversation()
    save_answers() --- Guess: Saves current answers
    var_0000 = 1
    var_0001 = 1
    add_dialogue("@Excellent! Hast thou brought some pumpkins for me?@")
    var_0002 = utility_ask_yes_no_1034()
    if var_0002 then
        add_dialogue("@Very good! Let me see how many thou dost have...@")
        var_0003 = count_objects(-357, 377, -359, 20)
        var_0004 = count_objects(-357, 377, -359, 21)
        var_0005 = var_0003 + var_0004
        if var_0005 == 0 then
            add_dialogue("@But thou dost not have a single one in thy possession! Thou art as looney as Mack!@")
            abort()
        else
            var_0006 = var_0005 // var_0001 * var_0000
            add_dialogue("@Lovely! " .. var_0005 .. "! That means I owe thee " .. var_0006 .. " gold. Here thou art! I shall take the pumpkins from thee now!@")
            var_0007 = add_party_items(var_0006, 644, -359, -359, true)
            if var_0007 then
                var_0008 = remove_party_items(var_0003, 377, -359, 20, true)
                var_0008 = remove_party_items(var_0004, 377, -359, 21, true)
                add_dialogue("@Come back and work for me at any time!@")
                abort()
            else
                add_dialogue("@If thou wouldst travel in a lighter fashion, thou wouldst have hands to take my gold!@")
            end
        end
    else
        add_dialogue("@No? What hast thou been doing in my field? Thou art as worthless as most of the workers one finds!@")
    end
    restore_answers() --- Guess: Restores saved answers
end