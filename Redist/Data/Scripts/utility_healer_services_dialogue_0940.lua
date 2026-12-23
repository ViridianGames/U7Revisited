--- Healer services in Lady Leigh's words: heal, cure poison, resurrect.
---@param resurrect_cost integer
---@param cure_poison_cost integer
---@param heal_cost integer
function utility_healer_services_dialogue_0940(resurrect_cost, cure_poison_cost, heal_cost)
    healer_services({
        offer = "\"I am qualified to heal, cure poison, and resurrect. Art thou interested in one of these services?\"",
        decline = "\"If thou needest my services later, I will be here.\"",
        which = "\"Which of my services dost thou have need of?\"",
        who = "\"Who dost thou wish to have %s?\"",
        nobody = "\"Excellent, thou art uninjured!\"",
        no_body = "\"There seems to be no one who needs such assistance. Perhaps, if I have overlooked anyone, thou couldst set him or her before me.\"",
        body = "\"Indeed, this individual needs restoration!\"",
        price = "\"My price is %d gold. Art thou interested?\"",
        no_gold = "\"Thou dost not have enough gold! Mayhaps thou couldst return when thou hast more.\"",
        refused = "\"Then thou must go elsewhere.\"",
    }, resurrect_cost, cure_poison_cost, heal_cost)
end
