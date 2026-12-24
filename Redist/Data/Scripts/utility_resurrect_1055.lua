--- Healer resurrect service: brings the body back to life, then takes the fee.
---@param cost integer The gold cost for the resurrection service
---@param body integer The body find_nearest found (or an NPC number)
---@param say table|nil Healer's own lines: raised, not_raised
function utility_resurrect_1055(cost, body, say)
    say = say or {}
    if resurrect(body) then
        add_dialogue(say.raised or "\"Breath doth return to the body. Thy comrade is alive!\"")
        if cost and cost > 0 then
            remove_party_items(true, -359, -359, 644, cost)
        end
    else
        add_dialogue(say.not_raised or "\"Alas, I cannot save thy friend. I will provide a proper burial. Thou must go on and continue with thine own life.\"")
    end
end
