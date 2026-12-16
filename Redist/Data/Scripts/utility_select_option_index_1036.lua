--- Menu choice (original 0x90C): offers the options as answers and returns the
--- 1-based position of the one picked in the list given (0 if none matched).
--- Lists are in the original's order, so a shop's item, price and spell lists
--- line up with the index, and "nothing"/"none" (first in the original) is 1.
---@param answers string|table One answer or a list of answers
---@return integer selected_index
function utility_select_option_index_1036(answers)
    if type(answers) ~= "table" then
        answers = {answers}
    end
    -- ask_answer shows its list back to front, so hand it a reversed copy to
    -- keep the original's order on screen.
    local shown = {}
    for i = #answers, 1, -1 do
        shown[#shown + 1] = answers[i]
    end
    local choice = ask_answer(shown)
    for i, answer in ipairs(answers) do
        if answer == choice then
            return i
        end
    end
    return 0
end
