--- Best guess: Trains strength: each step gives +1 strength and +1 health for one training point.
-- Usecode 0x914.
---@param steps integer How many points to train
---@param npc integer|string The NPC to train
function utility_init_training_0_3_1044(steps, npc)
    for _ = 1, steps do
        utility_set_training_level_1042(1, 0, npc)
        utility_set_training_level_1042(1, 3, npc)
        utility_set_training_level_1042(-1, 7, npc)
    end
end
