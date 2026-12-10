--- Usecode Func093E: true while the Avatar is inside Trinsic's walls
--- (x 912-1104, z 2064-2352, any lift). The Orb does nothing there until
--- flag 87. Bounds are engine order {x, lift, z}.
function utility_location_coords_1086()
    local x, y, z = get_npc_position(0)
    return x >= 912 and x <= 1104 and z >= 2064 and z <= 2352 and y >= 0 and y <= 15
end
