--- Healer services in Chantu's words (Trinsic): heal, cure poison, resurrect.
---@param resurrect_cost integer
---@param cure_cost integer
---@param heal_cost integer
function utility_healer_services_0864(resurrect_cost, cure_cost, heal_cost)
    healer_services({
        offer = "\"I am able to heal, cure poison, and resurrect. Art thou in need of one of these services?\"",
        decline = "\"Well, if thou dost decide that my services are needed...\"",
        which = "\"Which of my services dost thou need?\"",
        who = "\"Who dost thou wish to be %s?\"",
        nobody = "\"So thou art healthy? 'Tis good news...\"",
        no_body = "\"I apologize, {name}, but I do not see anyone who is in need of resurrection...\"",
        body = "\"Indeed, thy friend has departed this life...\"",
        price = "\"My price is %d gold. Is this satisfactory?\"",
        no_gold = "\"Thou dost not have any gold...\"",
        refused = "\"Then I am truly sorry...\"",
    }, resurrect_cost, cure_cost, heal_cost)
end
