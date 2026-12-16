--- Best guess: Manages purchase of weapons (e.g., bolts, sword).
function utility_shopweapons_0882()
    local var_0000, var_0001, var_0002, var_0004, var_0008, var_0009, var_000B
    local amount
    var_0000 = true
    var_0001 = {"\"What wouldst thou like?\"", "bolts - 15 G/dozen", "arrows - 10 G/dozen", "bow - 30 G", "sling - 10 G", "club - 15 G", "2-handed sword - 80 G", "2-handed hammer - 60 G", "sword - 50 G", "mace - 15 G", "dagger - 10 G", "nothing"}
    var_0002 = {723, 722, 597, 474, 590, 602, 600, 599, 659, 594, 0}
    var_0004 = {15, 10, 30, 10, 15, 80, 60, 50, 15, 10, 0}
    var_0008 = {12, 12, 1, 1, 1, 1, 1, 1, 1, 1, 0}
    -- For the confirmation line (articles as in the original, func_0872).
    local names = {"bolts", "arrows", "bow", "sling", "club", "2-handed sword", "2-handed hammer", "sword", "mace", "dagger"}
    local articles = {"", "", "a ", "a ", "a ", "a ", "a ", "a ", "a ", "a "}
    while var_0000 do
        var_0009 = get_purchase_option(var_0001)
        if var_0009 == 0 then
            add_dialogue("\"Fine.\"")
            var_0000 = false
        else
            var_0009 = 11 - var_0009
            -- Bolts and arrows can be bought in multiple sets
            if var_0002[var_0009] == 722 or var_0002[var_0009] == 723 then
                amount = ask_number("\"How many sets wouldst thou like?\"", 0, 20, 1)
            else
                amount = 1
            end
            -- Confirm the total before buying.
            local what
            if amount == 0 then
                what = nil
            elseif var_0008[var_0009] > 1 then
                what = (amount == 1 and "A dozen " or amount .. " dozen ") .. names[var_0009]
            else
                what = articles[var_0009] .. names[var_0009]
                what = what:sub(1, 1):upper() .. what:sub(2)
            end
            if what and not ask_yes_no("\"" .. what .. " for " .. (var_0004[var_0009] * amount) .. " gold. Is that acceptable?\"") then
                amount = 0
            end
            -- The price is per set: a dozen arrows or bolts, or one of anything else.
            var_000B = purchase_object(var_0002[var_0009], 0, var_0004[var_0009], amount, var_0008[var_0009])
            if var_000B == 0 then
                add_dialogue("\"Fine.\"")
            elseif var_000B == 1 then
                add_dialogue("\"Very good. At last we are getting somewhere!\"")
            elseif var_000B == 2 then
                add_dialogue("\"Thou hast thine hands full, idiot!\"")
            elseif var_000B == 3 then
                add_dialogue("\"Thou hast a lot of gall attempting to buy something from my shop without enough gold in thy possession!\"")
            end
            var_0000 = ask_yes_no("\"Anything else for thee today?\"")
        end
    end
end