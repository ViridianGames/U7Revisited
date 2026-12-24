--- Usecode Func06E0: the egg beside each of the eight classic moongates.
--- Until flag 4 is set the moongates there are not working: when this area
--- is cached in, every moongate (776, 777) within 10 tiles is removed, and
--- this egg with them. Once flag 4 is set they stay and work.
--- The earlier conversion called unpack (gone in this Lua) and nested the first
--- list inside the second, so it never removed anything.
function utility_event_0480(eventid, objectref)
    if eventid ~= 3 or get_flag(4) then
        return
    end
    local gates = {}
    for _, shape in ipairs({776, 777}) do
        local found = find_nearby(16, 10, shape, objectref)
        if type(found) == "table" then
            for _, gate in ipairs(found) do
                table.insert(gates, gate)
            end
        end
    end
    for _, gate in ipairs(gates) do
        utility_item_quantity_adjust_1061(gate)
    end
    utility_item_quantity_adjust_1061(objectref)
end
