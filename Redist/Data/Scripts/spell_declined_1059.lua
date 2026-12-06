--- Spell purchase (original 0x923). Called by the mage shops as (price, spell).
--- Returns 0 declined, 1 bought, 2 no spellbook, 3 not enough gold, 4 already known.
function spell_declined_1059(price, spell)
    local gold = get_party_gold()
    add_dialogue("\"Agreeable?\"")
    if not ask_yes_no() then
        return 0
    end
    if gold < price then
        return 3
    end
    local book = find_object(-357, 761, -359, -359)
    if not book then
        return 2
    end
    if not add_spell(spell, 0, book) then
        return 4
    end
    remove_party_items(price, 644, -359, -359, true)
    return 1
end
