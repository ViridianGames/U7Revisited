--- Best guess: Starts a light source burning: stops its old timer, updates the lighting, and schedules the burn-down check.
-- Usecode 0x905. (The original also calls set_light, which this engine has no binding for yet.)
---@param objectref integer The light source
function item_lit_torch_cleanup_1029(objectref)
    halt_scheduled(objectref)
    set_time_palette()
    -- After 50 ticks run usecode 0x600 (utility_item_type_quality_convert_0256) on the light.
    delayed_execute_usecode_array(50, {1536, 17493, 7715}, objectref)
end
