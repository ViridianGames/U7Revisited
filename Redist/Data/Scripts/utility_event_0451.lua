--- Trigger at the Minoc murder scene (the sawmill), run when the Avatar comes
--- near. The first visit marks the bodies as found (flag 290) and starts timer 5.
--- On a visit a day or more later, the scene is cleared away. (usecode 06C3)
--- The original also removes this trigger on a return within the day, which
--- leaves the bodies there for good. Here it waits for a later visit instead.
function utility_event_0451(eventid, objectref)
    if eventid ~= 3 then
        return
    end

    if not get_flag(290) then
        set_flag(290, true)
        set_timer(5)
    elseif get_timer(5) >= 24 then
        utility_clear_nearby_items_0783(eventid, objectref)
        remove_item(objectref)
    end
end
