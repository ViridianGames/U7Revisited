--- Gargoyle haggling (original 0x94B). One round per call: the shopkeeper states
--- his price, the player makes an offer, and the shopkeeper either takes it,
--- walks away, or names a new price. Returns the price to sell at, or 0 for no sale.
---   npc    the shopkeeper (unused beyond the original's name lookup)
---   price  the shopkeeper's opening price
function utility_haggle_price_1099(npc, price)
    local asking = price      -- the shopkeeper's current price
    local offer = price       -- the player's offer
    local previous = 0        -- the player's previous offer
    local final = false       -- the shopkeeper has made his last offer
    local roll

    while true do
        if final then
            add_dialogue("\"To be my final offer -- " .. asking .. ".\"")
        else
            add_dialogue("\"To want " .. asking .. " gold.\"")
        end

        local most = asking * 3 // 2
        -- Thresholds: [3] half the price, [4] a quarter of it.
        local tiers = {most, asking, asking // 2, asking // 4}

        if final then
            add_dialogue("\"To accept?\"")
            if utility_ask_yes_no_1034() then
                add_dialogue("\"To have a deal.\"")
                return asking
            end
            add_dialogue("\"To wonder why you bothered me.\"")
            return 0
        end

        previous = offer
        add_dialogue("\"To have another offer?\"")
        offer = input_numeric_value(0, most, 1, 0)

        if offer == 0 then
            add_dialogue("\"To notice you are obviously not interested.\"")
            return 0
        end
        if offer >= asking then
            add_dialogue("\"To accept your offer.\"")
            return offer
        end
        if offer < tiers[4] then
            add_dialogue("\"To be happy,\" he says. \"To have wanted to keep it anyway! To tell you to leave.\"")
            abort()
            return 0
        end

        roll = get_random(100)
        if previous == 0 then
            previous = tiers[3]
        end

        -- Counter-offer: come down by a random amount, but stay above the offer.
        local function counter()
            local step = get_random(math.abs((offer - previous) * 2))
            if asking - step <= offer then
                asking = offer + 1
            else
                asking = asking - step
            end
        end

        if offer >= tiers[3] then
            if roll >= 90 then
                final = true
                counter()
            elseif roll >= 30 then
                counter()
            else
                add_dialogue("\"To be agreed!\"")
                return offer
            end
        else
            if roll >= 40 then
                final = true
                counter()
            elseif roll >= 15 then
                counter()
            elseif roll >= 5 then
                add_dialogue("\"To be foolish to accept so little!\"")
                return 0
            else
                add_dialogue("\"To charge more next time. To have sold to you too cheaply!\"")
            end
        end

        -- The original returns here after one round; the caller states the new price.
        return asking
    end
end
