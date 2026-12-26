--- Usecode function 0x619: wakes an unconscious companion in the shelter in Paws
--- (see utility_music_0270, which does this itself).
function utility_destroy_and_clear_flag_0281(eventid, objectref)
    halt_scheduled(objectref)
    clear_item_flag(objectref, 1)
end
