--- Best guess: Manages Gordon's dialogue, handling his fish and chips business, Fellowship membership, and aspirations to visit Buccaneer's Den, with flag-based transactions and random vendor calls.
function npc_gordon_0058(eventid, objectref)
    local var_0000, var_0001, var_0002, var_0003, var_0004, var_0005, var_0006, var_0007, var_0008, var_0009, var_000A

    if eventid ~= 1 then
        if eventid == 0 then
            var_0002 = get_schedule_time() -- part of the day (0-7)
            var_0003 = get_schedule_type(get_npc_name(58))
            var_0009 = random2(4, 1)
            if var_0003 == 7 then
                if var_0009 == 1 then
                    var_000A = "@Fish 'n' chips!@"
                elseif var_0009 == 2 then
                    var_000A = "@Hot fish 'n' chips!@"
                elseif var_0009 == 3 then
                    var_000A = "@Fish 'n' chippies!@"
                elseif var_0009 == 4 then
                    var_000A = "@Fish 'n' chips here!@"
                end
                bark(58, var_000A)
            else
                utility_npc_random_bark_1070(58)
            end
        end
        add_dialogue("\"Have a pleasant day, " .. get_lord_or_lady() .. ".\"")
        return
    end

    start_conversation()
    switch_talk_to(58)
    var_0000 = get_lord_or_lady()
    var_0001 = is_player_wearing_fellowship_medallion()
    var_0002 = get_schedule_time() -- part of the day (0-7)
    var_0003 = get_schedule_type(get_npc_name(58))
    if var_0002 == 7 then
        var_0004 = utility_distance_under_20_1020(26, 58)
        if var_0004 then
            add_dialogue("Gordon is too involved in listening to the Fellowship meeting to hear you.")
            return
        elseif get_flag(218) then
            add_dialogue("\"Where oh where is Batlin? He is late for the meeting!\"")
        else
            add_dialogue("\"Oh, my! I must leave immediately! I am late for the Fellowship meeting!\"")
            return
        end
    end
    add_answer({"bye", "job", "name"})
    if not get_flag(187) then
        add_dialogue("You see a friendly face looking back at you.")
        set_flag(187, true)
    else
        add_dialogue("\"How art thou this fine day, " .. var_0000 .. "?\" asks Gordon.")
    end
    while true do
        coroutine.yield()
        local answer = get_answer()
        if answer == "name" then
            add_dialogue("\"My name is Gordon.\"")
            remove_answer("name")
        elseif answer == "job" then
            add_dialogue("\"I sell fish and chips from my wagon.\"")
            add_answer({"wagon", "fish and chips"})
        elseif answer == "fish and chips" then
            if var_0003 ~= 7 then
                add_dialogue("\"Come back later when I am open for business.\"")
                return
            else
                add_dialogue("\"I have the best fish and chips thou shalt taste in all of Britannia. My price is only 8 gold coins per serving. Wouldst thou like to have some?\"")
                var_0005 = ask_yes_no()
                if var_0005 then
                    var_0006 = remove_party_items(8, 644, -359, -359)
                    if var_0006 then
                        var_0007 = add_party_items(true, 30, 359, 377, 1)
                        if var_0007 then
                            add_dialogue("He hands you a plate.")
                            add_dialogue("\"They are indeed the best fish and chips in all of Britannia.\"")
                        else
                            add_dialogue("\"Thou art carrying too many things to take thy fish and chips from me!\"")
                        end
                    else
                        add_dialogue("\"Thou dost not have enough gold to get any fish and chips. Sorry!\"")
                    end
                else
                    add_dialogue("\"Come back again when thou art hungry and I am sure thou shalt change thy mind.\"")
                end
            end
            remove_answer("fish and chips")
        elseif answer == "wagon" then
            add_dialogue("\"I just painted my wagon recently. It receives more attention. Business is much better now. I am saving my money to travel to Buccaneer's Den.\"")
            remove_answer("wagon")
            add_answer({"Buccaneer's Den", "business"})
        elseif answer == "business" then
            add_dialogue("\"Ever since I became a member of The Fellowship, business has been increasing steadily. I have refined and improved the recipe for my fish batter and it has since become a favorite meal of nearly everyone in Britain. I have even served my fish and chips to Lord British himself.\"")
            add_answer({"Lord British", "Fellowship"})
            remove_answer("business")
        elseif answer == "Lord British" then
            add_dialogue("\"Thou dost know-- the bloke who wears a crown and acts like a king.\"")
            remove_answer("Lord British")
        elseif answer == "Fellowship" then
            if var_0001 then
                add_dialogue("\"I am glad to see that thou art a member. Will I see thee at the next meeting?\"")
                var_0008 = ask_yes_no()
                if var_0008 then
                    add_dialogue("\"Then I shall see thee at nine o'clock sharp!\"")
                else
                    add_dialogue("\"Thou shouldst apply thyself more stringently to the ways of The Fellowship! Our meeting is at nine o'clock. I can see thou dost certainly need to attend.\"")
                end
            else
                utility_ship_1049()
            end
            remove_answer("Fellowship")
        elseif answer == "philosophy" then
            utility_ship_1050()
            remove_answer("philosophy")
        elseif answer == "Buccaneer's Den" then
            add_dialogue("\"I wish to win some money at Buccaneer's Den. It is a pirate resort and they have a fabulous House of Games there.\"")
            add_answer({"House of Games", "pirate resort"})
            remove_answer("Buccaneer's Den")
        elseif answer == "pirate resort" then
            add_dialogue("\"As I am certain thou knowest, Buccaneer's Den was once a den of thieves and villains. As such, it held a romantic appeal for those who longed for a taste of such an adventurous existence. I confess, I am one of those people. When thou dost spend thy life selling fish from a wagon, thou art in need of excitement. The pirates eventually realized just how much they are secretly envied, and so they have turned their island into a place of thrilling amusements.\"")
            remove_answer("pirate resort")
        elseif answer == "House of Games" then
            add_dialogue("\"It is said they have several games of chance there! Gold can be won wagering on the outcome of a race of fine stallions.\"")
            remove_answer("House of Games")
        elseif answer == "Fellowship" then
            add_dialogue("\"I saw thee receive thy medallion. I can certainly say the Fellowship has done wonders for my life and I know it will be the same for thee as well.\" He gives thee a knowing grin.")
            remove_answer("Fellowship")
        elseif answer == "bye" then
            break
        end
    end
    return
end