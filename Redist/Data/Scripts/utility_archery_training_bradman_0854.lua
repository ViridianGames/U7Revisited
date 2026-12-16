--- Best guess: Manages archery training with Bradman, checking gold and skill levels, and improving hand-eye coordination.
-- Usecode 0x856. cost is the price; stat is passed through to the training check.
function utility_archery_training_bradman_0854(cost, stat)
    -- -356 for the Avatar, -N for NPC N, 0 for "Nobody".
    local npc = utility_select_party_member_for_training_1056()
    local is_avatar = (npc == -356)
    local name = is_avatar and "you" or utility_get_character_name_1039(npc)
    if npc == 0 then
        return
    end

    -- Iolo and Tseramed are archers themselves; Bradman charges them half.
    if npc == -1 or npc == -10 then
        cost = cost // 2
        add_dialogue("\"I cannot charge a master such as thyself full price.\"")
    end

    local result = utility_check_training_okay_1058(2, npc, cost, stat)
    if result == 0 then
        add_dialogue("After a bit of target practice, he says, \"I am sorry to say this, but thou dost need more practice before I will be able to train thee. Perhaps at a later time thou wilt be in a better position to receive mine instruction.\"")
        return
    elseif result == 1 then
        local gold = count_objects(-357, 644, -359, -359)
        add_dialogue("You gather your gold and count it, finding that you have " .. gold .. " gold altogether.")
        if gold < cost then
            add_dialogue("\"Thou hast not the gold to train.\"")
            return
        end
    elseif result == 2 then
        add_dialogue("After a few target shots, he exclaims, \"Thou art already as proficient as I! I can do nothing to improve thy coordination of hand and eye!\"")
        return
    end

    remove_party_items(cost, 644, -359, -359, true)
    add_dialogue("You pay " .. cost .. " gold, and the training session begins.")
    local subject = is_avatar and "You" or name
    local object = is_avatar and "you" or name
    local verb_s = is_avatar and "" or "s"
    add_dialogue(subject .. " and Bradman spend some time taking target practice with the bow. Shortly, " .. object .. " notice" .. verb_s .. " a significant increase in hand-eye coordination.")
    if utility_get_training_level_1040(1, npc) < 30 then
        utility_train_dexterity_1045(2, npc)
    end
end
