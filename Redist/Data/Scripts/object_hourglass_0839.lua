--- Best guess: Calls up the Time Lord when the hourglass is used, once the Sphere has been destroyed (flag 4).
-- Usecode 0x347.
function object_hourglass_0839(eventid, objectref)
    if eventid == 1 then
        if get_object_frame(objectref) == 1 and get_flag(4) then
            -- calle passes the current event on to the Time Lord's function.
            object_unknown_0617(eventid, objectref)
            play_sound_effect(67)
        end
    end
end
