--- Usecode Func0823: where an Orb of the Moons gate leads. The gate's quality
--- is the direction the Orb was used toward (0 = north, clockwise).
--- Returns {x, lift, z} in engine order (get_object_position's order).
--- The tables are in element order: usecode pushes array values last-first,
--- and the earlier conversion copied push order, sending every direction to
--- the wrong gate. NW (7) leads to the Shrine of Spirituality once flag 308
--- is set; before that it goes to Moonglow (entry 9).
function utility_position_0803(gate)
    local xs    = {1231, 261, 519, 1855, 1023, 2175, 567, 2919, 2879}
    local ys    = {1314, 2826, 491, 402, 2435, 2338, 1609, 2402, 1810}
    local lifts = {0, 0, 0, 0, 1, 0, 0, 2, 0}
    local index = get_object_quality(gate) + 1
    if not get_flag(308) and index == 8 then
        index = 9
    end
    return {xs[index], lifts[index], ys[index]}
end
