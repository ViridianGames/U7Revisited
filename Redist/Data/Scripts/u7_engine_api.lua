---@meta u7_engine_api
--[[
  U7Revisited Engine API Type Definitions

  This file provides type definitions and documentation for U7Revisited's C++ engine functions.
  It is used by the Lua Language Server (LuaLS) VSCode extension for IntelliSense/hover documentation.

  This file is NOT loaded by the game engine - it's purely for IDE support.
  The @meta annotation tells LuaLS this is a definition-only file.

  Documentation Status:
  - ✓ Documented: Function purpose and parameters are known
  - ⚠ Partially Known: Some information available, needs verification
  - ❓ Unknown: Function exists but purpose/parameters unclear

  Add documentation as you discover what functions do!
]]

-- ============================================================================
-- CONVERSATION SYSTEM
-- ============================================================================

---Switches the currently speaking NPC in a conversation
---@param npc_id integer The NPC ID to switch to
---@param frame? integer The frame/portrait to display (defaults to 0 if not provided)
function switch_talk_to(npc_id, frame) end

---Shows a second speaker in the conversation
---@param npc_id integer The NPC ID
---@param frame integer The frame/portrait to display
---@param dialogue string The dialogue text
function second_speaker(npc_id, frame, dialogue) end

---Hides an NPC from the conversation display
---@param npc_id integer The NPC ID to hide
function hide_npc(npc_id) end

---Adds dialogue text to the current conversation
---@param text string The dialogue text to display
function add_dialogue(text) end

---Adds one or more answer options to the conversation system
---@param answer string|table Either a single answer string, or a table of answer strings
---@usage add_answer("Single answer") or add_answer({"Answer 1", "Answer 2", "Answer 3"})
function add_answer(answer) end

---Starts a conversation (pushes conversation state)
function start_conversation() end

---Ends a conversation (pops conversation state, closes UI)
function end_conversation() end

