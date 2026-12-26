--- Usecode function 0x610: the talk by the Avatar's bed in the shelter in Paws,
--- after the party's defeat (utility_music_0270).
---@param hosts integer[] Feridwyn and Brita, whichever are at the bedside
function utility_ship_0272(hosts)
    -- A companion talks if he is with the Avatar and not still unconscious.
    local function here(npc)
        local id = get_npc_object_id(npc)
        return npc_id_in_party(npc) and not is_dead(id) and not get_item_flag(id, 1)
    end

    local iolo, shamino, dupre = here(1), here(3), here(4)
    if hosts[1] or iolo or shamino or dupre then
        start_conversation()
        if hosts[1] then
            switch_talk_to(hosts[1])
            npc_healer_rescue_shelter_0981()
        end
        if iolo then
            switch_talk_to(1)
            add_dialogue("\"I am gladdened to see thee still alive, my good friend. I was sorely grieved at thine apparent demise.")
            add_dialogue("\"In the midst of our battle I did lose track of thee. It is good to find thee safe.")
            add_dialogue("\"If thou art feeling up to it, let us then continue our quest.\"")
        end
        if shamino then
            switch_talk_to(3)
            add_dialogue("\"Thy recovery is a miracle! 'Twould have been a severe blow for this world to lose its Avatar.")
            add_dialogue("\"When at last thou wert found, thy body was being taken to this place in a wagon driven by two hooded Fellowship members.")
            add_dialogue("\"Thou hast suffered through a terrible ordeal and travelled far. Perhaps thou shouldst rest...\"")
        end
        if dupre then
            switch_talk_to(4)
            add_dialogue("\"The Fellowship members who brought thee to this place did not speak once during the entire journey.")
            add_dialogue("\"But it seems they did the right thing in bringing thee here for thou hast been revived!")
            add_dialogue("\"Let us all have a drink in celebration! We will be ready to leave whenever thou dost wish it.\"")
        end
        end_conversation() -- waits until the player has read it all
    end

    set_flag(38, true) -- it has happened before
    set_flag(58, false)
end
