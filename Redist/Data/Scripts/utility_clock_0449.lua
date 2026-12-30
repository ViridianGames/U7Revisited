--- Trigger in Alagner's house in New Magincia, run when the area loads. The
--- scene of his murder waits above the ceiling (lift 6) from the start of the
--- game. Once the Wisps have read his notebook (flag 343), the next visit takes
--- Alagner away and brings the scene down to the floor (flag 404, timer 6). On a
--- visit a day or more after that, it is cleared away. (usecode 06C1)
function utility_clock_0449(eventid, objectref)
    if eventid ~= 3 or not get_flag(343) then
        return
    end

    if not get_flag(404) then
        -- This also takes his body, if he was already dead. The original looks
        -- for that one separately.
        remove_npc(246)

        -- shape, filter mask: the victim, candles, bucket and blood
        for _, want in ipairs({ {867, 0}, {338, 0}, {810, 0}, {912, 176} }) do
            for _, item in ipairs(find_nearby(objectref, want[1], 15, want[2])) do
                local pos = get_object_position(item) -- x, lift, z
                if pos[2] == 6 then
                    -- The victim and the blood lie on top of the rug.
                    local lift = (want[1] == 867 or want[1] == 912) and 1 or 0
                    if set_last_created(item) then
                        update_last_created({pos[1], lift, pos[3]})
                    end
                end
            end
        end
        set_flag(404, true)
        set_timer(6)
    elseif get_timer(6) >= 24 then
        utility_clear_nearby_items_0783(eventid, objectref)
        remove_item(objectref)
    end
end
