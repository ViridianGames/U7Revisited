--- Usecode 0x93A: what some hours of rest do. Every party member who is well fed is
--- cured, gets back 2 health and 2 mana an hour, and eats 1 food an hour. Lit torches
--- and candles nearby burn down.
---@param objectref integer The bed; lights within 30 tiles of it burn down
---@param hours integer How long the rest was

local LIGHTS_BURNT_OUT = { [338] = 997, [701] = 595 }

function utility_party_mana_status_fx_1082(objectref, hours)
    for _, npc in ipairs(get_party_list2()) do
        local food = get_npc_property(npc, 9)
        if food >= 10 then
            local id = get_npc_object_id(npc)
            if npc ~= 0 then
                clear_item_flag(id, 1) -- the Avatar wakes when the rest is over
            end
            for _, flag in ipairs({ 8, 7, 3, 2, 0, 9 }) do
                clear_item_flag(id, flag)
            end
            utility_adjust_npc_property_1083(hours, 0, 3, npc) -- health, up to strength
            utility_adjust_npc_property_1083(hours, 6, 5, npc) -- mana, up to magic
            set_npc_property(npc, 9, math.max(0, food - hours))
        end
    end

    -- A light's quality is the minutes it has left; half the time counts.
    for lit, burnt_out in pairs(LIGHTS_BURNT_OUT) do
        for _, light in ipairs(find_nearby(objectref, lit, 30, 0)) do
            local left = get_object_quality(light)
            if left < hours * 30 then
                halt_scheduled(light)
                set_object_shape(light, burnt_out)
                set_object_quality(light, 255)
            else
                set_object_quality(light, left - hours * 30)
            end
        end
    end
end
