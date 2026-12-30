--- Wake-up egg (usecode 0x6BC): 50 of these lie around the world, mostly in
--- dungeons. When the Avatar comes near, every creature around the egg that is
--- not in the party wakes up and turns to combat (Lasher's cave: the dragons).
--- The egg's quality is the radius in tiles; 0 means 40.
function utility_event_0444(eventid, objectref)
    if eventid ~= 3 then
        return
    end

    local radius = get_object_quality(objectref)
    if radius == 0 then
        radius = 40
    end

    -- 359 = any shape, 8 = living creatures only.
    for _, npc in ipairs(find_nearby(objectref, 359, radius, 8)) do
        if not get_item_flag(npc, 6) then -- 6 = in the party
            utility_remove_npc_from_party_1087(0, npc) -- 0 = combat
            clear_item_flag(npc, 1) -- 1 = asleep
        end
    end
end
