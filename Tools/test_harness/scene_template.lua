--- A test scene for Tools/test_harness. run_scene.sh copies it into the run
--- folder as utility_release_tour.lua, and the harness starts it a second after
--- the game reaches sandbox mode (T_NORMAL_FIRST=1: a normal new game instead).
---
--- Copy this file, change SCENE_START and play(), and run:
---   bash Tools/test_harness/run_scene.sh my_scene.lua build/test_harness/shots/my_scene
---
--- Anything written with io.stderr:write ends up in run.log next to the stills;
--- start test lines with a tag of your own so they are easy to grep.
--- The scene's clock is the harness's fixed 60 fps clock, so wait(1) is one
--- second of game time however slowly the machine draws.

-- Where the camera starts: x, z, zoom, angle (degrees), hour.
local SCENE_START = { 1077, 2213, 18, 0, 10 }

-- Black, move the camera, set the time, back in.
local function cut_to(x, z, zoom, angle, hour)
    fade_out(1)
    wait(1.05)
    close_all_roofs()
    set_time_of_day(hour, 0)
    camera_fly_to(x, z, zoom, angle, 0)
    fade_in(1)
end

-- Example: the intro's red moongate (shape 157, a model with its rise, shimmer
-- and sink in the clip "idle"). It rises, holds, then sinks on release.
local function play()
    local gate = create_new_object(157)
    update_last_created({1080, 0, 2214})
    io.stderr:write("SCENE gate started " .. tostring(play_model_animation(gate, "idle", 0.25, 34 / 24)) .. "\n")
    wait(3)
    release_model_animation(gate)
    local steps = 0
    while is_model_animation_playing(gate) and steps < 20 do
        wait(0.1)
        steps = steps + 1
    end
    io.stderr:write("SCENE gate sank after " .. steps * 0.1 .. " s\n")
    destroy_object(gate)
    wait(1)
end

function utility_release_tour()
    block_input()
    hide_ui_elements()
    local s = SCENE_START
    cut_to(s[1], s[2], s[3], s[4], s[5])
    play()
end
