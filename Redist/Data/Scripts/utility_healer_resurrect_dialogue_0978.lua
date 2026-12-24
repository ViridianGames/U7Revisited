--- Healer services in Reyna's words: healing, curing, resurrection.
---@param resurrect_cost integer
---@param cure_cost integer
---@param heal_cost integer
function utility_healer_resurrect_dialogue_0978(resurrect_cost, cure_cost, heal_cost)
    healer_services({
        offer = "\"Dost thou want mine aid?\"",
        decline = "\"I am glad of that, {lord}. I am happy to help those in need, but I would be far happier if there were never a need!\"",
        which = "\"What is thy need?\"",
        menu = { heal = "healing", cure = "curing", resurrect = "resurrection" },
        verbs = { heal = "healed", cure = "cured" },
        who = "\"Who needs to be %s?\"",
        nobody = "\"None of you seem to require mine aid.\"~~She appears pleased.",
        no_body = "\"I am sorry, but thou hast not presented anyone to me who requires mine assistance. If there is someone who truly needs my skills, I must have a closer look.\"",
        price = "\"I must charge thee %d gold. Is this price agreeable?\"",
        no_gold = "\"I am sorry, {lord}, but thou dost not have enough gold. Perhaps, I will be able to aid thee next time.\"",
        refused = "\"Then I cannot help thee, {lord}. I am truly sorry, but my fees are set.\"",
    }, resurrect_cost, cure_cost, heal_cost)
end
