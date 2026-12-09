--- Usecode Func081D: turn a door piece into its other shape and move it.
---
--- Sets frame % 4 to P3, changes the shape to P4, then moves the piece by
--- (P2, P1) tiles: P2 along x, P1 along U7 y (our z). The offsets are relative,
--- as in the original: each open call has a matching close call that moves the
--- piece back, so no position needs remembering.
--- @param P0 number Unused (the original ignores it too)
--- @param P1 number Tiles to move along z (U7 y)
--- @param P2 number Tiles to move along x
--- @param P3 number New frame % 4
--- @param P4 number New shape
--- @param P5 number The door piece
--- @return boolean Always true
function utility_position_0797(P0, P1, P2, P3, P4, P5)
    utility_frame_add_mod4_0796(P3, P5)
    set_object_shape(P5, P4)

    local pos = get_object_position(P5)
    if pos then
        set_object_position(P5, pos[1] + (P2 or 0), pos[2], pos[3] + (P1 or 0))
    end
    return true
end
