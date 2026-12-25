--- Healer services in Jaana's words: heal, cure poison, resurrect. Free while
-- she travels with the Avatar (her conversation passes 0 for every price then),
-- and she can't do it again for a while after (flag 41, timer 10).
---@param resurrect_cost integer
---@param cure_poison_cost integer
---@param heal_cost integer
function utility_human_healer_services_0926(resurrect_cost, cure_poison_cost, heal_cost)
    local travelling = npc_id_in_party(5)
    local done = healer_services({
        offer = "\"I am able to heal, cure poison, and resurrect. Art thou interested in one of these services?\"",
        decline = "\"If thou hast need of my services later, I will be here.\"",
        which = "\"Which of my services dost thou have need of?\"",
        who = "\"Who dost thou wish to be %s?\"",
        nobody = "\"Avatar! Thou dost tell me to prepare to heal and then thou dost tell me 'Nobody'! Is this thine idea of a joke? Healing is a serious business!\"",
        no_body = "\"I do believe I am going blind. I do not see anyone who is in need of resurrection. Art thou fooling me again, or art thou hiding the injured one? I must be able to see the person to help them. If thou art carrying thy friend in thy pack, pray lay them on the ground so that I may perform my duties as thou hast requested.\"",
        body = "\"Indeed, thy friend is grievously wounded. Make room here, and I will heal them to the best of mine abilities.\"",
        price = "\"My price is %d gold. Is this price agreeable?\"",
        no_gold = "\"Thou dost not have that much gold! Mayhaps thou couldst return with more and purchase the service then.\"",
        refused = "\"Then thou must look elsewhere for that service.\"",
        free = travelling and "\"Since I am travelling in thy group, I shall waive my fee.\"" or nil,
    }, resurrect_cost, cure_poison_cost, heal_cost, travelling and 5 or nil)
    if done and travelling then
        set_flag(41, true)
        set_timer(10)
    end
end
