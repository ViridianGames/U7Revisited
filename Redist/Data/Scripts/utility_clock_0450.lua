--- Trigger in the Trinsic stable, run when the area loads. Once the password has
--- been given at the gate (flag 87), it clears the murder scene away: the blood,
--- Christopher's body and the candles, and Inamo's body in the back room.
--- Until then it does nothing. (usecode 06C2)
function utility_clock_0450(eventid, objectref)
    if eventid == 3 and get_flag(87) then
        utility_clear_nearby_items_0783(eventid, objectref)

        -- The original moves each of these off the map for good; removing them
        -- comes to the same thing.
        for _, blood in ipairs(find_nearby(objectref, 912, 60, 176)) do
            remove_item(blood)
        end
        -- Frames above 20 of the body shape: Inamo is frame 26.
        for _, body in ipairs(find_nearby(objectref, 414, 80, 0)) do
            if get_object_frame(body) > 20 then
                remove_item(body)
            end
        end
        remove_item(objectref)
    end
end
