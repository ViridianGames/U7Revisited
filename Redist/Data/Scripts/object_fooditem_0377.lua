--- Usecode 0x179: food. The player picks who eats it (utility_npc_feed_garlic_0787).

-- How much each kind fills, by frame: bread, bread, rolls, fruitcake, cake, pie,
-- pastry, sausage, mutton, beef, fowl, ham, trout, flounder, meat, dried meat, apple,
-- bananas, carrots, grapes, pumpkin, pumpkin, leeks, ribs, egg, butter, cheese,
-- cheese, green cheese, potatoes, fish and chips, silverleaf meal.
local FOOD_VALUE = {
    [0] = 4, 6, 2, 5, 3, 3, 1, 12, 24, 16, 24, 24, 4, 8, 16, 6,
    2, 3, 2, 1, 4, 3, 1, 24, 3, 1, 9, 2, 31, 8, 6, 0
}

-- Too rare to be eaten without asking: green cheese and silverleaf meals.
local RARE = { [28] = true, [31] = true }

local WELL_FED = 10

-- One party member eats from the party's packs until they have the food wanted, or
-- there is nothing left to eat. They take the smallest item that is enough, or failing
-- that the most filling one, and go on. Returns how many items were eaten.
local function eat_up_to(npc, wanted)
    local eaten = 0
    local food = get_npc_property(npc, 9)
    while food < wanted do
        local best, best_value
        for _, item in ipairs(get_container_objects(-359, -359, 377, -357) or {}) do
            local frame = get_object_frame(item)
            local value = FOOD_VALUE[frame] or 0
            if value > 0 and not RARE[frame] then
                local enough = food + value >= wanted
                local best_enough = best and food + best_value >= wanted
                if not best
                    or enough and (not best_enough or value < best_value)
                    or not enough and not best_enough and value > best_value then
                    best, best_value = item, value
                end
            end
        end
        if not best then
            break
        end
        utility_item_quantity_adjust_1061(best) -- one fewer in the stack
        food = math.min(food + best_value, 31)
        set_npc_property(npc, 9, food)
        eaten = eaten + 1
    end
    return eaten
end

--- "Auto-eat on rest": the party eats enough to wake up with 10 food, as every hour of
--- rest uses 1. Only ordinary food: no reagents, drinks or rarities. When there is not
--- enough, everyone first gets to the 10 that lets the rest heal them.
---@param hours integer How long the rest will be
function party_eats_before_rest(hours)
    local eaten, still_hungry = 0, false
    for _, wanted in ipairs({ WELL_FED, WELL_FED + hours }) do
        still_hungry = false
        for _, npc in ipairs(get_party_list2()) do
            if not get_item_flag(get_npc_object_id(npc), 4) then -- 4: dead
                eaten = eaten + eat_up_to(npc, wanted)
                still_hungry = still_hungry or get_npc_property(npc, 9) < wanted
            end
        end
    end

    if eaten > 0 then
        console_log("The party ate " .. eaten .. (eaten == 1 and " item" or " items") .. " of food before resting.")
    end
    if still_hungry then
        console_log("There was not enough food for everyone.")
    end
end

function object_fooditem_0377(eventid, objectref)
    utility_npc_feed_garlic_0787(91, FOOD_VALUE[get_object_frame(objectref)] or 0, objectref)
end
