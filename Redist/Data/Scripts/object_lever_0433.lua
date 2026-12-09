--- Best guess: Manages state-based interactions for an object (e.g., lever or switch), adjusting quality (30 or 31) based on state, likely part of a puzzle or mechanism.
function object_lever_0433(eventid, objectref)
    local var_0000

    if eventid ~= 1 then
        return
    end
    var_0000 = utility_frame_mod4_0795(objectref)
    if var_0000 == 1 then
        play_sound_effect(28, objectref)
        -- usecode: if Func081D succeeds, also run Func081E on paired piece
        if utility_position_0797(1, 0, 3, 0, 432, objectref) then
            door_paired_stub_0798(7, 0, 0, 0, 270, 2, 1, 376, objectref)
            set_object_quality(objectref, 31)
        else
            utility_msg_door_blocked_0792(objectref)
        end
    elseif var_0000 == 0 then
        play_sound_effect(28, objectref)
        if utility_position_0797(7, -3, 0, 1, 432, objectref) then
            door_paired_stub_0798(7, 0, 0, 1, 270, 1, 0, 376, objectref)
            set_object_quality(objectref, 30)
        else
            utility_msg_door_blocked_0792(objectref)
        end
    end
end