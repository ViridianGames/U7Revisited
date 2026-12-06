--- Best guess: Manages a lit light source (e.g., candle), changing it to unlit (ID 336) when used, examined, or dropped, and handling equipping.
-- Usecode 0x152 (lit candle).
function object_light_0338(eventid, objectref)
    local dir

    if eventid == 1 or eventid == 2 then
        set_object_shape(objectref, 336)
        halt_scheduled(objectref)
    end
    if eventid == 7 then
        set_object_shape(objectref, 336)
        dir = find_direction(-356, objectref)
        execute_usecode_array(-356, {17505, 17514, 8449, dir, 7769})
    end
    if eventid == 5 then
        item_lit_torch_cleanup_1029(objectref)
    end
end
