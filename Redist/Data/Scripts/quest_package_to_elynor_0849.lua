--- Best guess: Initiates a quest to deliver a sealed package to Elynor in Minoc, checking inventory and setting quest flags.
function quest_package_to_elynor_0849()
    if not get_flag(214) then
        add_dialogue("\"I need thee to deliver this sealed package unopened to Elynor, the leader of our Fellowship branch in Minoc. Elynor will reward thee upon receiving it, thou dost have my word. May I trust thee to do it?\"")
    else
        add_dialogue("\"Hast thou reconsidered thy task? Wilt thou deliver the package to Elynor in Minoc?\"")
    end

    if ask_yes_no() then
        -- Take the package (shape 798) from Batlin and hand it to the Avatar.
        local package = find_object(-26, 798, -359, -359)
        if package then
            set_last_created(package)
        else
            -- Batlin should be carrying it; make one so the quest can't get stuck.
            -- It must match his: quality 1, with the contents (797, quality 8)
            -- inside, or Elynor won't recognise it.
            package = create_new_object(798)
            set_object_quality(package, 1)
            add_object_to_container(package, 797, 0, 8)
        end

        if give_last_created(-356) then
            add_dialogue("\"Excellent! Here it is. Thou must now be on thy way!\"")
            set_flag(143, true) -- has the package
            utility_set_party_quest_prop8_1041(200)
            abort()
        else
            give_last_created(-26)
            add_dialogue("\"Zounds! Thine hands are too full to take the box. Please divest thyself of some of thy belongings.\"")
            set_flag(215, true) -- agreed, but could not take it
            abort()
        end
    else
        add_dialogue("\"Avatar, I know that thou hast gone on many quests. The quest for the spiritual is often the most fearsome and elusive one of all, as we both know. Do not be afraid of thyself, Avatar, for that is what prevents us from doing that which we must do. We shall speak of this again once thou hast reconsidered. Ask me about the package again tomorrow.\"")
        set_flag(214, true) -- declined for now
        abort()
    end
end
