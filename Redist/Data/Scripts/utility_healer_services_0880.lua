--- Healer services in Csil's words: heal, cure poison, resurrect.
---@param resurrect_cost integer
---@param cure_cost integer
---@param heal_cost integer
function utility_healer_services_0880(resurrect_cost, cure_cost, heal_cost)
    healer_services({
        offer = "\"I am qualified to heal, cure poison, and resurrect. Art thou interested in one of these services?\"",
        decline = "\"If thou hast need of my services later, I will be here.\"",
        which = "\"Which of my services dost thou have need of?\"",
        who = "\"Who dost thou wish to be %s?\"",
        nobody = "\"Very well. It pleases me that thou art healthy.\"",
        no_body = "\"I do not see anyone who needs resurrecting...\"",
        body = "\"Thy friend is badly wounded. I will attempt to restore them.\"",
        price = "\"My price is %d gold. Is this price agreeable?\"",
        no_gold = "\"Tsk, tsk. Thou dost not have enough gold for the service...\"",
        refused = "\"Then thou must look elsewhere for that service.\"",
    }, resurrect_cost, cure_cost, heal_cost)
end
