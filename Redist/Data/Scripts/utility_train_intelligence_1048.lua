--- Best guess: Improves an NPC's magic toward its intelligence, using up training points.
-- Usecode 0x918. Each step moves magic halfway to intelligence, or +1 once it has caught up (max 30).
---@param steps integer How many points to train
---@param npc integer|string The NPC to train
function utility_train_intelligence_1048(steps, npc)
    for _ = 1, steps do
        local intel = utility_get_training_level_1040(2, npc)
        local magic = utility_get_training_level_1040(6, npc)
        local new_magic = (magic + intel + 1) // 2
        if new_magic >= intel then
            new_magic = magic + 1
            if new_magic >= 30 then
                new_magic = 30
            end
        end
        utility_set_training_level_1042(new_magic - magic, 6, npc)
        utility_set_training_level_1042(-1, 7, npc)
    end
end
