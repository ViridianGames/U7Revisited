--- Healer services in Lord British's words: heal, cure poison, resurrect, all free.
---@param resurrect_cost integer (0)
---@param cure_poison_cost integer (0)
---@param heal_cost integer (0)
function utility_free_healer_services_0948(resurrect_cost, cure_poison_cost, heal_cost)
    healer_services({
        offer = "\"I can still heal, cure poison, and sometimes resurrect. Art thou in need of one of these?\"",
        decline = "\"If thou hast need of my services later, I will be here.\"",
        which = "\"Of which service dost thou have need?\"",
        who = "\"Who dost thou wish to be %s?\"",
        nobody = "\"'Tis good to hear that thou art well. Do not hesitate to come and see me if thou dost need healing of any kind.\"",
        no_body = "\"I do apologize, {name}, but I do not see anyone who must be resurrected. I must be able to see the body. If thou art carrying thine unlucky companion, please lay them on the ground.\"",
        body = "\"Indeed, this person is badly wounded. I will attempt to return them to health.\"",
        free = "\"Of course, it will never cost thee anything to use mine healing services.\"",
        done = "\"Done!\"",
    }, resurrect_cost or 0, cure_poison_cost or 0, heal_cost or 0)
end
