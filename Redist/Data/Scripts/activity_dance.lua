-- Activity 4: Dance
-- Port of Exult's Dance_schedule (schedule.cc): a Loiter_schedule with a
-- 4-tile area around where dancing started. Each step the dancer moves to a
-- random tile in that area and then does one of five routines: a spin in
-- place (standing, arms up or arms out), flapping the arms, or a punch.
-- (The old version only waited; its turning code had been left empty.)

local FRAME_STAND = 0
local FRAME_READY = 3
local FRAME_RAISE1 = 4
local FRAME_REACH1 = 5
local FRAME_STRIKE1 = 6
local FRAME_UP = 14
local FRAME_OUT = 15

local STEP = 0.2   -- Exult: 2 * std_delay between frames

-- Eight-way direction from (x1, z1) to (x2, z2); 0 north, 2 east, 4 south.
local function direction_to(x1, z1, x2, z2)
    local dx = x2 - x1
    local dz = z2 - z1
    if dx == 0 and dz == 0 then
        return 4
    end
    -- atan2 with north (-z) as 0, turning clockwise through east (+x).
    local angle = math.atan(dx, -dz)
    local dir = math.floor(angle / (math.pi / 4) + 0.5) % 8
    return dir
end

local function show(npc_id, dir, frame)
    if set_npc_facing then
        set_npc_facing(npc_id, dir)
    end
    npc_frame(npc_id, frame)
    wait(STEP)
end

function activity_dance(npc_id)
    debug_npc(npc_id, "dancing")
    npc_frame(npc_id, FRAME_STAND)

    local cx, cy, cz = get_npc_position(npc_id)
    if not cx then
        while true do
            coroutine.yield()
        end
        return
    end

    local dist = 4

    while true do
        -- Pick a tile in the area and walk there.
        local dest_x = math.floor(cx) - dist + math.random(0, 2 * dist - 1)
        local dest_z = math.floor(cz) - dist + math.random(0, 2 * dist - 1)
        local nx, _, nz = get_npc_position(npc_id)
        local dir = direction_to(math.floor(nx or cx), math.floor(nz or cz), dest_x, dest_z)
        if not (same_building and not same_building(cx, cz, dest_x + 0.5, dest_z + 0.5)) then
            walk_to_pos(npc_id, dest_x + 0.5, cy, dest_z + 0.5, 1.0)
        end

        local routine = math.random(0, 4)
        if routine <= 2 then
            -- Spin in place: six frames, turning a quarter each time.
            local base = ({ FRAME_STAND, FRAME_UP, FRAME_OUT })[routine + 1]
            for i = 0, 4 do
                show(npc_id, (dir + 2 * i) % 8, base)
            end
            show(npc_id, (dir + 8) % 8, FRAME_STAND)
        elseif routine == 3 then
            -- Flap the arms 5, 9, 13 or 17 frames, ending standing.
            local count = 5 + 4 * math.random(0, 3)
            for i = 1, count - 1 do
                show(npc_id, dir, (i % 2 == 1) and FRAME_UP or FRAME_OUT)
            end
            show(npc_id, dir, FRAME_STAND)
        else
            -- Punch: ready, raise, reach, strike, ready.
            local swing = { FRAME_READY, FRAME_RAISE1, FRAME_REACH1, FRAME_STRIKE1, FRAME_READY }
            for i = 1, #swing do
                show(npc_id, dir, swing[i])
            end
            npc_frame(npc_id, FRAME_STAND)
        end

        -- Exult: start again in half a second.
        wait(0.5)
        coroutine.yield()
    end
end
