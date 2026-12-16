--- Shop purchase (original 0x8F8). Arguments are in the original's order:
---   temporary  passed on to add_party_items (only matters for items left on the ground)
---   min_count  smallest quantity on the "how many" slider
---   max_count  largest quantity; 0 means buy exactly one, no slider
---   price      gold per item (per dozen for arrows and bolts)
---   per_unit   items per purchase (12 for a dozen arrows)
---   frame      frame of the item, -359 for any
---   shape      the item's shape
--- Gives the items to whoever in the party can carry them, takes the gold, and
--- has each companion who took some say so.
--- Returns 0 bought nothing, 1 bought, 2 cannot carry it, 3 not enough gold.
function utility_shop_1016(temporary, min_count, max_count, price, per_unit, frame, shape)
    local gold = get_party_gold()

    local count
    if max_count == 0 then
        count = 1
    else
        count = input_numeric_value(min_count, max_count, 1, 1)
    end

    local units = count
    if per_unit > 1 then
        units = per_unit * count
    end

    if count == 0 then
        return 0
    end
    if gold < price * count then
        return 3
    end

    local takers = add_party_items(units, shape, -359, frame, temporary)
    if not takers then
        return 2
    end
    remove_party_items(price * count, 644, -359, -359, true)

    -- Companions who took some say so; the Avatar does not.
    local helpers = 0
    local spoke = false
    for _, member in ipairs(takers) do
        local npc = get_npc_number(member)
        if npc ~= 0 then
            helpers = helpers + 1
            switch_talk_to(npc, 0)
            spoke = true
            if per_unit == 1 then
                add_dialogue("\"I will carry that.\"")
            elseif helpers == 1 then
                add_dialogue("\"I will carry some.\"")
            else
                add_dialogue("\"I will carry some, as well.\"")
            end
            hide_npc(npc)
        end
    end
    if spoke then
        reset_conv_face()
    end
    return 1
end
