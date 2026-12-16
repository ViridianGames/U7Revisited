--- Best guess: Handles item type changes and actions based on event IDs, setting an item type (303) or triggering actions for a quest item (936).
-- Usecode 0x12F.
function object_type_303_change_0303(eventid, objectref)
    if eventid == 2 then
        set_object_shape(objectref, 303)
        abort()
    end
    if eventid == 1 then
        flash_mouse(0)
        return
    end
    utility_add_container_items_0819(936, objectref)
end
