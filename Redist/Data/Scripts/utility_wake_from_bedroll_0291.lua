--- Usecode 0x623: the Avatar wakes and gets up, and a bedroll is rolled up again.
---@param eventid integer 2
---@param objectref integer The bed or laid-out bedroll
function utility_wake_from_bedroll_0291(eventid, objectref)
    if eventid ~= 2 then
        return
    end
    local npc = rest_speaker()
    if npc then
        start_conversation()
        switch_talk_to(npc)
        add_dialogue("\"Arise, " .. get_player_name() .. ". Time to continue the quest.\"")
        end_conversation()
    end
    clear_item_flag(-356, 1) -- gets the Avatar up
    if utility_is_bedroll_0769(objectref) then
        utility_retrieve_bedroll_0292(1, objectref)
    end
end
