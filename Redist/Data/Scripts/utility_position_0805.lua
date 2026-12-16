--- Usecode Func0825: where a moongate throws the Avatar back.
--- axis 1 = x, axis 2 = U7 y (our z). gatePos and avatarPos are {x, lift, z}
--- (get_object_position's order). The Avatar lands 3 tiles back on the side
--- they came from (4 when level with the gate). The original also plays a
--- knock-down animation here; not reproduced.
function utility_position_0805(axis, gatePos, avatarPos)
    local i = (axis == 2) and 3 or 1
    local step
    if avatarPos[i] >= gatePos[i] then
        if avatarPos[i] == gatePos[i] then
            step = 4
        else
            step = 3
        end
    else
        step = -3
    end
    avatarPos[i] = avatarPos[i] + step
    return avatarPos
end
