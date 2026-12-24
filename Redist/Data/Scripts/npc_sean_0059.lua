--- Best guess: Manages Sean's dialogue, handling his jewelry business, Fellowship involvement, and gem transactions, with flag-based progression and complex gem validation loops.
function npc_sean_0059(eventid, objectref)
    local var_0000, var_0001, var_0002, var_0003, var_0004, var_0005, var_0006, var_0007, var_0008, var_0009, var_000A, var_000B, var_000C, var_000D, var_000E, var_000F, var_0010, var_0011, var_0012

    if eventid ~= 1 then
        if eventid == 0 then
            var_0001 = get_schedule_time() -- part of the day (0-7)
            var_0002 = get_schedule_type(get_npc_name(59))
            var_0011 = random2(4, 1)
            if var_0002 == 7 then
                if var_0011 == 1 then
                    var_0012 = "@Fine jewelry!@"
                elseif var_0011 == 2 then
                    var_0012 = "@Need gold trinkets?@"
                elseif var_0011 == 3 then
                    var_0012 = "@Fine gems!@"
                elseif var_0011 == 4 then
                    var_0012 = "@Fine crafted jewelry!@"
                end
                bark(59, var_0012)
            else
                utility_npc_random_bark_1070(59)
            end
        end
        add_dialogue("\"I am sure thou must be on thy way.\" Sean smiles.")
        return
    end

    start_conversation()
    switch_talk_to(59)
    var_0000 = get_lord_or_lady()
    var_0001 = get_schedule_time() -- part of the day (0-7)
    var_0002 = get_schedule_type(get_npc_name(59))
    var_0003 = is_player_wearing_fellowship_medallion()
    if var_0001 == 7 then
        var_0004 = utility_distance_under_20_1020(26, 59)
        if var_0004 then
            add_dialogue("Sean is deep in concentration, listening to the Fellowship meeting.")
            return
        elseif get_flag(218) then
            add_dialogue("\"I cannot imagine where Batlin is. He never misses Fellowship meeting!\"")
        else
            add_dialogue("\"I must not stop to speak now! I am late for the Fellowship meeting!\"")
            return
        end
    end
    add_answer({"bye", "job", "name"})
    if not get_flag(188) then
        add_dialogue("You see a man whose boyish face is set with scrutinizing eyes that look as if they have seen much.")
        set_flag(188, true)
    else
        add_dialogue("\"And what may I do for thee, " .. var_0000 .. "?\" asks Sean.")
    end
    while true do
        coroutine.yield()
        local answer = get_answer()
        if answer == "name" then
            add_dialogue("\"My name is Sean.\"")
            remove_answer("name")
        elseif answer == "job" then
            add_dialogue("\"When not tending to Fellowship affairs, I am a jeweller here in Britain. If thou dost wish to buy something, say so!\"")
            add_answer({"buy", "Britain", "jeweller", "Fellowship"})
        elseif answer == "jeweller" then
            add_dialogue("\"It is very delicate work. It requires a special touch that only a few have. Thou must know precisely how to handle precious materials. Only the finest of craftsmen become jewellers and they receive the highest compensation.\"")
            remove_answer("jeweller")
            add_answer({"finest craftsmen", "precious materials"})
        elseif answer == "precious materials" then
            add_dialogue("\"I constantly require new materials with which to create my very special jewelry. I am always in the market to buy gems. If thou dost ever come across any, I am the man to come to if thou shouldst want to sell them and make money.\"")
            remove_answer("precious materials")
            add_answer("gems")
        elseif answer == "finest craftsmen" then
            add_dialogue("\"As I have told thee, only the finest of craftsmen become jewellers, and I am the finest of jewellers. Does that not tell thee something?\" Sean sniffs. \"My business makes more money than the mint!\" He laughs forcibly.")
            remove_answer("finest craftsmen")
        elseif answer == "gems" then
            if var_0002 ~= 7 then
                add_dialogue("\"The jeweller's shop is currently closed for business. Come back later!\"")
            else
                add_dialogue("\"Dost thou have a gem for sale?\"")
                var_0005 = ask_yes_no()
                if var_0005 then
                    add_dialogue("\"I will pay thee 30 gold coins per gem. Is that price agreeable?\"")
                    var_0006 = ask_yes_no()
                    if var_0006 then
                        -- Usecode 043B: if the party carries either worthless
                        -- gem (frame 12 the blue bauble, 13 the dark one), Sean
                        -- refuses and the conversation ends. count_objects
                        -- returns a number, and 0 is true in Lua, so it has to
                        -- be compared; arguments in the original's order
                        -- (party, gem shape, any quality, frame).
                        for _, frame in ipairs({12, 13}) do
                            if count_objects(-357, 760, -359, frame) > 0 then
                                if frame == 12 then
                                    add_dialogue("\"Dost thou think me a fool?! This little blue bauble is worthless!\"")
                                else
                                    add_dialogue("Sean's face tightens. \"This gem is small and dark as the heart of an unholy Liche. Away with it!\"")
                                end
                                return
                            end
                        end
                        var_000B = count_objects(-357, 760, -359, -359)
                        var_000C = var_000B * 30
                        if var_000B == 0 then
                            add_dialogue("\"Thou dost have no gems! Thou art a liar! I will do no business with thee!\"")
                            return
                        end
                        var_000D = remove_party_items(var_000B, 760, -359, -359, true)
                        if var_000B == 1 then
                            add_dialogue("\"I see that thou has one gem.\"")
                        else
                            add_dialogue("\"I see that thou hast " .. var_000B .. " gems.\"")
                        end
                        var_000E = add_party_items(var_000C, 644, -359, -359, true)
                        if var_000E then
                            add_dialogue("\"Here is thy payment.\"")
                        else
                            add_dialogue("\"Thou art carrying too much to take thy payment!\"")
                            var_000F = add_party_items(var_000B, 760, -359, -359, true)
                        end
                    else
                        add_dialogue("\"It seems we have little left to discuss then.\"")
                    end
                else
                    add_dialogue("\"If thou dost have no gems for sale then do not even waste my time by mentioning it!\"")
                end
            end
            remove_answer("gems")
        elseif answer == "Fellowship" then
            if var_0003 then
                add_dialogue("\"I see thou art a member!\" Sean suddenly looks at you with a bit more respect. \"I am sure The Fellowship will do thee a world of good in the future.\" He smiles condescendingly.")
            else
                add_dialogue("\"Even thou mayest join The Fellowship and I can tell thee more about it.\"")
                utility_ship_1049()
                add_dialogue("\"I can tell thee about The Fellowship's philosophy if thou dost wish.\"")
            end
            remove_answer("Fellowship")
            add_answer("philosophy")
        elseif answer == "philosophy" then
            add_dialogue("\"Thou art really interested in hearing more?\"")
            var_0010 = ask_yes_no()
            if var_0010 then
                utility_ship_1050()
            else
                add_dialogue("\"I thought I was wasting my breath on thee.\"")
            end
            remove_answer("philosophy")
        elseif answer == "Britain" then
            add_dialogue("\"I moved mine entire business here to Britain to be near the main branch of The Fellowship. Thou hast no idea how much my business improved after I joined The Fellowship.\"")
            remove_answer("Britain")
            add_answer("Fellowship")
        elseif answer == "buy" then
            if var_0002 == 7 then
                add_dialogue("\"Wouldst thou like to buy something?\"")
                if ask_yes_no() then
                    utility_shop_0995()
                else
                    add_dialogue("\"Then please browse if thou dost like.\"")
                end
            else
                add_dialogue("\"Please come to the shop during normal business hours.\"")
            end
            remove_answer("buy")
        elseif answer == "bye" then
            break
        end
    end
    return
end