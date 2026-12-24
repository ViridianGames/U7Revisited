--- Orb of the Moons (usecode Func0311), rewritten from the original.
--- Use it on a spot near the Avatar: a red moongate opens there, set to the
--- direction of that spot (0 = north, clockwise). The Avatar walks in and the
--- party goes where utility_position_0803 says for that direction.
--- Positions here are engine order {x, lift, z}.
---
--- The earlier conversion: tested flag 57 instead of 87, built the gate only
--- when creating it failed, passed set_object_quality/set_item_flag args in
--- reverse, read the target as a usecode [obj, x, y, z] click, and inverted
--- the gate checks on arrival - so the Orb never opened a gate.
function object_orb_0785(eventid, objectref)
    if eventid == 1 then
        if get_flag(4) then
            utility_apply_value_action_1022({"@It work before.@", "@How odd!@"})
            return
        end
        -- Inside Trinsic it does nothing until flag 87 is set.
        if not (get_flag(87) or not utility_location_coords_1086()) then
            return
        end

        local _, tileX, tileZ, lift = click_on_tile()
        if not tileX then
            return
        end
        local pos = {tileX, lift or 0, tileZ}

        local avatar = get_avatar_ref()
        -- The direction is picked by how the click looks on screen, so each of
        -- the eight gets an even fan whatever the camera angle (the original's
        -- straight-down view had no such skew).
        local dir
        if find_screen_direction then
            dir = find_screen_direction(avatar, tileX + 0.5, tileZ + 0.5)
        else
            dir = find_direction(avatar, tileX + 0.5, tileZ + 0.5)
        end
        local axis, gateShape
        if dir == 0 or dir == 4 then
            axis = 1
            gateShape = 779
        else
            axis = 3
            gateShape = 157
        end
        pos[axis] = pos[axis] + 2

        -- Find room for the gate, up to three lifts higher.
        if not is_not_blocked(0, gateShape, pos) then
            local placed = false
            for _ = 1, 3 do
                pos[2] = pos[2] + 1
                if is_not_blocked(0, gateShape, pos) then
                    placed = true
                    break
                end
            end
            if not placed then
                flash_mouse(0)
                return
            end
        end

        close_gumps()
        local gate = create_new_object(gateShape)
        if not gate then
            return
        end
        close_gumps()
        update_last_created(pos)
        pos[axis] = pos[axis] - 2
        play_music(0, 51)
        set_item_flag(gate, 18)
        set_object_quality(gate, dir)
        execute_usecode_array(gate, {7981, 3, -1, 17419, 8016, 4, 8006, 5, -7, 7947, 5, 5, -1, 17420, 8014, 4, 8006, 10, -1, 17419, 8014, 0, 7750})
        -- Gate 157 is a model with the rise, shimmer and sink baked into its
        -- "idle" clip: play it with the shimmer held. The frame script above
        -- still times the gate, and its closing steps (frames going back)
        -- release the hold so the model sinks. Gate 779 draws from its shape
        -- frames, so this returns false there and the frame script animates it.
        play_model_animation(gate, "idle", 0.25, 34 / 24)

        -- The original also runs a short step/face/wait script on the Avatar
        -- here. Left out: while it runs the Avatar counts as busy and will not
        -- take the walk below, and the walk does the stepping anyway.

        -- Walk target: one tile in from the gate, on the Avatar's side.
        local ax, ay, az = get_npc_position(0)
        local avatarPos = {ax, ay, az}
        local side = (axis == 1) and 3 or 1
        if pos[side] < avatarPos[side] then
            pos[side] = pos[side] + 1
        else
            pos[side] = pos[side] - 1
        end

        if path_run_usecode(pos, 785, gate, 7, true) then
            set_path_failure(8, gate, 785)
            -- An Orb used from the ground goes back into the party's packs.
            if not is_object_in_party_inventory(785) then
                remove_item(objectref)
                add_party_items(false, 0, 0, 785, 1)
            end
        else
            utility_add_container_items_0801(gate)
        end
    elseif eventid == 8 then
        -- Could not reach the gate: it closes.
        if utility_item_type_in_set_0806(objectref) then
            utility_add_container_items_0801(objectref)
            utility_apply_value_action_1022({"@Let thyself enter.@", "@No, Avatar.@"})
        end
    elseif eventid == 7 then
        -- Reached the gate: it closes behind the party as they go through.
        if utility_item_type_in_set_0806(objectref) then
            utility_add_container_items_0801(objectref)
            mech_party_damage_by_item_0804(objectref)
        end
    end
end
