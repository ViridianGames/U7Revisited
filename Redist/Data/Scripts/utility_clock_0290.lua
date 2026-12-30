--- Usecode 0x622: the Avatar, beside a bed, lies down and sleeps for some hours.
--- A companion asks for how many; alone, the Avatar sleeps for 6 to 15. The clock
--- moves on, everyone rests (utility_party_mana_status_fx_1082), and
--- utility_wake_from_bedroll_0291 gets the Avatar up.
---
--- The original queued the waking up for later. Here it is one script with waits.
---@param eventid integer 1
---@param objectref integer The bed or laid-out bedroll
function utility_clock_0290(eventid, objectref)
    if eventid ~= 1 then
        return
    end

    start_cutscene()
    if not lie_down(-356, objectref) then
        flash_mouse(0) -- somebody else is in it
        return
    end
    wait(1)

    local hours
    local npc, name = rest_speaker()
    if npc then
        local we = #get_party_list2() > 2 and "we" or "I"
        start_conversation()
        switch_talk_to(npc)
        add_dialogue("\"In how many hours shall " .. we .. " wake thee up, " .. get_player_name() .. "?\"")
        hours = ask_number("", 0, 12, 1, 8)
        if hours == 0 then
            add_dialogue(name .. " gives you an exasperated look.")
            add_dialogue("\"Never mind, then.\"")
            end_conversation()
            clear_item_flag(-356, 1) -- gets the Avatar up
            if utility_is_bedroll_0769(objectref) then
                utility_retrieve_bedroll_0292(1, objectref)
            end
            return
        end
        add_dialogue("\"Pleasant dreams.\"")
        end_conversation()
        wait(0.2)
    else
        hours = random(6, 15)
    end

    -- Sometimes the Guardian wishes the Avatar a good rest.
    if random(1, 4) == 1 then
        utility_npc_speech_init_1088(1)
        end_conversation()
        wait(0.2)
    end

    fade_out(1.5)
    wait(1.6)
    if auto_eat_on_rest() then
        party_eats_before_rest(hours)
    end
    utility_party_mana_status_fx_1082(objectref, hours)
    lie_down(-356, objectref) -- being healed got the Avatar up
    advance_time(hours * 1500)
    wait(2.5) -- people set off for where they are at this hour
    if is_dead(get_avatar_ref()) then
        return
    end
    fade_in(1.5)
    wait(1.6)
    utility_wake_from_bedroll_0291(2, objectref)
end
