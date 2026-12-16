--- Best guess: Similar to func_0940, checks speech status and calls an external function if speech fails.
function utility_npc_speech_check_1089(arg1)
    if not start_blocking_speech(arg1) then --- Guess: Checks speech status
        utility_clock_0276() --- External call to unknown function
    else
        close_gumps() --- Guess: Unknown function
    end
end