-- Shape 693: whistle. Usecode Func02B5.
-- Double-click plays the whistle (track 55). Trellek's Emp whistle (frame 1)
-- also calls every wisp (shape 534) near the Avatar over to talk (schedule 3).

function object_whistle_0693(eventid, objectref)
    if eventid ~= 1 then
        return
    end

    play_instrument(objectref, 55)
    if get_object_frame(objectref) ~= 1 then
        return
    end

    close_gumps()
    local wisps = find_nearby_avatar(534) or {}
    for _, wisp in ipairs(wisps) do
        -- set_schedule_type takes an NPC number for NPCs, an object id otherwise.
        local npc = get_npc_number(wisp)
        if npc and npc >= 0 then
            set_schedule_type(npc, 3)
        else
            set_schedule_type(wisp, 3)
        end
    end
end
