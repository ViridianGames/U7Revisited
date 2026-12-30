--- Clears a murder scene away: every object of these shapes within 15 tiles of
--- objectref. The caller passes on its own eventid and objectref. (usecode 080F)
function utility_clear_nearby_items_0783(eventid, objectref)
    if eventid ~= 3 then
        return
    end

    -- shape, filter mask
    local wanted = {
        {867, 0},   -- murder victim
        {338, 0},   -- lit light source (the candles)
        {336, 0},   -- unlit light source
        {810, 176}, -- bucket
        {912, 128}, -- blood
        {636, 0},   -- serpentine dagger
        {168, 176}, -- beam of light
    }
    for _, want in ipairs(wanted) do
        for _, item in ipairs(find_nearby(objectref, want[1], 15, want[2])) do
            remove_item(item)
        end
    end
end
