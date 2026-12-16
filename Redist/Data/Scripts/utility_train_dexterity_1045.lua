--- Best guess: Improves an NPC's dexterity, and with it combat skill, using up training points.
-- Usecode 0x915. Each step: dexterity +1, combat scaled up in proportion, one training point spent.
---@param steps integer How many points to train
---@param npc integer|string The NPC to train
function utility_train_dexterity_1045(steps, npc)
    for _ = 1, steps do
        local dex = utility_get_training_level_1040(1, npc)
        utility_set_training_level_1042(1, 1, npc)
        local new_dex = dex + 1
        local combat = utility_get_training_level_1040(4, npc)
        local new_combat = (new_dex * combat + (dex - 1)) // math.max(dex, 1)
        utility_set_training_level_1042(new_combat - combat, 4, npc)
        utility_set_training_level_1042(-1, 7, npc)
    end
end
