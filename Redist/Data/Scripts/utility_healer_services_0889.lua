--- Healer services in Elad's words: heal, cure poison, resurrect.
---@param resurrect_cost integer
---@param cure_cost integer
---@param heal_cost integer
function utility_healer_services_0889(resurrect_cost, cure_cost, heal_cost)
    healer_services({
        offer = "\"Art thou in need of healing, curing, or resurrection?\"",
        decline = "\"Very well. If thou hast need of my services later, I will be available.\"",
        which = "\"Which of my services dost thou have need of?\"",
        who = "\"Whom dost thou wish to have %s?\"",
        nobody = "\"Though I want thy business, I am pleased to see my services are not needed!\"",
        no_body = "\"Well, I do not seem to see anyone who needs mine assistance...\"",
        price = "\"My price is %d gold. Dost thou agree?\"",
        no_gold = "\"Thou dost not have that much gold!...\"",
        refused = "\"Then thou must look elsewhere for that service.\"",
    }, resurrect_cost, cure_cost, heal_cost)
end
