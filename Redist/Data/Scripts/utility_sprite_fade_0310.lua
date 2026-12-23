--- Usecode Func0636: after a moongate jump, fade the palette back in and,
--- when it runs on the Avatar, play sprite 7 where they arrived.
--- The earlier conversion called set_game_state and apply_sprite_effect,
--- which do not exist (the original calls fade_palette and sprite_effect).
function utility_sprite_fade_0310(eventid, objectref)
    fade_palette(12, 1, 1)
    if objectref == get_avatar_ref() or objectref == -356 or objectref == 356 then
        local pos = get_object_position(objectref)
        if pos then
            -- sprite_effect reads z, x, sprite, height from arguments 5-8.
            sprite_effect(-1, 0, 0, 0, pos[3], pos[1], 7, pos[2])
        end
    end
end
