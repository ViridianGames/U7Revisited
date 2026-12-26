--- Usecode function 0x8D5: Feridwyn or Brita tells the Avatar how they came to
--- be in the shelter in Paws. Part of utility_ship_0272's conversation.
--- Flag 58: the party fell near the shelter. Flag 38: this has happened before.
--- The others follow Elizabeth and Abraham around Britannia.
function npc_healer_rescue_shelter_0981()
    local var_0000

    if get_flag(58) then
        var_0000 = "It is most fortunate that thou fell so near our shelter. Thou must have a protector watching over thee."
    else
        var_0000 = "It was Elizabeth and Abraham who found thee and delivered thee to us."
    end
    add_dialogue("\"Thank goodness thou art with us again! We were all very worried over thy condition.")
    add_dialogue("\"Thou hast been unconscious for so long that we thought thou hadst lost thy life!")
    add_dialogue("\"" .. var_0000 .. "\"")
    if not get_flag(58) then
        if not get_flag(135) then
            add_dialogue("\"They brought thee here along their way to Britain.\"")
        end
        if get_flag(135) and not get_flag(261) then
            add_dialogue("\"They brought thee here along their way to Minoc.\"")
        end
        if get_flag(261) and not get_flag(535) then
            add_dialogue("\"They brought thee to us as they were on their way here to Paws, but they have since left for Jhelom.\"")
            set_flag(535, true)
        end
        if get_flag(535) and not get_flag(363) then
            add_dialogue("\"They brought thee here along their way to Jhelom.\"")
        end
        if get_flag(363) and not get_flag(136) then
            add_dialogue("\"They brought thee here along their way to Britain.\"")
        end
        if get_flag(136) and not get_flag(644) then
            add_dialogue("\"They brought thee here along their way to Vesper.\"")
        end
        if get_flag(644) and not get_flag(495) then
            add_dialogue("\"They brought thee here along their way to Moonglow.\"")
        end
        if get_flag(495) and not get_flag(579) then
            add_dialogue("\"They brought thee here along their way to Terfin.\"")
        end
        if get_flag(579) and not get_flag(612) then
            add_dialogue("\"They brought thee here along their way to the Fellowship meditation retreat near Serpent's Hold.\"")
        end
        if get_flag(612) and not get_flag(680) then
            add_dialogue("\"They brought thee here along their way to Buccaneer's Den.\"")
        end
        if get_flag(680) then
            add_dialogue("\"They brought thee here and then returned to Buccaneer's Den.\"")
        end
    end
    if get_flag(38) then
        add_dialogue("\"It is truly mysterious how this continues to happen to thee!\"")
    end
end
