--- Best guess: Trains intelligence: each step gives +1 intelligence for one training point.
-- Usecode 0x916.
---@param steps integer How many points to train
---@param npc integer|string The NPC to train
function utility_init_training_2_7_1046(steps, npc)
    for _ = 1, steps do
        utility_set_training_level_1042(1, 2, npc)
        utility_set_training_level_1042(-1, 7, npc)
    end
end
