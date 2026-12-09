-- Activity 28: Preach
-- Port of Exult's Preach_schedule (schedule.cc). The preacher (Batlin at the
-- Britain Fellowship hall) stands at the podium (shape 697) and exhorts the
-- members sitting in the hall; now and then he walks over to one of them, or
-- kneels before the Fellowship icon (shape 724).
-- Lines are the original's (TEXT.FLX 0x403-0x40F).

local PODIUM_SHAPE = 697
local ICON_SHAPE = 724

-- TEXT.FLX 0x403-0x407: preaching from the podium.
local PREACH_LINES = {
    "Strive for unity!",
    "Trust thy brother!",
    "Worthiness precedes reward!",
    "Heed thine inner voice!",
    "You are all individuals!",
}
-- TEXT.FLX 0x408-0x40B: to a member he has walked over to.
local PREACH_VISIT_LINES = {
    "Say it with me, brother!",
    "Art thou with us, brother?",
    "Let me shake thine hand!",
    "Thou must believe!",
}
-- TEXT.FLX 0x40C-0x40F: the congregation's answers.
local AMEN_LINES = {
    "I am worthy!",
    "I believe!",
    "Yes!",
    "Yea, verily!",
}

-- Body frames (original numbering): standing, reach, strike, bow, kneel.
local FRAME_STAND = 0
local FRAME_REACH = 8
local FRAME_STRIKE = 9
local FRAME_BOW = 11
local FRAME_KNEEL = 12

-- Exult: where to stand for each podium frame (frame % 4).
local PODIUM_DELTAS = {
    [0] = { -1, 0 },
    [1] = { 1, 0 },
    [2] = { 0, -2 },
    [3] = { 0, 1 },
}

local function say(npc_id, lines)
    local line = lines[math.random(#lines)]
    if bark_npc then
        bark_npc(npc_id, line)
    end
end

-- Exult Find_congregant: a sitting NPC within 16 tiles, not in the party.
local function find_congregant(npc_id)
    local near = find_nearby_npcs(npc_id, 16, 16) or {}
    local members = {}
    for i = 1, #near do
        local id = near[i]
        if not npc_id_in_party(id) then
            members[#members + 1] = id
        end
    end
    if #members == 0 then
        return nil
    end
    return members[math.random(#members)]
end

local function near_tile(npc_id, tx, tz, within)
    local x, _, z = get_npc_position(npc_id)
    if not x then
        return false
    end
    return math.abs(math.floor(x) - tx) <= within and math.abs(math.floor(z) - tz) <= within
end

-- Walk to the podium's preaching spot and face the podium.
-- Returns true when he is there.
local function go_to_podium(npc_id, podium)
    local px, py, pz = object_tile(podium)
    if not px then
        return false
    end
    local d = PODIUM_DELTAS[(get_object_frame(podium) or 0) % 4]
    local tx, tz = px + d[1], pz + d[2]
    if not near_tile(npc_id, tx, tz, 0) then
        walk_to_pos(npc_id, tx + 0.5, py, tz + 0.5, 0.75)
    end
    if not near_tile(npc_id, tx, tz, 1) then
        return false
    end
    face_npc(npc_id, podium)
    npc_frame(npc_id, FRAME_STAND)
    return true
end

-- Raise the staff a few times and call out (Exult 'exhort').
local function exhort(npc_id)
    local choices = { FRAME_STAND, FRAME_REACH, FRAME_STRIKE }
    local count = math.random(1, 7)
    for _ = 1, count - 1 do
        npc_frame(npc_id, choices[math.random(#choices)])
        wait(0.25)
    end
    npc_frame(npc_id, FRAME_STAND)
    say(npc_id, PREACH_LINES)

    -- A member answers from his seat a moment later.
    local member = find_congregant(npc_id)
    if member then
        wait(0.3)
        say(member, AMEN_LINES)
    end
end

-- Walk over to a sitting member and talk to him (Exult 'visit').
local function visit(npc_id)
    local member = find_congregant(npc_id)
    if not member then
        return
    end
    local mx, my, mz = get_npc_position(member)
    if not mx then
        return
    end
    walk_to_pos(npc_id, mx, my, mz, 1.5)
    face_npc(npc_id, member)
    npc_frame(npc_id, FRAME_STAND)
    say(npc_id, PREACH_VISIT_LINES)
    wait(2.0)
end

-- Kneel before the Fellowship icon (Exult 'find_icon' and 'pray').
local function pray(npc_id)
    local icon = find_closest_of_shapes(npc_id, ICON_SHAPE, 24)
    if not icon then
        return
    end
    local ix, iy, iz = object_tile(icon)
    local tx, tz = ix + 2, iz - 1
    walk_to_pos(npc_id, tx + 0.5, iy, tz + 0.5, 0.75)
    if not near_tile(npc_id, tx, tz, 1) then
        return
    end
    face_npc(npc_id, icon)
    npc_frame(npc_id, FRAME_STAND)
    wait(0.1)
    npc_frame(npc_id, FRAME_BOW)
    wait(0.3)
    npc_frame(npc_id, FRAME_KNEEL)
    say(npc_id, { AMEN_LINES[1], AMEN_LINES[2] })
    wait(0.5)
    npc_frame(npc_id, FRAME_BOW)
    wait(0.3)
    npc_frame(npc_id, FRAME_STAND)
    wait(4.0)
end

function activity_preach(npc_id)
    debug_npc(npc_id, "preaching")
    npc_frame(npc_id, FRAME_STAND)

    while true do
        -- Exult find_podium: within 17 tiles, or he takes up loitering.
        local podium = find_closest_of_shapes(npc_id, PODIUM_SHAPE, 17)
        if not podium then
            debug_npc(npc_id, "no podium nearby, loitering")
            set_schedule_type(npc_id, 11)
            return
        end

        if not go_to_podium(npc_id, podium) then
            -- Could not get there; try again later.
            wait(5.0 + math.random() * 5.0)
        else
            -- Exult at_podium: half the time just wait a little; otherwise
            -- pause 2-4 s, then exhort (2/3), visit a member (2/9) or pray
            -- at the icon (1/9).
            local at_podium = true
            while at_podium do
                if math.random(2) == 1 then
                    wait(0.1 + math.random() * 3.0)
                else
                    wait(2.0 + math.random() * 2.0)
                    if math.random(3) ~= 1 then
                        exhort(npc_id)
                    elseif math.random(3) ~= 1 then
                        visit(npc_id)
                        at_podium = false
                    else
                        pray(npc_id)
                        at_podium = false
                    end
                end
                coroutine.yield()
            end
        end
        coroutine.yield()
    end
end
