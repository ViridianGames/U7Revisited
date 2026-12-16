--- Best guess: Feeds food or drink to the party member the player clicks on, raising their food level, with a remark.
-- Usecode 0x813. Called by the food, drink and garlic scripts.
---@param sound integer Sound effect to play while eating
---@param food_value integer How much the food fills (added to the food level, property 9)
---@param food integer The food object being eaten
function utility_npc_feed_garlic_0787(sound, food_value, food)
    local eater = click_on_item()
    if not eater then
        return
    end

    local in_party = false
    for _, npc in ipairs(get_party_list2()) do
        if get_npc_name(npc) == eater then
            in_party = true
            break
        end
    end
    -- Asleep (1), paralyzed (7) or dead (4) party members cannot eat.
    if not in_party or get_item_flag(eater, 1) or get_item_flag(eater, 7) or get_item_flag(eater, 4) then
        return
    end

    local hunger = get_npc_property(eater, 9)
    local after = hunger + food_value
    local remark
    if hunger > 24 then
        remark = "@No, thank thee.@"
    else
        utility_item_props_11_23_action_1018(food) -- someone else's food: theft check
        play_sound_effect(sound)
        utility_item_quantity_adjust_1061(food) -- one fewer in the stack
        local roll = random(1, 10)
        if hunger <= 4 then
            if after <= 4 then
                remark = "@More!@"
                if roll < 6 then
                    remark = "@I must have more!@"
                end
            elseif after < 10 then
                remark = "@I am still hungry.@"
                if roll < 6 and eater ~= get_npc_name(-356) then
                    remark = "@May I have some more?@"
                end
            elseif after < 20 then
                if get_object_shape(food) == 842 then
                    remark = "@Yum, garlic!@"
                else
                    remark = "@Ah yes, much better.@"
                end
            else
                remark = "@That hit the spot!@"
                if roll < 6 then
                    remark = "@Burp@"
                end
            end
        elseif hunger < 20 then
            -- As in the original, the garlic line is immediately replaced.
            remark = "@Ahh, very tasty.@"
            if after > 24 and roll < 3 then
                remark = "@Belch@"
            end
        elseif get_flag(155) and roll < 2 then
            remark = "@I'll soon be plump.@"
        elseif roll < 5 then
            remark = "@I'll soon be plump.@"
        end
    end

    if remark and remark ~= "" and utility_npc_eligibility_check_1079(eater) then
        item_say(remark, eater)
    end
    utility_set_training_level_1042(food_value, 9, eater)
end
