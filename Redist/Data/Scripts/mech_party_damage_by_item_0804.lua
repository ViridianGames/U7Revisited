--- Usecode Func0824: stepping into a moongate.
--- While the ether is disturbed a gate misfires one time in three (except
--- quality-8 gates): it hurts the Avatar and throws them back. Otherwise the
--- party goes where Func0823 says. Callers pass the gate itself.
--- Intrinsics as in the original: reduce_health (0x71), play_sound_effect2
--- (0x86), fade_palette (0x8C). The earlier conversion called made-up names.
function mech_party_damage_by_item_0804(gate)
    local avatar = get_avatar_ref()
    if random(1, 3) == 1 and get_object_quality(gate) ~= 8 then
        reduce_health(avatar, 3, 4)
        play_sound_effect(62, gate)
        local ax, ay, az = get_npc_position(0)
        local avatarPos = {ax, ay, az}
        local g = get_object_position(gate)
        local gatePos = {g[1], g[2], g[3]}
        local shape = get_object_shape(gate)
        if shape == 776 or shape == 777 or shape == 779 then
            avatarPos = utility_position_0805(2, gatePos, avatarPos)
        elseif shape == 157 then
            avatarPos = utility_position_0805(1, gatePos, avatarPos)
        end
        set_npc_pos(0, math.floor(avatarPos[1]), math.floor(avatarPos[2]), math.floor(avatarPos[3]))
    else
        fade_palette(12, 1, 0)
        play_sound_effect(11, gate)
        local dest = utility_position_0803(gate)
        teleport_party(dest[1], dest[2], dest[3])
        add_containerobject_s(avatar, {1590, 17493, 7715})
    end
end
