--- Healer services in a gargoyle's words (Inmanilem): heal, cure poison, resurrect.
---@param resurrect_cost integer
---@param cure_poison_cost integer
---@param heal_cost integer
function utility_gargoyle_healer_services_0925(resurrect_cost, cure_poison_cost, heal_cost)
    healer_services({
        offer = "\"To be able to heal, cure poison, and resurrect. To be interested in one of these services?\"",
        decline = "\"To be here later if you need me.\"",
        which = "\"To need which of my services?\"",
        verbs = { heal = "heal", cure = "cure" },
        who = "\"To want to %s whom?\"",
        nobody = "\"To have no need for my healing.\"",
        no_body = "\"To not see anyone who is in need of resurrection. To have to see the body to save the spirit. To lay your companion on the ground so that I may return them to this world.\"",
        body = "\"To be sorely wounded. To attempt to restore them to this world.\"",
        price = "\"To charge %d gold. To still want my services?\"",
        no_gold = "\"To have not that much gold! To perhaps return with more and purchase the service then.\"",
        refused = "\"Sorry. To look elsewhere for that service then.\"",
        result = {
            healed = "\"To have healed the wounds.\"",
            healthy_self = "\"To seem quite healthy!\"",
            healthy_other = "\"To be already healthy!\"",
            cured = "\"To have healed the wounds.\"",
            not_poisoned = "\"To not need curing!\"",
            raised = "\"To breathe again. To be alive!\"",
            not_raised = "\"To not be able to save them. To give them a proper burial for you.\"",
        },
    }, resurrect_cost, cure_poison_cost, heal_cost)
end
