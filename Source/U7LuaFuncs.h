///////////////////////////////////////////////////////////////////////////
//
// Name:     U7LuaFuncs.h
// Author:   Anthony Salter
// Date:     04/09/2025
// Purpose:  Functions designed to be called by Lua scripts.
///////////////////////////////////////////////////////////////////////////

#ifndef _U7LuaFuncs_h_
#define _U7LuaFUncs_h_

#include "lua.hpp"

void RegisterAllLuaFunctions();

// Runs an NPC's own usecode with the proximity event (0), where NPCs keep
// their barks. Dialogue calls are ignored while it runs. False if it didn't run.
bool RunNpcProximityUsecode(int npc_id);

#endif