---Immediately terminates the current script execution
---Useful for early exit conditions (e.g., if player doesn't have required item)
function abort() end

---Removes one or more answer options from the conversation system
---@param answer string|table Either a single answer string, or a table of answer strings to remove
---@usage remove_answer("Single answer") or remove_answer({"Answer 1", "Answer 2"})
function remove_answer(answer) end

---Saves the current answer list (for later restoration)
function save_answers() end

---Restores a previously saved answer list
function restore_answers() end

---Gets the player's selected answer
---@return string answer The selected answer text
function get_answer() end

---Compares player's answer with a string (case-insensitive)
---Convenience function equivalent to: get_answer() == str
---Can be called multiple times to check different keywords without re-prompting the user
---@param str string The string to compare against
---@return boolean matches True if the player's answer matches the string
---@usage if cmps("job") then ... elseif cmps("name") then ... end
function cmps(str) end

---Clears all current answer options
function clear_answers() end

---Gets a purchase option selection from the player
---Displays a menu with purchase options and returns the selected index.
---NOTE: The C++ implementation reverses the order of answers (except the first element which is the prompt),
---so the returned index will be reversed relative to how options appear in the input table.
---@param options table A table where [1] is the prompt string and [2]...[n] are the option strings
---@return integer option The selected option index (0-based, where 0 typically means the last option/cancel)
function get_purchase_option(options) end

---Handles purchasing an object
---Checks the party's gold, then gives the items to whoever in the party can carry
---them (Avatar first, as the original's shops do) and takes the gold for what was carried.
---@param shape integer The object shape ID to purchase
---@param frame integer The object frame number
---@param cost_per integer The price of one purchase in gold
---@param amount integer The number of purchases
---@param per_unit? integer Items in one purchase (default 1; 12 for a dozen arrows)
---@return integer result 0=aborted (amount was 0), 1=success, 2=too heavy, 3=can't afford
---@return table? takers On success, the party members (objects) who took some
function purchase_object(shape, frame, cost_per, amount, per_unit) end

---Checks if a conversation is currently running
---@return boolean running True if conversation is active
function is_conversation_running() end

-- ============================================================================
-- USER INPUT / DIALOGUE
-- ============================================================================

---Asks the player a yes/no question
---@param question? string Optional question to ask (defaults to empty string)
---@return boolean answer True if player selected "Yes", false if "No"
function ask_yes_no(question) end

---Presents "Yes" and "No" options without a question prompt (alias for ask_yes_no with no parameter)
---Use this when the question was already asked in previous dialog
---@return boolean answer True if player selected "Yes", false if "No"
function select_option() end

---Presents answer choices without a question prompt
---All elements in the table are treated as answer choices
---@param answers string[] Array of answer strings
---@return string choice The selected answer text
---@usage ask_answer({"lead", "blackrock", "gold"})
function ask_answer(answers) end

---Presents multiple choice options to the player
---@param options string[] Array where first element is the question, remaining are choices
---@return string choice The selected choice text
function ask_multiple_choice(options) end

---Asks the player to input a number using a slider interface
---@param prompt string Optional dialog text to display (can be empty string or 0)
---@param min integer Minimum value for the slider
---@param max integer Maximum value for the slider
---@param step integer How much one click on an arrow changes it
---@param start integer|nil The value it starts at (default 0)
---@return integer number The number selected by the player
---@usage ask_number("", 0, 12, 1, 8) -- slider from 0 to 12 by ones, starting at 8
function ask_number(prompt, min, max, step, start) end

---Opens a modal for selecting an object
---@return integer object_id The selected object ID
function object_select_modal() end

-- ============================================================================
-- GAME STATE & FLAGS
-- ============================================================================

---Gets a game flag value
---@param flag_id integer The flag ID to check
---@return boolean value The flag's current value
function get_flag(flag_id) end

---Sets a game flag value
---@param flag_id integer The flag ID to set
---@param value boolean The value to set
function set_flag(flag_id, value) end

-- ============================================================================
-- INVENTORY & OBJECTS
-- ============================================================================

---Generates a random number in the range [min, max] (inclusive)
---Note: Lua also has math.random() which works differently
---@param min integer Minimum value (inclusive)
---@param max integer Maximum value (inclusive)
---@return integer result Random number from min to max
function random(min, max) end

---Alias for random() - Generates a random number in the range [min, max] (inclusive)
---Arguments can be provided in either order (min, max) or (max, min)
---@param min integer Minimum value (inclusive)
---@param max integer Maximum value (inclusive)
---@return integer result Random number from min to max
function random2(min, max) end

---Finds objects near a reference object (Exult intrinsic 0x35)
---Searches for objects within a radius of the reference object
---@param objectref integer The reference object to search near
---@param shape integer Shape ID to find (0 for any shape)
---@param distance integer Search radius in tiles
---@param mask integer Filter mask (typically 0, may be used for quality/frame filtering)
---@return integer|nil objectref The found object reference, or nil if not found
---@usage find_nearby(objectref, 176, 4, 0) -- Find shape 176 within 4 tiles
---[Exult 0x0035] Find nearby objects.
--- Exult order: (objectref, shape, distance, mask)
--- Decompiler reversed (common): (mask, distance, shape, objectref)
--- shape 0 / 359 / -359 = any. Avatar ref: -356.
--- mask, with any shape: 4 = creatures only, 8 = living creatures only.
--- In reversed order, any shape with a mask other than 0 is misread as Exult
--- order; use Exult order for those.
---@param a integer objectref-or-mask
---@param b integer shape-or-distance
---@param c integer distance-or-shape
---@param d integer mask-or-objectref
---@return integer[] object_ids 1-based array (may be empty)
function find_nearby(a, b, c, d) end

---Checks if an NPC has an item of the given shape in inventory
---@param npc_id integer The NPC to check
---@param shape integer The object shape/type to look for
---@param frame? integer Optional frame (-1 / omit for any; default 0 in engine)
---@param quality? integer Optional quality (-1 / omit for any)
---@return boolean found True if a matching item is in the NPC's inventory
function is_object_in_npc_inventory(npc_id, shape, frame, quality) end

---Checks if any party member (including Avatar) has an item of the given shape
---@param shape integer The object shape/type to look for (e.g. 649 = silver serpent venom)
---@param frame? integer Optional frame (-1, 359, or omit = any)
---@param quality? integer Optional quality (-1, 359, or omit = any)
---@param min_quantity? integer Minimum total quantity required (default 1)
---@return boolean found True if the party carries at least min_quantity matching items
function is_object_in_party_inventory(shape, frame, quality, min_quantity) end

---Checks if an object is in a container
---@param object_id integer The object to check for
---@param container_id integer The container to check
---@return boolean found True if object is in container
function is_object_in_container(object_id, container_id) end

---Checks if the party has an object of the given type
---@param shape integer The object shape/type to check for
---@return boolean found True if party has object of this type
function has_object_of_type(shape) end

---Adds an object to a container
---@param object_id integer The object to add
---@param container_id integer The container to add to
---@return boolean success True if object was added
function add_object_to_container(object_id, container_id) end

---Adds an object to an NPC's inventory
---@param object_id integer The object to add
---@param npc_id integer The NPC to add to
---@return boolean success True if object was added
function add_object_to_npc_inventory(object_id, npc_id) end

-- ============================================================================
-- OBJECT PROPERTIES
-- ============================================================================

---Gets an object's shape ID
---@param object_id integer The object to query
---@return integer shape The object's shape ID
function get_object_shape(object_id) end

---Sets an object's shape ID
---@param object_id integer The object to modify
---@param shape integer The new shape ID
function set_object_shape(object_id, shape) end

---Gets an object's frame number
---@param object_id integer The object to query
---@return integer frame The object's frame number
function get_object_frame(object_id) end

---Sets an object's frame number
---@param object_id integer The object to modify
---@param frame integer The new frame number
function set_object_frame(object_id, frame) end

---Gets an object's quality value
---@param object_id integer The object to query
---@return integer quality The object's quality value
function get_object_quality(object_id) end

---Sets an object's quality value
---@param object_id integer The object to modify
---@param quality integer The new quality value
function set_object_quality(object_id, quality) end

---Gets an object's position
---@param object_id integer The object to query
---@return table position Position array {x, y, z}
function get_object_position(object_id) end

---Sets an object's position
---@param object_id integer The object to modify
---@param x integer X coordinate
---@param y integer Y coordinate
---@param z integer Z coordinate
function set_object_position(object_id, x, y, z) end

---Sets an object's visibility
---@param object_id integer The object to modify
---@param visible boolean Whether the object should be visible
function set_object_visibility(object_id, visible) end

---Spawns a new object
---@param shape integer The shape ID of the object to spawn
---@param frame integer The frame of the object
---@param x integer X coordinate
---@param y integer Y coordinate
---@param z integer Z coordinate
---@return integer object_id The ID of the spawned object
function spawn_object(shape, frame, x, y, z) end

---Destroys an object
---@param object_id integer The object to destroy
function destroy_object(object_id) end

---Destroys an object silently (without effects/sounds)
---Currently behaves the same as destroy_object()
---@param object_id integer The object to destroy
function destroy_object_silent(object_id) end

---Consumes an object (typically food), applying its effects and destroying it
---Used primarily by food items to apply nutrition/healing and remove the consumed item from the world
---@param event_type integer The consumption event type (91 = eating)
---@param quantity integer The amount/value (e.g., nutrition points from food)
---@param object_id integer The object to consume
---@param eater_id integer The NPC ID of the character consuming the object
function consume_object(event_type, quantity, object_id, eater_id) end

-- ============================================================================
-- NPC PROPERTIES
-- ============================================================================

---Gets an NPC property value
---@param npc_id integer The NPC to query
---@param property_id integer The property ID (0=strength, 1=dexterity, 2=intelligence, 3=health, 4=combat, 5=mana, 6=magic, 7=training, 8=exp, 9=food_level, 10=sex_flag)
---@return integer value The property value
function get_npc_property(npc_id, property_id) end

---Sets an NPC property value
---@param npc_id integer The NPC to modify
---@param property_id integer The property ID (0=strength, 1=dexterity, 2=intelligence, 3=health, 4=combat, 5=mana, 6=magic, 7=training, 8=exp, 9=food_level, 10=sex_flag)
---@param value integer The new value
function set_npc_property(npc_id, property_id, value) end

---Gets an NPC's current position
---@param npc_id integer The NPC to query
---@return number x X coordinate
---@return number y Y coordinate
---@return number z Z coordinate
function get_npc_position(npc_id) end

---Sets an NPC's position
---@param npc_id integer The NPC to move
---@param x integer X coordinate
---@param y integer Y coordinate
---@param z integer Z coordinate
function set_npc_pos(npc_id, x, y, z) end

---Sets an NPC's destination (pathfinding)
---@param npc_id integer The NPC to command
---@param x integer Target X coordinate
---@param y integer Target Y coordinate
---@param z integer Target Z coordinate
function set_npc_dest(npc_id, x, y, z) end

---Low-level: Request pathfinding (step 1 of 3)
---@param npc_id integer The NPC to move
---@param x number Target X coordinate
---@param y number Target Y coordinate
---@param z number Target Z coordinate
---@return integer request_id Request ID for tracking
function request_pathfind(npc_id, x, y, z) end

---Low-level: Check if pathfinding is ready (step 2 of 3, consumes result)
---@param request_id integer Request ID from request_pathfind
---@return boolean ready True if path is computed
function is_path_ready(request_id) end

---Low-level: Start following computed path (step 3 of 3)
---@param npc_id integer The NPC to start moving
function start_following_path(npc_id) end

---Walks an NPC to a world position and waits until within arrive_dist (XZ).
---Bails out if the NPC is not moving and not getting closer (failed/stuck path),
---so activity scripts cannot hang forever after a bad pathfind.
---@param npc_id integer The NPC to move
---@param x number Target X
---@param y number Target Y
---@param z number Target Z
---@param arrive_dist number|nil Stop distance (default 1.5)
function walk_to_pos(npc_id, x, y, z, arrive_dist)
    arrive_dist = arrive_dist or 1.5
    local request_id = request_pathfind(npc_id, x, y, z)
    while not is_path_ready(request_id) do
        coroutine.yield()
    end
    start_following_path(npc_id)

    local idle_frames = 0
    local best_dist_sq = nil
    while true do
        local ax, ay, az = get_npc_position(npc_id)
        if not ax then
            break
        end
        local dx = ax - x
        local dz = az - z
        local dist_sq = dx * dx + dz * dz
        if dist_sq <= (arrive_dist * arrive_dist) then
            break
        end
        -- wait_move_end is true when waypoints are empty (arrived OR path failed).
        if wait_move_end and wait_move_end(npc_id) then
            break
        end
        if best_dist_sq == nil or dist_sq < best_dist_sq - 0.01 then
            best_dist_sq = dist_sq
            idle_frames = 0
        else
            idle_frames = idle_frames + 1
        end
        local moving = is_npc_moving and is_npc_moving(npc_id)
        if (not moving) and idle_frames > 45 then
            break -- stuck / no path progress
        end
        if idle_frames > 600 then
            break -- hard timeout (~10s at 60fps resume)
        end
        coroutine.yield()
    end
end

---Walks an NPC beside an object (stand just outside its footprint), not on top of it.
---@param npc_id integer The NPC to move
---@param object_id integer The target object ID
---@param arrive_dist number|nil Stop distance once near the approach spot (default 1.25)
---@return boolean ok
function walk_beside_object(npc_id, object_id, arrive_dist)
    arrive_dist = arrive_dist or 1.25
    if not object_id then
        return false
    end
    local sx, sy, sz = find_approach_spot(npc_id, object_id, 2)
    if sx then
        walk_to_pos(npc_id, sx, sy, sz, arrive_dist)
        return true
    end
    local obj_pos = get_object_position(object_id)
    if not obj_pos then
        return false
    end
    -- Fallback: path toward the object but stop farther away.
    walk_to_pos(npc_id, obj_pos.x, obj_pos.y, obj_pos.z, math.max(arrive_dist, 2.0))
    return true
end

---Walks an NPC to interact with an object (stands beside it, not on it).
---@param npc_id integer The NPC to move
---@param object_id integer The target object ID
---@param arrive_dist number|nil optional
---@return boolean|nil ok
function walk_to_object(npc_id, object_id, arrive_dist)
    return walk_beside_object(npc_id, object_id, arrive_dist)
end

---Walks an NPC to a position using A* pathfinding (avoids obstacles)
---Waits until movement finishes (or arrive_dist reached via walk_to_pos).
---@param npc_id integer The NPC to move
---@param x number Target X coordinate
---@param y number Target Y coordinate
---@param z number Target Z coordinate
function walk_to_position(npc_id, x, y, z)
    walk_to_pos(npc_id, x, y, z, 1.5)
end

---Find a walkable stand tile just outside an object's footprint.
---@param npc_id integer NPC who will stand there (walkability uses their agent)
---@param object_id integer Target object
---@param ring integer|nil Max chebyshev ring outside footprint (default 2)
---@return number|nil x
---@return number|nil y
---@return number|nil z
function find_approach_spot(npc_id, object_id, ring) end

---Checks if an NPC is currently moving/walking
---Use this to wait for an NPC to reach their destination after calling walk_to_position()
---@param npc_id integer The NPC to check
---@return boolean is_moving True if the NPC is currently in motion
---@usage walk_to_position(npc_id, x, y, z) while is_npc_moving(npc_id) do coroutine.yield() end
function is_npc_moving(npc_id) end

---[Exult 0x0086] Waits until NPC finishes moving (yields until movement complete)
---Properly handles pathfinding completion by checking both m_isMoving and m_pathWaypoints
---@param npc_id integer The NPC to wait for
---@usage walk_to_position(npc_id, x, y, z) wait_move_end(npc_id)
function wait_move_end(npc_id) end

---Finds the nearest bed to an NPC
---@param npc_id integer The NPC to search from
---@return integer|nil object_id The object ID of the nearest bed, or nil if none found
function find_nearest_bed(npc_id) end

---Puts an NPC to bed: onto the bed, lying along it with the head on the pillow
---(Exult Sleep_schedule). Stops pathing and sets the sleep frame; on waking the
---NPC steps back to where it stood.
---@param npc_id integer The NPC
---@param bed_id integer A bed or gargoyle futon (shapes 696, 1011, 363, 312)
---@return boolean lying False if somebody else is in the bed
function lie_down(npc_id, bed_id) end

---Finds the nearest chair to an NPC
---@param npc_id integer The NPC to search from
---@return integer|nil object_id The object ID of the nearest chair, or nil if none found
function find_nearest_chair(npc_id) end

---Finds the nearest object matching any of the specified shape IDs
---@param npc_id integer The NPC to search from
---@param shape_ids table Array of shape IDs to search for (e.g., {696, 1011})
---@return integer|nil object_id The object ID of the nearest matching object, or nil if none found
function find_nearest_shape(npc_id, shape_ids) end

---Find NPCs near another NPC (Chebyshev, same floor). Optional activity filter.
---Used by Waiter_schedule-style scripts (e.g. customers on Eat at Inn).
---@param npc_id integer Reference NPC
---@param distance integer Max tile distance
---@param activity? integer If set, only NPCs whose current schedule activity matches
---@return integer[] npc_ids 1-based array (may be empty)
function find_nearby_npcs(npc_id, distance, activity) end

---Object footprint dimensions from ObjectData (world units).
---@param object_id integer
---@return number|nil width
---@return number|nil height
---@return number|nil depth
function get_object_dimensions(object_id) end

---Finds a random walkable position within radius of an NPC
---Ensures the position is both walkable and pathfinding can reach it
---@param npc_id integer The NPC to search from
---@param radius number The search radius in tiles
---@return number|nil x X coordinate, or nil if no valid position found
---@return number|nil y Y coordinate
---@return number|nil z Z coordinate
function find_random_walkable(npc_id, radius) end

---Calculates the distance between an NPC and an object
---@param npc_id integer The NPC to measure from
---@param object_id integer The target object ID
---@return number distance The distance in tiles
function distance_to(npc_id, object_id) end

---BROKEN: Checks if an NPC is currently sitting (frameY == 26)
---@param npc_id integer The NPC to check
---@return boolean is_sitting True if the NPC is in sitting animation
function is_sitting(npc_id) end

---BROKEN: Checks if an NPC frame is (NOT a standard sleeping frame!)
---@param npc_id integer The NPC to check
---@return boolean is_sleeping True if the NPC is in sleeping animation
function is_sleeping(npc_id) end

---Sets an NPC's visibility
---@param npc_id integer The NPC to modify
---@param visible boolean Whether the NPC should be visible
function set_npc_visibility(npc_id, visible) end

---Starts an NPC's schedule
---@param npc_id integer The NPC to start schedule for
function start_npc_schedule(npc_id) end

---Stops an NPC's schedule
---@param npc_id integer The NPC to stop schedule for
function stop_npc_schedule(npc_id) end

-- ============================================================================
-- PARTY MANAGEMENT
-- ============================================================================

---Gets a party member by index
---@param index integer The party member index (-1 for Avatar, -2 for companion slot 1, etc.)
---@return integer npc_id The NPC ID of the party member
function get_party_member(index) end

---Gets all party member names
---@return string[] names Array of party member names
function get_party_members() end

---Checks if an NPC ID is in the party
---@param npc_id integer The NPC ID to check
---@return boolean in_party True if NPC is in party
function npc_id_in_party(npc_id) end

---Checks if an NPC name is in the party
---@param name string The NPC name to check
---@return boolean in_party True if NPC is in party
function npc_name_in_party(name) end

---Adds an NPC to the party
---@param npc_id integer The NPC to add
---@return boolean success True if NPC was added
function add_to_party(npc_id) end

---Removes an NPC from the party
---@param npc_id integer The NPC to remove
---@return boolean success True if NPC was removed
function remove_from_party(npc_id) end

---Resolve NPC id → world object id (itemref). Despite the name, decompiled BG scripts
---use this as a ref getter (bark, execute_usecode_array, find_nearest, containers).
---Accepts usecode sentinels: -356/356 = Avatar (NPC 0); -N = NPC N.
---@param npc_id integer NPC id or ±usecode ref
---@return integer|nil object_id World object id, or nil if unknown
function get_npc_name(npc_id) end

---Gets an NPC's ID from their name
---@param name string The NPC name
---@return integer npc_id The NPC's ID
function get_npc_id_from_name(name) end

---Presents a list of party members for selection
---@return integer npc_id The selected party member's ID
function select_party_member_by_name() end

---Writes a spell into a spellbook (shape 761). Spells are numbered 0-71:
---Linear 0-7, then eight per circle up to the Eighth circle (64-71).
---@param spell integer The spell number
---@param unused integer Always 0 in the original usecode
---@param spellbook integer The spellbook object
---@return boolean added False if the book already had the spell
function add_spell(spell, unused, spellbook) end

---Gets the party's total gold: every gold coin (shape 644) the party carries, bags included.
---There is no separate gold counter; this always matches count_objects(-357, 644, -359, -359).
---@return integer gold The amount of gold
function get_party_gold() end

---Removes gold coins from the party, Avatar first. All-or-nothing: if the party
---has less than `amount`, nothing is taken.
---@param amount integer The amount of gold to remove
---@return boolean success True if gold was removed (party had enough)
function remove_party_gold(amount) end

---Gets an NPC's training points
---@param npc_id integer The NPC to query
---@return integer points The training points
function get_npc_training_points(npc_id) end

---Gets a training level for a specific skill
---@param npc_id integer The NPC to query (0 = Avatar/player)
---@param skill integer The skill type: 0=Strength, 1=Dexterity, 2=Intelligence, 4=Combat, 6=Magic
---@return integer level The training level for that skill
function get_training_level(npc_id, skill) end

---Sets a training level for a specific skill
---@param npc_id integer The NPC to modify (0 = Avatar/player)
---@param skill integer The skill type: 0=Strength, 1=Dexterity, 2=Intelligence, 4=Combat, 6=Magic
---@param value integer The new training level value
function set_training_level(npc_id, skill, value) end

---Increases an NPC's combat level
---@param npc_id integer The NPC to level up
function increase_npc_combat_level(npc_id) end

-- ============================================================================
-- PLAYER / AVATAR
-- ============================================================================

---Gets the player's name
---@return string name The player's name
function get_player_name() end

---Checks if the player/Avatar is female
---@return boolean is_female True if player is female
function is_player_female() end

---Gets the appropriate "Lord" or "Lady" title for the player
---@return string title "Lord" or "Lady" based on player gender
function get_lord_or_lady() end

---Gets the appropriate "him" or "her" pronoun for the player
---@return string pronoun "him" or "her" based on player gender
function get_him_or_her() end

---Checks if the player is wearing the Fellowship medallion
---@return boolean wearing True if wearing the medallion
function is_player_wearing_fellowship_medallion() end

-- ============================================================================
-- TIME & WORLD
-- ============================================================================

---Gets the current game hour (0-23)
---@return integer hour The current hour
function get_time_hour() end

---Gets the current game minute (0-59)
---@return integer minute The current minute
function get_time_minute() end

---Gets the current game hour (0-23) - Working version
---@return integer hour The current hour
function get_current_hour() end

---Gets the current game minute (0-59) - Working version
---@return integer minute The current minute
function get_current_minute() end

---Gets the current schedule time period
---@return integer schedule The schedule period ID
function get_schedule_time() end

---Gets the current schedule for an NPC
---@param npc_id integer The NPC to query
---@return integer schedule The schedule ID
function get_schedule(npc_id) end

---Gets the current schedule/activity type for an NPC by name
---Returns activity codes like: 7=shop open, 14=sleeping, etc.
---@param npc_name string The NPC name to query (e.g., "Greg", "Iolo")
---@return integer schedule_type The current activity/schedule type (-1 if NPC not found)
function get_schedule_type(npc_name) end

---Plays a music track
---⚠ Currently a stub (not fully implemented)
---@param track integer The music track number to play
---@param loop integer Loop behavior (0=play once, 255=loop forever, other values TBD)
function play_music(track, loop) end

---Plays a short instrument clip from Audio/Music/NNbg.ogg (one-shot; ducks BGM while playing)
---Double-click the same object again while playing to stop (toggle).
---Multiple instruments may play at once (different objects); double-click toggles off this object only.
---Stops when out of max_range or clip ends; spawns looping note sprites (sprite 24) automatically.
---@param object_id integer Object that owns this playback
---@param track integer Track number matching the bg file (e.g. 59 -> 59bg.ogg)
---@param max_range number? Max hear distance in tiles (default from engine.cfg)
---@return boolean true if playback started, false if stopped or failed
function play_instrument(object_id, track, max_range) end

---Stops instrument playback for this object if it is the one playing
---@param object_id integer Object ID
---@return boolean true if playback was stopped
function stop_instrument(object_id) end

---Starts a looping ambient SFX tied to this object (restarts when clip ends)
---@param object_id integer Object ID
---@param sound_id integer SFX bank index (e.g. 48 = pool water)
---@param max_range number? Max hear distance in tiles (default from engine.cfg; use -1 for default)
---@param stop_when_not_visible boolean? If true, stops when object leaves the visible set or is destroyed
function play_looping_sound_effect(object_id, sound_id, max_range, stop_when_not_visible) end

---Stops looping ambient SFX for this object
---@param object_id integer Object ID
function stop_looping_sound_effect(object_id) end

-- ============================================================================
-- UI / DISPLAY
-- ============================================================================

---Opens a book/scroll/sign/plaque interface with text
---Note: A "book" encompasses scripts, plaques, signs, and gravestones as well
---@param book_type integer The type of book/display (determines visual style)
---@param text_lines string[] Array of text lines to display in the book
---@usage open_book(1, {"Page 1 text", "Page 2 text"})
function open_book(book_type, text_lines) end

---Displays a bark (short message above character/object)
---@param object_id integer The object/NPC to display the bark from
---@param text string The bark text
function bark(object_id, text) end

---Displays a bark from a specific NPC
---@param npc_id integer The NPC to bark from
---@param text string The bark text
function bark_npc(npc_id, text) end

---Blocks player input
function block_input() end

---Resumes player input (unblocks)
function resume_input() end

---Sets the game pause state
---@param paused boolean Whether to pause the game
function set_pause(paused) end

---Pauses script execution for the specified duration
---@param seconds number Duration to wait in seconds
function wait(seconds) end

---Waits for a specified number of in-game minutes (scaled by time speed)
---Use this in NPC activity scripts to wait based on game time rather than real time
---The actual wait time in real seconds will be: game_minutes * g_secsPerMinute
---@param game_minutes number Number of in-game minutes to wait
---@usage npc_wait(5)  -- Wait for 5 game minutes (10-25 real seconds depending on time speed)
function npc_wait(game_minutes) end

---The calling script takes the game over until it ends: no player input, no UI,
---third-person view, open windows closed. A finished fade_out stays black until
---fade_in. Everything goes back to normal when the script ends, even on an error.
function start_cutscene() end

---Whether "Auto-eat on rest" is ticked in the options menu.
---@return boolean on
function auto_eat_on_rest() end

---Fades the screen out
---@param duration number Fade duration in seconds
function fade_out(duration) end

---Fades the screen in
---@param duration number Fade duration in seconds
function fade_in(duration) end

---Shows UI elements
function show_ui_elements() end

---Hides UI elements
function hide_ui_elements() end

-- ============================================================================
-- CAMERA
-- ============================================================================

---Sets the camera angle
---@param angle number The camera angle in degrees
function set_camera_angle(angle) end

---Plays an object's model animation for a while, then returns it to rest
---@param object_id integer The object to animate
---@param seconds number How long to play it
function animate_object(object_id, seconds) end

---Instantly jumps the camera to an angle (no interpolation)
---@param angle number The camera angle in degrees
function jump_camera_angle(angle) end

---Pans, zooms and rotates the camera together, easing in and out. Returns at once.
---@param x number World X
---@param z number World Z
---@param zoom number Camera distance, 8 (close) to 80 (far)
---@param angle number The camera angle in degrees
---@param seconds number|nil How long the move takes; 0 or omit jumps there
function camera_fly_to(x, z, zoom, angle, seconds) end

---Moves the camera while swinging it around from its current angle. Returns at once.
---@param x number World X
---@param z number World Z
---@param zoom number Camera distance, 8 (close) to 80 (far)
---@param turn number Degrees to turn: 360 is once all the way round, -360 the other way
---@param seconds number How long the move takes
function camera_orbit(x, z, zoom, turn, seconds) end

---Moves the camera to an NPC, then stays with them until the next camera move
---@param npc_id integer The NPC to follow
---@param zoom number Camera distance, 8 (close) to 80 (far)
---@param angle number The camera angle in degrees
---@param seconds number|nil How long the move takes; 0 or omit jumps there
function camera_follow_npc(npc_id, zoom, angle, seconds) end

---Sets the clock without changing the date
---@param hour integer 0-23
---@param minute integer|nil 0-59
function set_time_of_day(hour, minute) end

---[Usecode 0x0078] Moves the clock (and the date) on at once. NPCs go to where their
---schedules now put them. Brings no hourly healing or hunger for the time skipped.
---@param ticks integer 25 a minute, 1500 an hour
function advance_time(ticks) end

---Sets a firework at the middle of the view; it launches 3 seconds later
---Also set_off_firework(x, z [, fuse_seconds [, color]]): a shell on the ground at a
---world tile. Colors: 0 red, 1 gold, 2 green, 3 blue, 4 purple, 5 white; none = next in turn.
function set_off_firework(...) end

---Release tour: put a hostile monster on the ground. It is removed when the tour ends.
---@param shape integer
---@param x integer
---@param z integer
---@return integer object_id -1 if there is no such monster
function tour_spawn_monster(shape, x, z) end

---Release tour: start a turn-based fight that plays itself. The Avatar casts the
---given spells (numbers in spells.json), one a turn.
---@param ... integer spell numbers
function tour_fight(...) end

---Release tour: light every unlit lamppost, candle, sconce and torch within
---radius tiles of (x, z), as using each one would.
---@param x number
---@param z number
---@param radius number tiles
---@return integer count how many were lit
function tour_light_all(x, z, radius) end

---Release tour: start an original (real-time) fight, already under way. The
---Avatar opens with the spell on the nearest enemy.
---@param spell_id? integer a spell number from spells.json
function tour_fight_original(spell_id) end

---Release tour: end the fight
function tour_stop_fight() end

---Release tour: first person from the Avatar's eyes. Yaw 0 looks east, 90 south;
---pitch in degrees, up positive (81 at most). Off when the tour ends.
---@param on boolean
---@param yaw number|nil
---@param pitch number|nil
function tour_first_person(on, yaw, pitch) end

---Release tour: turn the first-person view smoothly to this look
---@param yaw number degrees
---@param pitch number degrees
---@param seconds number
---@param height? number eye height to rise or fall to (default 3.5, up to 20)
function tour_first_person_look(yaw, pitch, seconds, height) end

---Release tour: get a recorded line of narration ready. Do this before the camera
---moves, as reading the file takes a moment. The lines are freed when the tour ends.
---@param path string wav, ogg or mp3, e.g. "Audio/Trailer/01_intro.wav"
---@return number seconds how long it is, or 0 if there is no such file
function tour_load_voice(path) end

---Release tour: play a line loaded with tour_load_voice, turning the music down
---under it. It returns at once, and cuts off a line still playing.
---@param path string
---@return boolean played
function tour_play_voice(path) end

---Release tour: fade out whatever music is playing, then loop another track.
---A track already playing just plays on. It returns at once.
---@param track integer NN of Audio/Music/NNbg.ogg, or 0 for silence
---@param fade_seconds? number how long the old music takes to fade (default 1)
function tour_music(track, fade_seconds) end

---Release tour: how many enemies are still standing
---@return integer
function tour_enemies_left() end

---Release tour: show the tour's own mouse pointer at (x, y), in interface
---coordinates (640 x 360), or hide it with no arguments. The real mouse does
---nothing to a conversation or the prop backpack while the tour runs.
---@param x? number
---@param y? number
function tour_pointer(x, y) end

---Release tour: glide the pointer to one of the answers on screen ("job"), or,
---with no conversation on, to the prop backpack's Sort button ("sort"). It
---returns at once.
---@param what string
---@param seconds? number how long it takes (default 1)
---@return boolean found false if there is no such thing on screen
function tour_point_at(what, seconds) end

---Release tour: a left click where the pointer is: the next line of a
---conversation, an answer, or the prop backpack's Sort button.
function tour_click() end

---Release tour: leave the conversation on screen, wherever it has got to
function tour_end_talk() end

---Release tour: set a game flag that is put back as it was when the tour ends,
---whatever the scripts do to it meanwhile
---@param flag integer
---@param value boolean
function tour_set_flag(flag, value) end

---Release tour: open a prop backpack on screen at (x, y), in interface
---coordinates. It belongs to nobody, and is gone when closed or when the tour ends.
---@param x number
---@param y number
---@param items integer[][] { shape, frame, x, y } each, x and y inside the pack
function tour_open_pack(x, y, items) end

---Release tour: close the prop backpack
function tour_close_pack() end

---Release tour: get a title ready. Do this while the screen is black, as
---it takes a moment. It goes away by itself when the tour ends.
---@param picture string Image file, shown near the top of the screen
---@param text string Shown at the bottom
function tour_load_title(picture, text) end

---Release tour: fade in the title that tour_load_title got ready
---@param seconds number|nil How long the fade takes (default 1)
function tour_show_title(seconds) end

---Release tour: fade the title out again
---@param seconds number|nil How long the fade takes (default 1)
function tour_hide_title(seconds) end

---Release tour: how many of the spells given to tour_fight the Avatar has yet to
---cast. It drops as each one is begun.
---@return integer
function tour_spells_left() end

---Release tour: cast a spell outside a fight, using mana and reagents.
---tour_cast(npc, spell), tour_cast(npc, spell, target_object_id) or tour_cast(npc, spell, x, z)
---@param npc_id integer
---@param spell_id integer Number in spells.json
function tour_cast(npc_id, spell_id, ...) end

---Takes the roof and upper floors off the building over a tile, wherever the Avatar is
---@param x number World X
---@param z number World Z
---@param floor_y number|nil Height of the floor to look at; 0 or omit for the ground floor
---@return boolean opened False if no building stands there
function open_roof(x, z, floor_y) end

---Puts a building's roof back
---@param x number World X
---@param z number World Z
---@return boolean closed False if that building wasn't open
function close_roof(x, z) end

---Puts every open roof back
function close_all_roofs() end

---Sets the camera destination angle (for smooth panning)
---@param angle number The target camera angle in degrees
function set_camera_destination_angle(angle)end
    

-- ============================================================================
-- ANIMATION
-- ============================================================================

---Sets an NPC's frame (for changing appearance - standing, sitting, lying down, etc.)
---@param npc_id integer The NPC to modify
---@param frame integer The frame number (0=standing, 29=lying down, etc.)
function npc_frame(npc_id, frame) end

---Sets a model's animation frame
---@param object_id integer The object to modify
---@param anim string The animation name
---@param frame integer The animation frame
function set_model_animation_frame(object_id, anim, frame) end

---Plays one clip of an object's model once from its start, at its authored
---speed, then holds its last frame. Frame scripts on the object leave its shape
---frame alone while this runs, and a frame script stepping frames back releases
---the hold (the original's moongate closing). Shapes drawn as sprites return false.
---@param object_id integer The object ID
---@param anim? string Clip name (default "idle")
---@param hold_from? number Seconds into the clip where a held loop starts
---@param hold_to? number Seconds into the clip where the loop goes back to hold_from
---@return boolean started False if the object's model has no such clip
function play_model_animation(object_id, anim, hold_from, hold_to) end

---Ends the hold of play_model_animation; the clip goes on from hold_to to its end.
---@param object_id integer The object ID
function release_model_animation(object_id) end

---True until a play_model_animation clip has reached its last frame (held counts).
---@param object_id integer The object ID
---@return boolean playing
function is_model_animation_playing(object_id) end

-- ============================================================================
-- UTILITY
-- ============================================================================

---Checks if an integer is in an array
---@param value integer The value to search for
---@param array integer[] The array to search in
---@return boolean found True if value is in array
function is_int_in_array(value, array) end

---Checks if a string is in an array
---@param value string The value to search for
---@param array string[] The array to search in
---@return boolean found True if value is in array
function is_string_in_array(value, array) end

---Debug print (outputs to debuglog.txt and stdout)
---@param message string The message to print
function debug_print(message) end

---Debug print for NPC activities (includes game time and NPC name)
---@param npc_id integer The NPC ID
---@param message string The message to print
function debug_npc(npc_id, message)
    local npc_name = get_npc_name(npc_id)
    debug_print(string.format("[%02d:%02d] %s %s", get_time_hour(), get_time_minute(), npc_name, message))
end

---Console log (outputs to in-game console visible to player)
---@param message string The message to display in console
function console_log(message) end

-- ============================================================================
-- EXULT INTRINSICS - SEARCH & FIND FUNCTIONS
-- ============================================================================

---[Exult 0x000E] Finds the nearest object of a given shape within distance
---@param object_id integer Reference object to search from
---@param shape integer Shape ID to search for
---@param distance integer Maximum search radius
---@return integer|nil object_id The nearest matching object, or nil if not found
function find_nearest(object_id, shape, distance) end

---[Exult 0x002A] get_cont_items — items in a container matching filters.
--- Decompiler Lua order (common): (frame, quality, shape, container)
--- Exult order also accepted: (container, shape, quality, frame)
--- Wildcards: -359 / 359 / -1. Container 356=avatar, 357=party.
---@param a integer frame-or-container
---@param b integer quality-or-shape
---@param c integer shape-or-quality
---@param d? integer container-or-frame
---@return integer[]|nil object_ids 1-based array, or nil if none (falsy)
function get_container_objects(a, b, c, d) end

---Alias for get_container_objects (Exult name).
function get_cont_items(a, b, c, d) end

---[Exult 0x0029] Finds first matching object in a container (nil if none).
--- Same Exult/reversed layouts as get_container_objects.
---@return integer|nil object_id The found object, or nil if not found
function find_object(a, b, c, d) end

---[Exult 0x0019] Gets the distance between two objects
---@param obj1 integer First object ID
---@param obj2 integer Second object ID
---@return integer distance Distance in tiles
function get_distance(obj1, obj2) end

---[Exult 0x001A] Finds the direction from one object to another, or to a tile.
---@param from_obj integer Source object ID
---@param to_obj integer Target object ID, or tile X when tile_z is passed
---@param tile_z integer|nil Target tile Z (south). Omit to aim at to_obj.
---@return integer direction Direction (0-7, where 0=North, clockwise)
function find_direction(from_obj, to_obj, tile_z) end

---The direction (0-7, 0 = north, clockwise) of a tile from an object, judged by
---how it looks on screen: each direction gets an even 45 degree fan of the
---screen whatever the camera's turn and tilt. For picking a direction by click.
---@param from_obj integer Source object ID
---@param tile_x number Target X
---@param tile_z number Target Z (south)
---@return integer direction Direction (0-7, where 0=North, clockwise)
function find_screen_direction(from_obj, tile_x, tile_z) end

---[Exult 0x0087] Gets the direction from an object
---@param object_id integer The object ID
---@return integer direction Current facing direction (0-7)
function direction_from(object_id) end

---[Exult 0x0028] Counts objects of a given type
---@param shape integer Shape ID to count
---@param quality integer Quality value filter (-359 for any)
---@param frame integer Frame number filter (-359 for any)
---@return integer count Number of matching objects
function count_objects(shape, quality, frame) end

---[Exult 0x0030] Finds nearby Avatar (party member check)
---@param object_id integer Reference object
---@param distance integer Search radius
---@return integer|nil object_id Nearby party member, or nil
function find_nearby_avatar(object_id, distance) end

-- ============================================================================
-- EXULT INTRINSICS - INVENTORY & ITEMS
-- ============================================================================

---[Exult 0x0016] Gets the quantity of an item
---@param object_id integer The item to query
---@return integer quantity The item's quantity/stack size
function get_item_quantity(object_id) end

---[Exult 0x0017] Sets the quantity of an item
---@param object_id integer The item to modify
---@param quantity integer New quantity value
function set_item_quantity(object_id, quantity) end

---[Exult 0x002B] Removes items from party members' inventories
---Exult order: quantity first, then shape. Counts units (a stack of 30 coins is 30)
---and searches every party member's bags. Takes nothing if the party has too few.
---@param quantity integer Number of items to remove
---@param shape integer The item's shape ID (type of item)
---@param quality integer Quality filter (-359 for any)
---@param frame integer Frame filter (-359 for any)
---@return boolean success True if items were successfully removed
function remove_party_items(quantity, shape, quality, frame) end

---[Exult 0x002C] Adds items to party members' inventories
---Exult order: quantity first, then shape.
---@param quantity integer Number of items to add
---@param shape integer The item's shape ID (type of item)
---@param quality integer Quality value for items
---@param frame integer Frame number for items
---@param temporary boolean|integer Whether items should be marked as temporary
---@return boolean success True if items were successfully added to inventory
function add_party_items(quantity, shape, quality, frame, temporary) end

---[Exult 0x0025] Sets the "last created" object reference
---@param object_id integer Object to mark as last created
---[Exult 0x0024] Creates a new object in the Ethereal Void and sets last_created
---@param shape integer Shape number to create
---@return integer|nil object_id New object id, or nil on failure
function create_new_object(shape) end

---Alias for create_new_object
---@param shape integer Shape number to create
---@return integer|nil object_id New object id, or nil on failure
function create_object(shape) end

---[Exult 0x0025] Moves an existing object into the void and sets last_created
---@param object_id integer Object to take off the map
---@return integer|nil object_id Same id, or nil if missing
function set_last_created(object_id) end

---[Exult 0x0026] Places the last created object into the world at {x,y,z}
---@param position table Position array {x, y, z} or {x=,y=,z=}
---@return boolean success True if successful, false if no object exists
function update_last_created(position) end

---[Exult 0x0036] Gives the last created object to an NPC or container
---@param recipient_id integer Object id, NPC id, or ±356 for Avatar
---@return boolean success True if added to inventory
function give_last_created(recipient_id) end

---[Exult 0x006F] Removes/destroys an item
---@param object_id integer The item to remove
function remove_item(object_id) end

---[Exult 0x006E] Gets the container of an object
---@param object_id integer The object to query
---@return integer|nil container_id The container holding this object, or nil
function get_container(object_id) end

---[Exult 0x0088] Gets an item flag value
---@param object_id integer The object to query
---@param flag_id integer Flag ID to check
---@return boolean set True when the flag is set
function get_item_flag(object_id, flag_id) end

---[Exult 0x0089] Sets an item flag
---@param object_id integer The object to modify
---@param flag_id integer Flag ID to set
function set_item_flag(object_id, flag_id) end

---[Exult 0x008A] Clears an item flag
---@param object_id integer The object to modify
---@param flag_id integer Flag ID to clear
function clear_item_flag(object_id, flag_id) end

---[Exult 0x0042] Gets object lift/elevation
---@param object_id integer The object to query
---@return integer lift The object's lift value
function get_lift(object_id) end

---[Exult 0x0043] Sets object lift/elevation
---@param object_id integer The object to modify
---@param lift integer New lift value
function set_lift(object_id, lift) end

-- ============================================================================
-- EXULT INTRINSICS - COMBAT
-- ============================================================================

---[Exult 0x0041] Sets an NPC to attack mode
---@param npc_id integer NPC to set attacking
---@param target_id integer Target to attack
function set_to_attack(npc_id, target_id) end

---[Exult 0x004B] Sets NPC combat mode
---@param npc_id integer NPC to modify
---@param mode integer Combat mode value
function set_attack_mode(npc_id, mode) end

---[Exult 0x004C] Sets NPC oppressor (who they're mad at)
---@param npc_id integer NPC to modify
---@param oppressor_id integer Who is oppressing them
function set_oppressor(npc_id, oppressor_id) end

---[Exult 0x0054] Makes an NPC attack an object
---@param npc_id integer Attacker
---@param target_id integer Target
function attack_object(npc_id, target_id) end

---[Exult 0x0076] Fires a homing projectile (e.g. shape 856 fire bolt for Vas Flam).
---Damage is applied on impact. damage_type 1 = fire.
---@param shape integer Projectile shape ID
---@param from_obj integer Source object
---@param to_obj integer Target object
---@param speed number|nil Flight speed in tiles/sec (default 18)
---@param damage integer|nil Hit points on impact (default 10)
---@param damage_type integer|nil Damage type (default 1 = fire)
---@return boolean ok True if the projectile was spawned
function fire_projectile(shape, from_obj, to_obj, speed, damage, damage_type) end

---[Exult 0x007A] Summons guards to attack
---@param target_id integer Who guards should attack
function call_guards(target_id) end

---[Exult 0x008E] Whether the party is fighting, or hostiles are about to attack
---@return boolean in_combat True if so
function in_combat() end

---[Exult 0x0061] Applies damage to an NPC
---@param npc_id integer NPC to damage
---@param amount integer Damage amount
function apply_damage(npc_id, amount) end

---[Exult 0x0071] Reduces NPC health
---@param npc_id integer NPC to damage
---@param amount integer Amount to reduce
function reduce_health(npc_id, amount) end

---Spawns rising world text above an object (damage/heal numbers). Works in and out of combat.
---@param objectref integer Object or NPC id
---@param text string Display string (e.g. "+12")
---@param r integer|nil Red 0–255 (default 255)
---@param g integer|nil Green 0–255 (default 255)
---@param b integer|nil Blue 0–255 (default 255)
function spawn_floating_combat_text(objectref, text, r, g, b) end

-- ============================================================================
-- EXULT INTRINSICS - NPC MANAGEMENT
-- ============================================================================

---[Exult 0x0031] Checks if object is an NPC
---@param object_id integer Object to check
---@return boolean is_npc True if object is an NPC
function is_npc(object_id) end

---NPCs and monsters. is_npc stays NPC-only.
---@param object_id integer Object to check
---@return boolean is_creature True if the object is an NPC or a monster
function is_creature(object_id) end

---[Exult 0x0037] Checks if NPC is dead
---@param npc_id integer NPC to check
---@return boolean is_dead True if NPC is dead
function is_dead(npc_id) end

---[Exult 0x003A] Gets NPC number/ID
---@param object_id integer Object to query
---@return integer npc_num The NPC number (-1 if not an NPC)
function get_npc_number(object_id) end

---[Exult 0x003C] Gets NPC alignment
---@param npc_id integer NPC to query
---@return integer alignment Alignment value
function get_alignment(npc_id) end

---[Exult 0x003D] Sets NPC alignment
---@param npc_id integer NPC to modify
---@param alignment integer New alignment value
function set_alignment(npc_id, alignment) end

---[Exult 0x0049] Kills an NPC
---@param npc_id integer NPC to kill
function kill_npc(npc_id) end

---[Exult 0x003F] Takes an NPC off the map for good, leaving no body
---@param npc_id integer NPC to remove (never the Avatar)
function remove_npc(npc_id) end

---[Exult 0x0051] Resurrects an NPC
---@param npc_id integer NPC to resurrect
function resurrect(npc_id) end

---[Exult 0x0047] Summons a creature/NPC
---@param shape integer Shape to summon
---@param x integer X position
---@param y integer Y position
---@param z integer Z position
---@return integer object_id The summoned object
function summon(shape, x, y, z) end

---[Exult 0x0046] Makes NPC sit down in a chair
---@param npc_id integer NPC to sit
---@param chair_id integer Chair object to sit in
function sit_down(npc_id, chair_id) end

---[Exult 0x001D] Sets NPC schedule/activity type and restarts that activity immediately
---(clears path so Talk can approach without waiting on an old schedule walk).
---@param npc_id integer NPC to modify
---@param schedule integer Schedule type (3=Talk, 11=Loiter, …)
function set_schedule_type(npc_id, schedule) end

---Run an NPC's own usecode with the proximity event (0), where most NPCs keep
---their barks. Dialogue calls made during it are ignored. The engine already
---runs it now and then for every NPC near the Avatar.
---@param npc_id integer NPC id
function npc_proximity_usecode(npc_id) end

---Start NPC interaction (same as double-click). event 1 opens conversation.
---@param npc_id integer NPC id
---@param event integer|nil Event id (default 1)
function npc_interact(npc_id, event) end

---Turn an NPC to face another NPC (or object id).
---@param npc_id integer NPC to turn
---@param target_npc_id integer Target NPC id (0 = Avatar)
function face_npc(npc_id, target_npc_id) end

---Turn an NPC to one of the eight directions (0 north, 2 east, 4 south, 6 west).
---@param npc_id integer NPC to turn
---@param dir integer Direction 0-7
function set_npc_facing(npc_id, dir) end

---World object id for an NPC (for find_direction, etc.).
---@param npc_id integer NPC id
---@return integer object_id
function get_npc_object_id(npc_id) end

---[Exult 0x0022] Gets Avatar object reference
---@return integer object_id The Avatar's object ID
function get_avatar_ref() end

---[Exult 0x008D] Gets party list (alternate version)
---@return integer[] party_members Array of party member IDs
function get_party_list2() end

---[Exult 0x0093] Companions who died as party members, within 50 tiles of an object
---@param object_id integer Object to measure from (usually the Avatar's)
---@return integer[] bodies Array of object IDs, for resurrect
function get_dead_party(object_id) end

-- ============================================================================
-- EXULT INTRINSICS - USECODE & SCRIPTING
-- ============================================================================

---[Exult 0x0001] Run a usecode script array on an object (frame/delay/face/bark/repeat/sfx/…).
---Also accepts reversed (table, obj). Lua arrays are reversed internally to match Exult order.
---@param object_id integer|table Object ID (or script table if reversed)
---@param script_array table|integer Script commands (or object id if reversed)
---@return integer event_id
function execute_usecode_array(object_id, script_array) end

---[Exult 0x0002] Same as execute_usecode_array with an initial delay.
---Delay is in usecode ticks (~0.05s). Also accepts (delay, table, obj) decompiler order.
---@param object_id integer|number Object ID or delay
---@param script_array table Script commands
---@param delay integer|nil Delay in ticks (or object id if first arg was delay)
---@return integer event_id
function delayed_execute_usecode_array(object_id, script_array, delay) end

---[Exult 0x0079] True while a usecode script array is running on this object.
---@param object_id integer Object ID to check
---@return boolean in_usecode
function in_usecode(object_id) end

---[Exult 0x007D] Walk Avatar to loc, then run the item's script with eventid.
---Exult form: path_run_usecode(dest_table, usecode_or_shape, item_id, eventid [, simode])
---Also accepts reversed decompiler forms with dest as the 4th arg.
---@param dest table|{x:number,y:number,z:number}|integer Destination (or event if reversed)
---@param usecode_or_shape integer|nil Usecode/shape (informational; item's script is used)
---@param item_id integer|nil Object to Interact on arrival
---@param eventid integer|nil Event id (usually 7)
---@return boolean ok True if walk started or already near and usecode ran
function path_run_usecode(dest, usecode_or_shape, item_id, eventid) end

---[Exult 0x005C] Halts scheduled activity
---@param npc_id integer NPC to halt
function halt_scheduled(npc_id) end

---[Exult 0x008B] Sets path failure handler
---@param usecode_num integer Usecode to call on path failure
function set_path_failure(usecode_num) end

-- ============================================================================
-- EXULT INTRINSICS - WORLD & ENVIRONMENT
-- ============================================================================

---[Exult 0x0044] Gets the current weather state
---@return integer weather Weather type: 0=clear, 1=snow, 2=rain/storm, 3=sparkle/anti-magic, 4=fog, 5=overcast, 6=cloudy
function get_weather() end

---[Exult 0x0045] Sets the weather
---@param weather integer Weather type (see get_weather for values)
---@param duration_minutes integer|nil Game minutes (0/omit = continuous ~6000); 255 clears
---@param intensity integer|nil 0 Light, 1 Medium (default/BG), 2 Heavy — rain/snow density only
---@param at_once boolean|nil true skips the slow build-up: full strength straight away
function set_weather(weather, duration_minutes, intensity, at_once) end

---Gets rain/snow density intensity
---@return integer intensity 0 Light, 1 Medium, 2 Heavy
function get_weather_intensity() end

---Gets global weather wind
---@return integer dir 0=N … 7=NW
---@return integer speed 0 Off, 1 Light, 2 Medium, 3 Heavy (separate from precip density)
function get_weather_wind() end

---Sets global weather wind (drives cloud shadows, precip drift, flag cloth)
---@param dir integer 0=N … 7=NW
---@param speed integer|nil 0 Off, 1 Light, 2 Medium, 3 Heavy; omit keeps current
function set_weather_wind(dir, speed) end

---[Exult 0x0090] Checks if location is water
---@param x integer X coordinate
---@param y integer Y coordinate
---@return boolean is_water True if location is water
function is_water(x, y) end

-- ============================================================================
-- EXULT INTRINSICS - AUDIO
-- ============================================================================

---[Exult 0x000F] Plays a sound effect
---@param sound_id integer Sound effect ID
---@param object_id integer? If set, applies distance attenuation and stereo pan at this object
---@param max_range number? Max hear distance in tiles when object_id is set (default from engine.cfg)
function play_sound_effect(sound_id, object_id, max_range) end

---[Exult 0x0069] Gets speech track number
---@param npc_id integer NPC ID
---@return integer track_num Speech track number
function get_speech_track(npc_id) end

-- ============================================================================
-- EXULT INTRINSICS - VISUAL EFFECTS
-- ============================================================================

---[Exult 0x0053] Creates a sprite effect
---@param effect_id integer Effect type
---@param x integer X position
---@param y integer Y position
---@param z integer Z position
function sprite_effect(effect_id, x, y, z) end

---[Exult 0x007B] Creates sprite effect on object
---@param object_id integer Object ID
---@param sprite_num integer Sprite index in SPRITES.VGA (e.g. 24 = musical notes)
---@param height_above_top number|nil Units above object top (engine Y axis); default 1
function obj_sprite_effect(object_id, sprite_num, height_above_top) end

---[Exult 0x008C] Fades palette
---@param fade_type integer Fade type/color
---@param ticks integer Duration in ticks
function fade_palette(fade_type, ticks) end

---[Exult 0x0092] Sets camera to follow object
---@param object_id integer Object to follow
function set_camera(object_id) end

---[Exult 0x0091] Resets conversation face position
function reset_conv_face() end

-- ============================================================================
-- EXULT INTRINSICS - COLLISION & PATHFINDING
-- ============================================================================

---[Exult 0x0085] Checks if tile is blocked
---@param x integer X coordinate
---@param y integer Y coordinate (elevation)
---@param z integer Z coordinate
---@return boolean blocked True if tile is blocked/unwalkable
function is_blocked(x, y, z) end

---[Exult 0x0072] Checks if item is readied/equipped
---@param object_id integer Item to check
---@param npc_id integer NPC to check on
---@return boolean is_readied True if item is equipped
function is_readied(object_id, npc_id) end

-- ============================================================================
-- EXULT INTRINSICS - RANDOM & GAME MECHANICS
-- ============================================================================

---[Exult 0x0010] Rolls dice
---@param num_dice integer Number of dice to roll
---@param num_sides integer Number of sides per die
---@return integer result Sum of dice rolls
function die_roll(num_dice, num_sides) end

---[Exult 0x004A] Rolls to win (skill check)
---@param odds integer Odds of success (percentage)
---@return boolean success True if roll succeeded
function roll_to_win(odds) end

-- ============================================================================
-- EXULT INTRINSICS - UI & GUMPS
-- ============================================================================

---[Exult 0x007E] Closes all gumps/windows
function close_gumps() end

---[Exult 0x0080] Closes specific gump
---@param object_id integer Object whose gump to close
function close_gump(object_id) end

---[Exult 0x0081] Checks if in gump mode
---@return boolean in_gump True if gump is open
function in_gump_mode() end

---[Exult 0x0055] Opens book mode
---@param book_id integer Book to open
function book_mode(book_id) end

---[Exult 0x0033] Simulates clicking on item
---@param object_id integer Item to click
function click_on_item(object_id) end

--- Ground click. Returns objId, tileX, tileZ, lift. Esc leaves tileX nil.
--- Does not change click_on_item. Optional caster picks the surface near their feet.
---@param caster_id integer|nil Caster object id
---@return integer obj_id
---@return integer tile_x
---@return integer tile_z
---@return number lift
function click_on_tile(caster_id) end

--- Shape 895 spell field: quality 100 and removal after 20 seconds.
---@param object_id integer Fire field object id
function arm_fire_field(object_id) end

--- Por Xen. The caster dances qualifying people. Party hits outsiders within 25 tiles.
---@param caster_id integer Caster object id
function cause_dancing(caster_id) end

--- Quas Wis. Creatures within 25 tiles flee the Avatar. The party is spared.
---@param caster_id integer Caster object id
function cause_fear(caster_id) end

--- In Quas Xen. Copies a living creature onto a nearby tile after 4 usecode ticks.
---@param target_id integer Creature to copy
function schedule_clone(target_id) end

--- Kal Flam Grav. Twelve fire fields around the chosen tile.
---@param tile_x integer
---@param tile_z integer
---@param lift number
function place_fire_ring(tile_x, tile_z, lift) end

--- Vas In Flam Grav. Fire at the feet of each enemy.
---@param caster_id integer Caster object id
function flame_strike(caster_id) end

--- Vas Oort Hur. Fourteen seconds of lightning under rain.
---@param caster_id integer Caster object id
function start_magic_storm(caster_id) end

--- In Nox Grav. Shape 900 stays until it poisons someone.
---@param object_id integer Poison field object id
function arm_poison_field(object_id) end

--- In Zu Grav. Shape 902 stays until it puts someone to sleep.
---@param object_id integer Sleep field object id
function arm_sleep_field(object_id) end

--- Vas Por Ylem. Creatures within 40 tiles stumble.
---@param caster_id integer Caster object id
function cause_tremor(caster_id) end

--- Rel Ylem. Lead becomes a gold nugget after one second.
---@param lead_id integer Lead object id
function schedule_create_gold(lead_id) end

--- In Sanct Grav. True when a walkable surface is within 2 of the lift.
---@param tile_x integer
---@param tile_z integer
---@param lift number
---@return boolean open
function energy_field_tile_open(tile_x, tile_z, lift) end

--- In Sanct Grav. Places shape 768 for 40 seconds. Returns 0 if it could not.
---@param tile_x integer
---@param tile_z integer
---@param lift number
---@return integer field_id
function place_energy_field(tile_x, tile_z, lift) end

--- Tym Vas Flam. Attacks the marker after 2.4 seconds.
---@param caster_id integer
---@param marker_id integer
function schedule_delayed_blast(caster_id, marker_id) end

--- Vas An Xen Ex. Charms nearby creatures. Skips the Avatar, Anmanivas, and Foranamo.
---@param caster_id integer
function mass_charm(caster_id) end

--- In Vas Por. Raises party str, dex, int, and combat for 60–120 seconds.
---@param caster_id integer
function mass_might(caster_id) end

--- Vas Mani. Heals the party to full and clears poison and paralysis.
---@param caster_id integer
function cast_restoration(caster_id) end

--- Vas Corp. NPCs within 25 tiles die after a delay. The party is left at 2 HP.
---@param caster_id integer
function mass_death(caster_id) end

--- Vas Kal An Mani. Rain now. Deaths, the quake, and the second bark follow the gesture.
---@param caster_id integer
function cast_armageddon(caster_id) end

--- In Mani Corp. True when the dead NPC stands back up.
---@param target_id integer
---@return boolean revived
function cast_resurrect(target_id) end

---[Exult 0x000C] Gets numeric input from user (currently not implemented - returns default)
---@param min integer Minimum value
---@param max integer Maximum value
---@param step integer Step value
---@param default integer Default value
---@return integer value User's input (currently just returns default)
function input_numeric_value(min, max, step, default) end

---[Exult 0x0009] Clears conversation answers
function clear_answers() end

-- ============================================================================
-- EXULT INTRINSICS - SPECIAL EFFECTS
-- ============================================================================

---[Exult 0x0059] Creates earthquake effect
---@param strength integer Earthquake intensity
function earthquake(strength) end

---[Exult 0x005B] Armageddon spell effect
function armageddon() end

---[Exult 0x0050] Wizard eye spell
---@param x integer X position to view
---@param y integer Y position to view
function wizard_eye(x, y) end

---[Exult 0x0095] Telekinesis effect
---@param object_id integer Object to move
function telekenesis(object_id) end

---[Exult 0x0057] Avatar light spell; adds light_level/20 game minutes (In Lor 500 → 25).
---@param light_level integer Exult cause_light units (duration minutes = units/20)
function cause_light(light_level) end

---[Exult 0x0048] Displays map
function display_map() end

---[Exult 0x004F] Displays area map
---@param x integer X position
---@param y integer Y position
function display_area(x, y) end

---[Exult 0x0094] Views a tile
---@param tile_id integer Tile to view
function view_tile(tile_id) end

---[Exult 0x006A] Flashes mouse cursor (currently not implemented)
---@param flash_type integer The type of flash effect
function flash_mouse(flash_type) end

---[Exult 0x0056] Stops time. Outside turn-based combat, length * 0.25 seconds (100 is 25 seconds). In turn-based combat each enemy already in the fight skips 3-5 turns.
---@param length integer
function stop_time(length) end

-- ============================================================================
-- EXULT INTRINSICS - GAME CONTROL
-- ============================================================================

---[Exult 0x0073] Ends the game and goes back to the title screen
function restart_game() end

---True in a Sandbox game, which starts with none of the story's flags set
---@return boolean sandbox
function is_sandbox_mode() end

---Stands an NPC on a tile at once, stopping any walk, script or schedule
---activity. The camera goes with the Avatar.
---@param npc_id integer NPC to place (0 = Avatar)
---@param x number World tile X
---@param lift number Height
---@param z number World tile Z
---@param dir? integer Facing, 0 north, 2 east, 4 south (default), 6 west
function place_npc(npc_id, x, lift, z, dir) end

---[Exult 0x0075] Runs endgame sequence
function run_endgame() end

-- ============================================================================
-- EXULT INTRINSICS - MISCELLANEOUS
-- ============================================================================

---[Exult 0x006B] Gets item frame with rotation
---@param object_id integer Object to query
---@return integer frame Frame with rotation bits
function get_item_frame_rot(object_id) end

---[Exult 0x006C] Sets item frame with rotation
---@param object_id integer Object to modify
---@param frame integer Frame with rotation bits
function set_item_frame_rot(object_id, frame) end

---[Exult 0x0058] Gets barge object is on
---@param object_id integer Object to check
---@return integer|nil barge_id Barge object ID or nil
function get_barge(object_id) end

---[Exult 0x0065] How many game hours ago a timer was set
---@param timer_id integer Timer to query (0-11)
---@return integer hours Hours since set_timer; since the start of the game if it was never set
function get_timer(timer_id) end

---[Exult 0x0066] Starts a timer counting from now
---@param timer_id integer Timer to set (0-11)
function set_timer(timer_id) end

---[Exult 0x0062] Checks if PC is inside
---@return boolean inside True if player is indoors
function is_pc_inside() end

---[Exult 0x0063] Sets Moonglow orrery / sky planet configuration (0–9).
---Usecode passes (state, pos); engine uses state. State = count of SET plot flags in 0481 (B0).
---@param state integer Orrery state 0..9
---@param pos? integer[] Optional orrery world position (ignored for sky)
function set_orrery(state, pos) end

---[Exult 0x005F] Store the Avatar's position on a virtue stone (shape 330).
---@param stone_id integer Virtue stone object id
function mark_virtue_stone(stone_id) end

---[Exult 0x0060] Teleport the party to the position stored on a virtue stone.
---@param stone_id integer Virtue stone object id
function recall_virtue_stone(stone_id) end

---[Exult 0x0083] Sets time-based palette
---@param palette_id integer Palette to use
function set_time_palette(palette_id) end
