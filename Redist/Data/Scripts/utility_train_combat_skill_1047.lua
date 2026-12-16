--- Best guess: Improves an NPC's combat skill toward its dexterity, using up training points.
-- Usecode 0x917. Each step moves combat halfway to dexterity, or +1 once it has caught up (max 30).
---@param steps integer How many points to train
---@param npc integer|string The NPC to train
function utility_train_combat_skill_1047(steps, npc)
    for _ = 1, steps do
        local dex = utility_get_training_level_1040(1, npc)
        local combat = utility_get_training_level_1040(4, npc)
        local new_combat = (combat + dex + 1) // 2
        if new_combat >= dex then
            new_combat = combat + 1
            if new_combat >= 30 then
                new_combat = 30
            end
        end
        utility_set_training_level_1042(new_combat - combat, 4, npc)
        utility_set_training_level_1042(-1, 7, npc)
    end
end
