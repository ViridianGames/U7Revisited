--- SealedBox (usecode Func031E): double-click breaks Batlin's seal.
--- Becomes the opened box (799), keeping its quality: Elynor looks for the
--- opened box at quality 1, as for the sealed one. The original's other call
--- here is play_sound_effect2(14, item), not a quality change.
function object_sealedbox_0798(eventid, objectref)
    if eventid == 1 then
        play_sound_effect(102)
        set_object_shape(objectref, 799)
    end
end
