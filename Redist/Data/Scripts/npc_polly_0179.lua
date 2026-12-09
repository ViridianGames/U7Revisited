--- Best guess: Manages Polly's dialogue in Paws, the bartender at the Salty Dog, offering rooms and discussing local residents and the venom theft.
function npc_polly_0179(eventid, objectref)
    local var_0000, var_0001, var_0002, var_0003, var_0004, var_0005, var_0006, var_0007, var_0008, var_0009, var_000A, var_000B

    start_conversation()
    if eventid == 1 then
        switch_talk_to(NPC_POLLY)
        var_0000 = get_lord_or_lady()
        var_0001 = get_schedule_time() -- part of the day (0-7)
        var_0002 = get_schedule_type(get_npc_name(NPC_POLLY))
        add_answer({"bye", "job", "name"})
        -- usecode: thief if already heard of theft (530); remove if solved (536)
        if get_flag(FLAG_STOLEN_VENOM) then
            add_answer("thief")
        end
        if get_flag(FLAG_VENOM_CASE_SOLVED) then
            remove_answer("thief")
        end
        -- usecode: Merrick after Avatar/Merrick insult path (533)
        if get_flag(FLAG_MERRICK_TAUNTED_AVATAR) then
            add_answer("Merrick")
        end
        -- usecode: Morfin after Morfin insult path (532)
        if get_flag(FLAG_MORFIN_TAUNTED_AVATAR) then
            add_answer("Morfin")
        end
        -- usecode: Thurston after he mentioned Salty Dog feelings (534)
        if get_flag(FLAG_THURSTON_LOVES_POLLY) then
            add_answer("Thurston")
        end
        if not get_flag(FLAG_MET_POLLY) then
            add_dialogue("You see the town bartender. She looks very busy, but she obviously takes pride in her work.")
            set_flag(FLAG_MET_POLLY, true)
        else
            add_dialogue("Polly smiles. \"What can I do for thee, " .. var_0000 .. "?\"")
        end
        while true do
            coroutine.yield()
            local answer = get_answer()
            if answer == "name" then
                add_dialogue("\"I am Polly. It is a pleasure to meet thee.\"")
                remove_answer("name")
            elseif answer == "job" then
                add_dialogue("\"The owner and proprietor of the Salty Dog, the finest eating and drinking establishment in all of Paws, at thy service.\"")
                if var_0002 == 23 then
                    add_answer({"room", "buy", "Paws"})
                else
                    add_dialogue("\"However, the Salty Dog is now closed. Please return during business hours.\"")
                    add_answer("Paws")
                end
            elseif answer == "buy" then
                utility_shopfood_0973()
                remove_answer("buy")
            elseif answer == "room" then
                add_dialogue("\"For but 5 gold thou canst let one of our lovely rooms. Dost thou wish to stay here for the night?\"")
                if ask_yes_no() then
                    var_0003 = get_party_list2()
                    var_0004 = 0
                    if type(var_0003) == "table" then
                        for _ in pairs(var_0003) do
                            var_0004 = var_0004 + 1
                        end
                    else
                        var_0004 = 1
                    end
                    var_0008 = var_0004 * 5
                    var_0009 = count_objects(-357, 644, -359, -359)
                    if var_0009 >= var_0008 then
                        var_000A = add_party_items(true, 359, 255, 641, 1)
                        if var_000A then
                            add_dialogue("\"Here is thy key for this inn. 'Twill only work once.\"")
                            var_000B = remove_party_items(true, 359, 644, 359, var_0008)
                        else
                            add_dialogue("\"Sorry, " .. var_0000 .. ", thou must lose some of thy bundles before I can give thee thy key.\"")
                        end
                    else
                        add_dialogue("\"I am truly sorry, " .. var_0000 .. ", but the rooms cost more gold than thou hast.\"")
                    end
                else
                    add_dialogue("\"Perhaps another evening then.\"")
                end
                remove_answer("room")
            elseif answer == "Paws" then
                add_dialogue("\"Actually, there are no other inns or pubs in Paws. It is a small place, but our food and drink here is quite good, honestly.\"")
                remove_answer("Paws")
            elseif answer == "thief" then
                add_dialogue("\"There is a thief in this town! Silver serpent venom was stolen from Morfin, the merchant who operates the slaughterhouse.\"")
                set_flag(FLAG_STOLEN_VENOM, true)
                remove_answer("thief")
            elseif answer == "Merrick" then
                add_dialogue("\"He used to be a farmer. He is not a bad sort. He has just had a bad run of luck. Now he is a devout Fellowship member.\"")
                remove_answer("Merrick")
            elseif answer == "Morfin" then
                add_dialogue("\"Morfin is a very shrewd and successful merchant, and also a Fellowship member, but I cannot help but feel that he would sell his own mother if he could get the right price for her. 'Tis little wonder why the thief chose to steal from him.\"")
                add_answer("thief")
                remove_answer("Morfin")
            elseif answer == "Thurston" then
                add_dialogue("You relate to Polly what you heard Thurston say about her. She is taken completely by surprise. \"Thurston really said that about me! I have always liked him, but in truth I have always thought I was not good enough for him!\"")
                set_flag(FLAG_POLLY_TOLD_ABOUT_THURSTON, true)
                remove_answer("Thurston")
            elseif answer == "bye" then
                add_dialogue("\"Good day to thee, " .. var_0000 .. ".\"")
                clear_answers()
                break
            end
        end
    elseif eventid == 0 then
        utility_npc_random_bark_1070(NPC_POLLY)
    end
end
