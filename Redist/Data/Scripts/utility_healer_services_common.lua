--- Shared healer services: heal, cure poison, resurrect.
-- The original has one near-copy of this per healer (0864, 0880, 0889, 0925,
-- 0926, 0940, 0948, 0978), the same steps in each healer's own words. Those
-- functions now pass their words here and this does the work.

--- Display name for a patient picked from the party (-356 Avatar, -N or N).
---@param patient integer
---@return string
function healer_patient_name(patient)
    if patient == -356 or patient == 356 or patient == 0 then
        return get_player_name()
    end
    local wanted = patient < 0 and -patient or patient
    local ids = get_party_list2()
    local names = get_party_members()
    for i, id in ipairs(ids) do
        if id == wanted and names[i] then
            return names[i]
        end
    end
    return "That one"
end

-- {name} is the Avatar's name and {lord} "Milord"/"Milady"; %s / %d stand for
-- the word or price the line is about.
local function healer_line(text, arg)
    if not text then
        return nil
    end
    if text:find("{name}", 1, true) then
        text = text:gsub("{name}", get_player_name())
    end
    if text:find("{lord}", 1, true) then
        text = text:gsub("{lord}", get_lord_or_lady())
    end
    if arg ~= nil and (text:find("%s", 1, true) or text:find("%d", 1, true)) then
        text = string.format(text, arg)
    end
    return text
end

local function healer_say(text, arg)
    local line = healer_line(text, arg)
    if line then
        add_dialogue(line)
    end
end

--- Runs the services conversation.
---@param words table The healer's lines. Required: offer, decline, which, who
--  (%s = "healed"/"cured of poison" or words.verbs), nobody, no_body, body,
--  price (%d), no_gold, refused. Optional: free (said instead of a price when
--  it costs nothing), done (said after the service), menu (the three choices
--  as {heal=, cure=, resurrect=}), verbs ({heal=, cure=} for who), result
--  (lines for the outcome, passed on to 1053-1055).
---@param resurrect_cost integer
---@param cure_cost integer
---@param heal_cost integer
---@param exclude integer|nil A party member not to offer as a patient (the
--  healer, when travelling with the Avatar)
---@return string|nil service "heal", "cure", "resurrect" when one was done
function healer_services(words, resurrect_cost, cure_cost, heal_cost, exclude)
    local menu = words.menu or { heal = "heal", cure = "cure poison", resurrect = "resurrect" }
    local verbs = words.verbs or { heal = "healed", cure = "cured of poison" }

    save_answers()
    healer_say(words.offer)
    if not ask_yes_no() then
        healer_say(words.decline)
        restore_answers()
        return nil
    end

    healer_say(words.which)
    -- ask_multiple_choice lists answers in reverse, so this shows heal first.
    local picked = ask_multiple_choice({ "", menu.resurrect, menu.cure, menu.heal })
    local service = (picked == menu.heal and "heal") or (picked == menu.cure and "cure")
        or (picked == menu.resurrect and "resurrect") or nil
    if not service then
        restore_answers()
        return nil
    end

    local patient, body, cost
    if service == "heal" or service == "cure" then
        healer_say(words.who, verbs[service])
        patient = utility_select_party_member_1038(exclude)
        if not patient or patient == 0 then
            healer_say(words.nobody)
            restore_answers()
            return nil
        end
        cost = (service == "heal") and heal_cost or cure_cost
    else
        -- The body has to be lying where the healer can see it.
        local avatar = get_avatar_ref()
        body = find_nearest(avatar, 400, 25)
        if not body or body == 0 then
            body = find_nearest(avatar, 414, 25)
        end
        if not body or body == 0 then
            healer_say(words.no_body)
            restore_answers()
            return nil
        end
        healer_say(words.body)
        cost = resurrect_cost
    end

    if cost and cost > 0 then
        healer_say(words.price, cost)
        if not ask_yes_no() then
            healer_say(words.refused)
            restore_answers()
            return nil
        end
        if count_objects(-359, -359, 644, -357) < cost then
            healer_say(words.no_gold)
            restore_answers()
            return nil
        end
    else
        cost = 0
        healer_say(words.free)
    end

    if service == "heal" then
        utility_heal_wounds_1053(cost, patient, words.result)
    elseif service == "cure" then
        utility_cure_poison_1054(cost, patient, words.result)
    else
        utility_resurrect_1055(cost, body, words.result)
    end
    healer_say(words.done)
    restore_answers()
    return service
end
