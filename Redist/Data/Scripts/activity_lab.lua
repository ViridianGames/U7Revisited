-- Activity 21: Lab
-- Port of Exult's Lab_schedule (schedule.cc). Uses the cauldron (995) and
-- lab tables (1003, 1018) within 20 tiles, a book (642) lying on one of those
-- tables and a chair (873, 292) beside one. The NPC moves between them:
-- stirring the cauldron, working at a table, sitting down to read the book.
-- (The old version walked to the nearest shapes 700-702, which were
-- placeholder IDs.)
--
-- Not ported: Exult also sets the cauldron to a random frame when it is
-- stirred, and puts down or takes away a potion (340) at the table.

local CAULDRON_SHAPE = 995
local TABLE_SHAPES = { 1003, 1018 }
local BOOK_SHAPE = 642
local CHAIR_SHAPES = { 873, 292 }

local FRAME_STAND = 0
local FRAME_REACH = 1
local FRAME_BOW = 11

-- Is (x, z) on the object's footprint? U7 positions are the SE corner.
local function on_footprint(object_id, x, z)
    local tx, _, tz = object_tile(object_id)
    local w, _, d = get_object_dimensions(object_id)
    if not tx or not w then
        return false
    end
    w = math.max(1, math.floor(w))
    d = math.max(1, math.floor(d))
    return x <= tx and x > tx - w and z <= tz and z > tz - d
end

local function closest_to(object_id, shapes, dist)
    local best, best_d = nil, 1e9
    for s = 1, #shapes do
        local found = find_nearby(object_id, shapes[s], dist, 0) or {}
        for i = 1, #found do
            local d = get_distance(object_id, found[i])
            if d and d < best_d then
                best, best_d = found[i], d
            end
        end
    end
    return best
end

-- Exult Lab_schedule::init.
local function find_lab(npc_id)
    local lab = { tables = {} }
    lab.cauldron = find_closest_of_shapes(npc_id, CAULDRON_SHAPE, 20)
    local npc_obj = get_npc_object_id(npc_id)
    if not npc_obj or npc_obj < 0 then
        return lab
    end
    for s = 1, #TABLE_SHAPES do
        local found = find_nearby(npc_obj, TABLE_SHAPES[s], 20, 0) or {}
        for i = 1, #found do
            lab.tables[#lab.tables + 1] = found[i]
        end
    end
    for i = 1, #lab.tables do
        local table_id = lab.tables[i]
        if not lab.book then
            local book = closest_to(table_id, { BOOK_SHAPE }, 4)
            if book then
                local bx, _, bz = object_tile(book)
                if bx and on_footprint(table_id, bx, bz) then
                    lab.book = book
                end
            end
        end
        if not lab.chair then
            lab.chair = closest_to(table_id, CHAIR_SHAPES, 4)
        end
        if lab.book and lab.chair then
            break
        end
    end
    return lab
end

local function use_cauldron(npc_id, cauldron)
    face_npc(npc_id, cauldron)
    npc_frame(npc_id, FRAME_BOW)
    wait(0.5 + math.random() * 1.0)
    npc_frame(npc_id, FRAME_STAND)
end

local function sit_and_read(npc_id, lab)
    local chair = lab.chair
    if not chair then
        return
    end
    walk_to_object(npc_id, chair, 1.25)
    if (distance_to(npc_id, chair) or 99) > 1.6 then
        return
    end
    sit_down(npc_id, chair)

    -- Exult read_book: open the book if it is within 4 tiles, read 1-5 s,
    -- close it and stand up.
    local book = lab.book
    local reading = book and (distance_to(npc_id, book) or 99) <= 4
    if reading then
        local f = get_object_frame(book) or 0
        set_object_frame(book, f - f % 3)
        wait(1.0 + math.random(0, 4))
        f = get_object_frame(book) or 0
        set_object_frame(book, f - f % 3 + 1)
    else
        wait(0.1)
    end
    npc_frame(npc_id, FRAME_STAND)
end

local function work_at_table(npc_id, lab)
    if #lab.tables == 0 then
        return
    end
    local table_id = lab.tables[math.random(#lab.tables)]
    walk_to_object(npc_id, table_id, 1.25)
    if (distance_to(npc_id, table_id) or 99) > 2.5 then
        return
    end
    face_npc(npc_id, table_id)
    -- Reach out a hand, then stand.
    npc_frame(npc_id, FRAME_REACH)
    wait(0.25)
    npc_frame(npc_id, FRAME_STAND)
end

function activity_lab(npc_id)
    debug_npc(npc_id, "working in lab")
    npc_frame(npc_id, FRAME_STAND)

    local lab = find_lab(npc_id)

    while true do
        if not lab.cauldron then
            -- Exult: look again a little later.
            wait(6.0)
            lab = find_lab(npc_id)
        else
            -- Exult start: sit 1/5, cauldron 2/5, table 2/5.
            local r = math.random(0, 4)
            if r == 0 then
                sit_and_read(npc_id, lab)
            elseif r <= 2 then
                walk_to_object(npc_id, lab.cauldron, 1.5)
                if (distance_to(npc_id, lab.cauldron) or 99) <= 2.5 then
                    -- After stirring: again 1/5, sit 2/5, table 2/5.
                    repeat
                        use_cauldron(npc_id, lab.cauldron)
                        r = math.random(0, 4)
                    until r ~= 0
                    if r <= 2 then
                        sit_and_read(npc_id, lab)
                    else
                        work_at_table(npc_id, lab)
                    end
                end
            else
                work_at_table(npc_id, lab)
            end
            wait(0.1)
        end
        coroutine.yield()
    end
end
