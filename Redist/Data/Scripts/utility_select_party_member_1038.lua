--- Best guess: Prompts the user to select a party member or “Nobody”, returning the selected member's ID or 0.
-- Usecode 0x90E. Returns -356 for the Avatar, -N for NPC N, or 0 for "Nobody".
function utility_select_party_member_1038(exclude)
    local names = get_party_members()
    local ids = get_party_list2()
    local shown_names = {}
    local shown_ids = {}
    for i, npc in ipairs(ids) do
        if npc ~= exclude and names[i] then
            table.insert(shown_names, names[i])
            table.insert(shown_ids, npc)
        end
    end

    -- ask_multiple_choice lists answers in reverse, so pass them back to front.
    local choices = {""}
    table.insert(choices, "Nobody")
    for i = #shown_names, 1, -1 do
        table.insert(choices, shown_names[i])
    end
    local picked = ask_multiple_choice(choices)

    for i, name in ipairs(shown_names) do
        if name == picked then
            if shown_ids[i] == 0 then
                return -356
            end
            return -shown_ids[i]
        end
    end
    return 0
end
