#include "U7LuaFuncs.h"
#include "U7Localization.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <unordered_set>

#include "U7Globals.h"
#include "U7UsecodeArgs.h"
#include "Geist/ScriptingSystem.h"
#include "Geist/StateMachine.h"
#include "ConversationState.h"
#include <iostream>
#include <cstring>
#include <sstream>

#include "Logging.h"
#include "U7GumpBook.h"
#include "U7GumpSpellbook.h"
#include "MainState.h"
#include "CombatState.h"
#include "PathfindingSystem.h"
#include "SoundSystem.h"
#include "U7SpriteEffects.h"
#include "WeatherSystem.h"
#include "NpcAnimation.h"

extern "C"
{
#include <lua.h>
#include <lauxlib.h>
#include <lualib.h>
}

using namespace std;

// '-' - Function stubbed but not implemented
// '+' - Function implemented

// Shared "Ethereal Void" / last-created object for usecode create→place→give flows.
// Exult keeps a stack; we track the most recent object id (sufficient for BG scripts).
static int g_lastCreatedObjectId = -1;

// True while an NPC's usecode runs for its proximity event (event 0) from
// npc_proximity_usecode. Those calls only bark. The decompiled scripts often
// put the goodbye line in that branch, and a dialogue call outside a
// conversation would queue up for the next one, so dialogue is ignored here.
static bool g_inProximityUsecode = false;

static void SetLastCreatedObjectId(int object_id)
{
    g_lastCreatedObjectId = object_id;
}

static int PeekLastCreatedObjectId()
{
    return g_lastCreatedObjectId;
}

static int TakeLastCreatedObjectId()
{
    int id = g_lastCreatedObjectId;
    g_lastCreatedObjectId = -1;
    return id;
}

// Off-map sentinel so AssignObjectChunk skips registration (Ethereal Void).
static const Vector3 kEtherealVoidPos{-1000.0f, 0.0f, -1000.0f};

static int LuaDebugPrint(lua_State *L)
{
    const char *text = luaL_checkstring(L, 1);
    NPCDebugPrint(text);  // Lua debug messages go to npcdebug.log
    return 0;
}

static int LuaConsoleLog(lua_State *L)
{
    const char *text = luaL_checkstring(L, 1);
    AddConsoleString(std::string(text));
    return 0;
}

// wait(seconds)
// Waits for a specified number of real-time seconds
static int LuaWait(lua_State *L)
{
    if (lua_gettop(L) != 1 || !lua_isnumber(L, 1))
    {
        luaL_error(L, "Expected one number argument (seconds)");
        return 0;
    }

    double delay = lua_tonumber(L, 1);
    if (delay < 0)
    {
        luaL_error(L, "Delay must be non-negative");
        return 0;
    }

    // Get the script key from the coroutine itself, not from m_currentScript
    // which gets overwritten by other concurrent scripts
    // Note: We scope the string operations before lua_yield because yield uses
    // longjmp which doesn't properly unwind C++ destructors
    {
        std::string scriptKey = g_ScriptingSystem->GetFuncNameFromCo(L);

        if (scriptKey.empty())
        {
            if (!g_ScriptingSystem->m_currentScript.empty())
            {
                scriptKey = g_ScriptingSystem->m_currentScript;
                NPCDebugPrint("wait WARNING: GetFuncNameFromCo returned empty, using m_currentScript: " + scriptKey);
            }
            else
            {
                // last-resort unique key so the timer will be resumed deterministically
                uintptr_t ptr = reinterpret_cast<uintptr_t>(L);
                scriptKey = "co_ptr_" + std::to_string(ptr);
                NPCDebugPrint("wait WARNING: GetFuncNameFromCo and m_currentScript empty, using fallback key: " + scriptKey);
            }
        }

        g_ScriptingSystem->m_waitTimers[scriptKey] = (float)delay;

        NPCDebugPrint("wait SET: key=" + scriptKey + " secs=" + std::to_string(delay));
    }

    return lua_yield(L, 1);
}

// npc_wait(game_minutes)
// Waits for a specified number of game-time minutes (scaled by g_secsPerMinute)
// Use this for NPC activity scripts to wait based on in-game time rather than real-time
static int LuaNPCWait(lua_State *L)
{
    if (lua_gettop(L) != 1 || !lua_isnumber(L, 1))
    {
        luaL_error(L, "Expected one number argument (game minutes)");
        return 0;
    }

    double gameMinutes = lua_tonumber(L, 1);
    if (gameMinutes < 0)
    {
        luaL_error(L, "Game minutes must be non-negative");
        return 0;
    }

    // Convert game minutes to real-time seconds using g_secsPerMinute
    extern float g_secsPerMinute;
    double realSeconds = gameMinutes * g_secsPerMinute;

    // Get the script key from the coroutine itself, not from m_currentScript
    // which gets overwritten by other concurrent scripts
    // Note: We scope the string operations before lua_yield because yield uses
    // longjmp which doesn't properly unwind C++ destructors
    {
        std::string scriptKey = g_ScriptingSystem->GetFuncNameFromCo(L);

        if (scriptKey.empty())
        {
            if (!g_ScriptingSystem->m_currentScript.empty())
            {
                scriptKey = g_ScriptingSystem->m_currentScript;
                NPCDebugPrint("wait WARNING: GetFuncNameFromCo returned empty, using m_currentScript: " + scriptKey);
            }
            else
            {
                // last-resort unique key so the timer will be resumed deterministically
                uintptr_t ptr = reinterpret_cast<uintptr_t>(L);
                scriptKey = "co_ptr_" + std::to_string(ptr);
                NPCDebugPrint("wait WARNING: GetFuncNameFromCo and m_currentScript empty, using fallback key: " + scriptKey);
            }
        }

        g_ScriptingSystem->m_waitTimers[scriptKey] = (float)realSeconds;

        NPCDebugPrint("npc_wait SET: key=" + scriptKey +
                       " mins=" + std::to_string(gameMinutes) + " secs=" + std::to_string(realSeconds));
    }

    return lua_yield(L, 1);
}

// Usecode text marks: '^' capitalizes the next letter ("^a dagger sells..." ->
// "A dagger sells..."), and '@' stands for a quote mark.
static string ApplyCapitalizeMarks(const char* text)
{
    string out;
    bool upperNext = false;
    for (const char* p = text; *p; ++p)
    {
        if (*p == '^')
        {
            upperNext = true;
            continue;
        }
        if (*p == '@')
        {
            out += '"';
            continue;
        }
        if (upperNext && std::isalpha(static_cast<unsigned char>(*p)))
        {
            out += static_cast<char>(std::toupper(static_cast<unsigned char>(*p)));
            upperNext = false;
            continue;
        }
        out += *p;
    }
    return out;
}

static int LuaAddDialogue(lua_State *L)
{
    if (g_inProximityUsecode)
        return 0;
    if (!g_ConversationState) {
        return luaL_error(L, "ConversationState not initialized");
    }
    const string text = ApplyCapitalizeMarks(luaL_checkstring(L, 1));
    NPCDebugPrint("LUA: add_dialogue called with " + text);

    const std::vector<std::string> pages = ConversationState::SplitDialogueToFit(text);
    for (size_t i = 0; i < pages.size(); ++i)
    {
        ConversationState::ConversationStep step;
        step.type = ConversationState::ConversationStepType::STEP_ADD_DIALOGUE;
        step.dialog = pages[i];
        step.npcId = 0;
        step.frame = 0;
        if (i == 0)
            step.voiceText = text;  // spoken once, across all its pages
        g_ConversationState->AddStep(step);
    }

    return 0;
}

static int LuaStartConversation(lua_State *L)
{
    if (g_inProximityUsecode)
        return 0;
    DebugPrint ("LUA: start_conversation called");
    string func_name = g_ScriptingSystem->GetFuncNameFromCo(L);
    g_ConversationState->SetLuaFunction(func_name);
    g_StateMachine->PushState(STATE_CONVERSATIONSTATE);

    return 0;
}

// Opcode 0003
static int LuaSecondSpeaker(lua_State *L)
{
    if (g_inProximityUsecode)
        return 0;
    if (!g_ConversationState) {
        return luaL_error(L, "ConversationState not initialized");
    }
    int npc_id = luaL_checkinteger(L, 1);
    int frame = luaL_checkinteger(L, 2);
    string secondSpeakerDialog = luaL_checkstring(L, 3);
    NPCDebugPrint("LUA: second_speaker called with " + std::to_string(npc_id));
    ConversationState::ConversationStep step;
    step.type = ConversationState::ConversationStepType::STEP_SECOND_SPEAKER;
    step.dialog = secondSpeakerDialog;
    step.npcId = npc_id;
    step.frame = frame;
    step.voiceText = secondSpeakerDialog;
    g_ConversationState->AddStep(step);

    return  lua_yield(L, 0);
}

// Opcode 0004
static int LuaHideNPC(lua_State *L)
{
    if (!g_ConversationState) {
        return luaL_error(L, "ConversationState not initialized");
    }
    NPCDebugPrint("LUA: hide_npc called");
    int npc_id = luaL_checkinteger(L, 1);
    //g_ConversationState->SetNPC(npc_id, -1);
return 0;
}

// Opcode 0005
// Adds a list of answers to the conversation system. The list can just be one answer.
static int LuaAddAnswers(lua_State *L)
{
    if (g_inProximityUsecode)
        return 0;
    if (!g_ConversationState)
    {
        return luaL_error(L, "ConversationState not initialized");
    }
    NPCDebugPrint("LUA: add_answers called");
    // Check stack for input argument
    if (lua_gettop(L) < 1)
    {
        return luaL_error(L, "Expected at least one argument");
    }

    // Get or create global answers table
    lua_getglobal(L, "answers");
    if (!lua_istable(L, -1))
    {
        lua_pop(L, 1);
        lua_newtable(L);
        lua_setglobal(L, "answers");
        lua_getglobal(L, "answers");
    }
    if (!lua_istable(L, -1))
    {
        return luaL_error(L, "Failed to create answers table");
    }

    // Store answers table index
    int answers_idx = lua_gettop(L);
    int len = lua_rawlen(L, answers_idx);

    // Check type of first argument
    int type = lua_type(L, 1);
    if (type == LUA_TSTRING)
    {
        // Single string: add it directly
        const char *answer = luaL_checkstring(L, 1);
        lua_pushstring(L, answer);
        if (!lua_istable(L, answers_idx))
        {
            return luaL_error(L, "Answers table lost at index %d", answers_idx);
        }
        lua_rawseti(L, answers_idx, len + 1);
        std::vector<std::string> answers;
        answers.push_back(answer);
        g_ConversationState->AddAnswers(answers);
}
    else if (type == LUA_TTABLE)
    {
        // Table: iterate over elements and add strings
        vector<string> localAnswers;
        int table_len = lua_rawlen(L, 1);
        for (int i = 1; i <= table_len; ++i)
        {

            lua_rawgeti(L, 1, i);
            if (lua_isstring(L, -1))
            {
                const char *answer = lua_tostring(L, -1);
                lua_pushstring(L, answer); // Push copy for answers table
                if (!lua_istable(L, answers_idx))
                {
                    return luaL_error(L, "Answers table lost at index %d", answers_idx);
                }
                localAnswers.push_back(answer);
                lua_rawseti(L, answers_idx, len + 1);
                len++; // Increment for next insertion
        }
            else
            {
}

            lua_pop(L, 1); // Pop table[i]
        }
        std::reverse(localAnswers.begin(), localAnswers.end());
        g_ConversationState->AddAnswers(localAnswers);
        string answersCombined;
        for (const auto& ans : localAnswers)
        {
            answersCombined += ans + ", ";
        }
        NPCDebugPrint("LUA: add_answers called with " + answersCombined);
    }
    else
    {
        return luaL_error(L, "Expected string or table, got %s", lua_typename(L, type));
    }

    // Clean up: pop answers table
    lua_pop(L, 1);
    return 0;
}

// Opcode 0006
// Removes a list of answers from the conversation system. The list can be just one answer.
static int LuaRemoveAnswers(lua_State *L)
{
    if (!g_ConversationState) {
        return luaL_error(L, "ConversationState not initialized");
    }
    if (g_LuaDebug) NPCDebugPrint("LUA: remove_answers called");
    // Check stack for input argument
    if (lua_gettop(L) < 1)
    {
        return luaL_error(L, "Expected at least one argument");
    }

    // Get or create global answers table
    lua_getglobal(L, "answers");
    if (!lua_istable(L, -1))
    {
        lua_pop(L, 1);
        lua_newtable(L);
        lua_setglobal(L, "answers");
        lua_setglobal(L, "answers");
        lua_getglobal(L, "answers");
    }
    if (!lua_istable(L, -1))
    {
        return luaL_error(L, "Failed to create answers table");
    }

    // Store answers table index
    int answers_idx = lua_gettop(L);
    int len = lua_rawlen(L, answers_idx);

    // Check type of first argument
    int type = lua_type(L, 1);
    if (type == LUA_TSTRING)
    {
        // Single string: add it directly
        const char *answer = luaL_checkstring(L, 1);
        lua_pushstring(L, answer);
        if (!lua_istable(L, answers_idx))
        {
            return luaL_error(L, "Answers table lost at index %d", answers_idx);
        }
        lua_rawseti(L, answers_idx, len + 1);
        NPCDebugPrint("Removing answer " + string(answer));  // Lua debug messages go to npcdebug.log
        g_ConversationState->RemoveAnswer(answer);
}
    else if (type == LUA_TTABLE)
    {
        // Table: iterate over elements and add strings
        int table_len = lua_rawlen(L, 1);
        for (int i = 1; i <= table_len; ++i)
        {
            lua_rawgeti(L, 1, i); // Push table[i]
            if (lua_isstring(L, -1))
            {
                const char *answer = lua_tostring(L, -1);
                lua_pushstring(L, answer); // Push copy for answers table
                if (!lua_istable(L, answers_idx))
                {
                    return luaL_error(L, "Answers table lost at index %d", answers_idx);
                }
                g_ConversationState->RemoveAnswer(answer);
                NPCDebugPrint("Removing answer " + string(answer));  // Lua debug messages go to npcdebug.log
                lua_rawseti(L, answers_idx, len + 1);
                len++; // Increment for next insertion
            }
            else
            {
            }
            lua_pop(L, 1); // Pop table[i]
        }
    }
    else
    {
        return luaL_error(L, "Expected string or table, got %s", lua_typename(L, type));
    }

    // Clean up: pop answers table
    lua_pop(L, 1);
    return 0;
}

// Opcode 0007
static int LuaSaveAnswers(lua_State *L)
{
    if (!g_ConversationState) {
        return luaL_error(L, "ConversationState not initialized");
    }
    if (g_LuaDebug) NPCDebugPrint("LUA: save_answers called");
    g_ConversationState->SaveAnswers();
return 0;
}

// Opcode 0008
static int LuaRestoreAnswers(lua_State *L)
{
    if (!g_ConversationState) {
        return luaL_error(L, "ConversationState not initialized");
    }
    if (g_LuaDebug) NPCDebugPrint("LUA: restore_answers called");
    g_ConversationState->RestoreAnswers();
return 0;
}

// Opcode 000A
static int LuaGetAnswer(lua_State *L)
{
    if (!g_ConversationState) {
        return luaL_error(L, "ConversationState not initialized");
    }

    lua_getglobal(L, "answer");
    const char *selected_answer = lua_tostring(L, -1);
    lua_pop(L, 1);

    if (selected_answer && strlen(selected_answer) > 0)
    {
        NPCDebugPrint("LUA: get_answer called with " + string(selected_answer));
        lua_pushstring(L, selected_answer);

        // Clear the global answer after reading it so next get_answer() will yield
        lua_pushnil(L);
        lua_setglobal(L, "answer");
    }
    else
    {
        DebugPrint("Warning: get_answer called with no answer set, yielding");
        return lua_yield(L, 0);
    }
    return 1;
}

// Compare string - checks if player's answer matches the given string
static int LuaCmps(lua_State *L)
{
    // this implementation might have side-effects.
    // the scripts call this multiple times in a row, but presumably
    // we only want the player to actually answer once. so there might
    // be other places that need to clear the global last answer or
    // the user won't get prompted again the future when they need to be
    if (!g_ConversationState) {
        return luaL_error(L, "ConversationState not initialized");
    }

    // Get the comparison string argument
    const char *compare_str = luaL_checkstring(L, 1);

    // Get the global answer (without clearing it, unlike get_answer())
    lua_getglobal(L, "answer");
    const char *selected_answer = lua_tostring(L, -1);
    lua_pop(L, 1);

    // Compare (case-insensitive). Also match any additional string args
    // so cmps("a", "b", "c") is true when the answer equals any of them.
    bool matches = false;
    if (selected_answer)
    {
        std::string saString = selected_answer;
        std::transform(saString.begin(), saString.end(), saString.begin(),
            [](unsigned char c) { return std::tolower(c); });

        const int nargs = lua_gettop(L);
        for (int i = 1; i <= nargs; ++i)
        {
            if (!lua_isstring(L, i))
                continue;
            const char* candidate = lua_tostring(L, i);
            if (!candidate)
                continue;
            std::string csString = candidate;
            std::transform(csString.begin(), csString.end(), csString.begin(),
                [](unsigned char c) { return std::tolower(c); });
            if (csString == saString)
            {
                matches = true;
                break;
            }
        }
    }

    lua_pushboolean(L, matches);
    return 1;
}

// Opcode 000B
static int LuaAskYesNo(lua_State *L)
{
    if (g_inProximityUsecode)
    {
        lua_pushboolean(L, 0);
        return 1;
    }
    if (!g_ConversationState) {
        return luaL_error(L, "ConversationState not initialized");
    }
    if (g_LuaDebug) NPCDebugPrint("LUA: ask_yes_no called");

    // Create the yes/no step
    ConversationState::ConversationStep step;
    step.type = ConversationState::ConversationStepType::STEP_MULTIPLE_CHOICE;

    // Question is optional - if not provided, use empty string
    if (lua_gettop(L) >= 1 && lua_isstring(L, 1))
    {
        step.dialog = lua_tostring(L, 1);
    }
    else
    {
        step.dialog = "";
    }

    step.answers.push_back(U7Localization::Tr("Yes"));
    step.answers.push_back(U7Localization::Tr("No"));
    step.npcId = 0;
    step.frame = 0;
    g_ConversationState->AddStep(step);

    if (g_LuaDebug) NPCDebugPrint("LUA: ask_yes_no called with question: " + string(step.dialog));

    // Yield the coroutine
    return lua_yield(L, 0);
}

static int LuaSelectPartyMemberByName(lua_State *L)
{
    if (!g_ConversationState)
    {
        return luaL_error(L, "ConversationState not initialized");
    }
    if (g_LuaDebug) NPCDebugPrint("LUA: choose_party_member_by_name");

    // Create the yes/no step
    ConversationState::ConversationStep step;
    step.type = ConversationState::ConversationStepType::STEP_MULTIPLE_CHOICE;
    step.dialog =  luaL_checkstring(L, 1);;
    step.answers.push_back(g_Player->GetPlayerName());
    for (int i = 1; i < g_Player->GetPartyMemberNames().size(); ++i)
    {
        step.answers.push_back(g_Player->GetPartyMemberNames()[i]);
    }
    step.npcId = 0;
    step.frame = 0;
    g_ConversationState->AddStep(step);

    // Yield the coroutine
    return lua_yield(L, 0);
}

// Presents answer choices without a question prompt
// All elements in the table are treated as answer choices
static int LuaAskAnswer(lua_State *L)
{
    if (g_inProximityUsecode)
    {
        lua_pushstring(L, "");
        return 1;
    }
    if (!g_ConversationState)
    {
        return luaL_error(L, "ConversationState not initialized");
    }
    if (g_LuaDebug) NPCDebugPrint("LUA: ask_answer called");

    // Validate that we got a table as first argument
    if (!lua_istable(L, 1))
    {
        return luaL_error(L, "ask_answer: expected table as first argument, got %s",
                         lua_typename(L, lua_type(L, 1)));
    }

    ConversationState::ConversationStep step;
    step.type = ConversationState::ConversationStepType::STEP_MULTIPLE_CHOICE;
    step.dialog = ""; // No question, just answers

    // Table: iterate over elements and add all as answers
    int table_len = lua_rawlen(L, 1);
    for (int i = 1; i <= table_len; ++i)
    {
        lua_rawgeti(L, 1, i); // Push table[i]
        if (lua_isstring(L, -1))
        {
            const char *answer = lua_tostring(L, -1);
            if (answer == nullptr)
            {
                lua_pop(L, 1);
                return luaL_error(L, "ask_answer: lua_tostring returned nullptr at index %d", i);
            }
            step.answers.push_back(answer);
    }
        else
        {
            std::cout << "Warning: Non-string element at index " << i << " ignored\n";
        }
        lua_pop(L, 1); // Pop table[i]
    }

    std::reverse(step.answers.begin(), step.answers.end());
    step.npcId = 0;
    step.frame = 0;
    g_ConversationState->AddStep(step);

    // Yield the coroutine
    return lua_yield(L, 0);
}

static int LuaAskMultipleChoice(lua_State *L)
{
    if (g_inProximityUsecode)
    {
        lua_pushstring(L, "");
        return 1;
    }
    if (!g_ConversationState)
    {
        return luaL_error(L, "ConversationState not initialized");
    }
    if (g_LuaDebug) NPCDebugPrint("LUA: ask_multiple_choice called");

    // Validate that we got a table as first argument
    if (!lua_istable(L, 1))
    {
        return luaL_error(L, "ask_multiple_choice: expected table as first argument, got %s",
                         lua_typename(L, lua_type(L, 1)));
    }

    ConversationState::ConversationStep step;
    step.type = ConversationState::ConversationStepType::STEP_MULTIPLE_CHOICE;


    // Create the yes/no step
    // Table: iterate over elements and add strings
    int table_len = lua_rawlen(L, 1);
    for (int i = 1; i <= table_len; ++i)
    {
        lua_rawgeti(L, 1, i); // Push table[i]
        if (lua_isstring(L, -1))
        {
            const char *answer = lua_tostring(L, -1);
            if (answer == nullptr)
            {
                lua_pop(L, 1);
                return luaL_error(L, "ask_multiple_choice: lua_tostring returned nullptr at index %d", i);
            }
            if (i == 1) // Question
            {
                step.dialog = answer;
            }
            else
            {
                step.answers.push_back(answer);
            }
    }
        else
        {
            std::cout << "Warning: Non-string element at index " << i << " ignored\n";
        }
        lua_pop(L, 1); // Pop table[i]
    }

    std::reverse(step.answers.begin(), step.answers.end());
    step.npcId = 0;
    step.frame = 0;
    g_ConversationState->AddStep(step);

    // Yield the coroutine
    return lua_yield(L, 0);
}

//  This is a custom version of multiple-choice that returns
//  an array index instead of a string.  This makes it
//  easier to run stores inside the conversation system.
static int LuaGetPurchaseOption(lua_State *L)
{
    if (!g_ConversationState)
    {
        return luaL_error(L, "ConversationState not initialized");
    }
    if (g_LuaDebug) NPCDebugPrint("LUA: get_purchase_option called");

    ConversationState::ConversationStep step;
    step.type = ConversationState::ConversationStepType::STEP_GET_PURCHASE_OPTION;


    // Create the yes/no step
    // Table: iterate over elements and add strings
    int table_len = lua_rawlen(L, 1);
    for (int i = 1; i <= table_len; ++i)
    {
        lua_rawgeti(L, 1, i); // Push table[i]
        if (lua_isstring(L, -1))
        {
            const char *answer = lua_tostring(L, -1);
            if (i == 1) // Question
            {
                step.dialog = answer;
            }
            else
            {
                step.answers.insert(step.answers.begin(), answer);
            }
    }
        else
        {
            std::cout << "Warning: Non-string element at index " << i << " ignored\n";
        }
        lua_pop(L, 1); // Pop table[i]
    }

    step.npcId = 0;
    step.frame = 0;
    g_ConversationState->AddStep(step);

    // Yield the coroutine
    return lua_yield(L, 0);
}

// Opcode 000C
// Pops up a modal dialog allowing the player to enter a number with a slider.
static int LuaAskNumber(lua_State *L)
{
    if (g_inProximityUsecode)
    {
        lua_pushinteger(L, 0);
        return 1;
    }
    if (!g_ConversationState)
    {
        return luaL_error(L, "ConversationState not initialized");
    }
    if (g_LuaDebug) NPCDebugPrint("LUA: ask_number called");

    ConversationState::ConversationStep step;
    step.type = ConversationState::ConversationStepType::STEP_GET_AMOUNT_FROM_NUMBER_BAR;
    step.dialog = lua_tostring(L, 1);;
    step.data.clear();
    step.data.push_back(luaL_checkinteger(L, 2));;
    step.data.push_back(luaL_checkinteger(L, 3));;
    step.data.push_back(luaL_checkinteger(L, 4));;
    step.data.push_back(luaL_optinteger(L, 5, 0));

    step.npcId = 0;
    step.frame = 0;
    g_ConversationState->AddStep(step);

    // Yield the coroutine
    return lua_yield(L, 0);
}

// Opcode 0033
static int LuaObjectSelectModal(lua_State *L)
{
    if (g_LuaDebug) NPCDebugPrint("LUA: object_select_modal called");

    if (g_StateMachine->GetCurrentState() == STATE_MAINSTATE)
    {
        auto* main = dynamic_cast<MainState*>(g_StateMachine->GetState(STATE_MAINSTATE));
        if (main)
        {
            const int forced = main->TakeForcedSpellTarget();
            if (forced > 0)
            {
                // Scripts expect a position/object table from modal select; return object id
                // the same way click_on_item does for combat forced targets.
                lua_pushinteger(L, forced);
                return 1;
            }
            main->StartObjectSelectionMode();
            main->SetLuaFunction(g_ScriptingSystem->m_currentScript);
        }
    }

    return lua_yield(L, 0);
}

// Opcode 000D
static int LuaSetObjectShape(lua_State *L)
{
    if (g_LuaDebug) NPCDebugPrint("LUA: set_object_shape called");
    int object_id = luaL_checkinteger(L, 1);
    int shape = luaL_checkinteger(L, 2);
    U7Object *object = GetObjectFromID(object_id);
    if (!object || shape < 0 || shape >= 1024)
        return 0;

    // Clear any active bark referencing this object to prevent crash when shapeData changes
    if (g_mainState && g_mainState->m_barkObject == object)
        g_mainState->ClearBarks();

    // If the current object is a door, mark the new shape as a door too
    // This fixes doors that change shape when opened/closed
    bool wasDoor = object->m_objectData && object->m_objectData->m_isDoor;

    // Keep the object's live frame (not shapetable metadata) and update m_ObjectType.
    const int previousShape = object->m_ObjectType;
    int currentFrame = object->m_Frame;
    if (currentFrame < 0 || currentFrame >= 32)
        currentFrame = 0;

    object->m_ObjectType = shape;
    object->m_Frame = currentFrame;
    object->m_shapeData = &g_shapeTable[shape][currentFrame];
    object->m_objectData = &g_objectDataTable[shape];
    object->m_drawType = object->m_shapeData->GetDrawType();
    // Morphs like locked chest 522→800 must keep (or gain) container status from TFA.
    if (IsTfaContainerShape(object->m_objectData))
        object->m_isContainer = true;
    // Lit↔unlit: refresh anim. Morphing onto an extinguish mesh (595 torch, 535
    // spent sconce) plays Extinguish-armatureAction once, then holds the last frame.
    // Leave Scripted alone while a usecode array still owns the object.
    if (object->GetAnimMode() != ObjectAnimMode::Scripted)
    {
        const bool shapeChanged = (previousShape != shape);
        RaylibModel* mesh = object->m_shapeData ? object->m_shapeData->m_customMesh : nullptr;
        const bool extinguishMesh = mesh
            && mesh->HasAnimation("Extinguish-armatureAction")
            && object->m_objectData
            && !object->m_objectData->m_isLightSource
            && !object->m_objectData->m_isAnimated;
        if (shapeChanged && extinguishMesh)
            object->BeginMeshExtinguishOneShot();
        else
            object->ApplyDefaultAnimMode();
    }
    object->SetPos(object->GetPos());

    // Propagate door flag to new shape
    if (wasDoor)
    {
        g_objectDataTable[shape].m_isDoor = true;
    }

    // Always refresh ground-cost stamps around the footprint. Metal walls (876)
    // bake as impassable; when they open/sink to 935 the old stamps must clear
    // or drive + pathfinding still treat the doorway as blocked.
    {
        const int radius = 4;
        NotifyPathfindingGridUpdate((int)object->m_Pos.x, (int)object->m_Pos.z, radius);
    }

    return 0;
}

// tour_light_all(x, z, radius) -> count. Lights every unlit lamppost, candle,
// sconce and torch within radius tiles of (x, z), as using each one would.
static int LuaTourLightAll(lua_State *L)
{
    const float x = (float)luaL_checknumber(L, 1);
    const float z = (float)luaL_checknumber(L, 2);
    const float radius = (float)luaL_checknumber(L, 3);
    // Unlit shape -> lit shape (the lit ones are TFA light sources).
    static const std::pair<int, int> kLights[] = {
        { 889, 526 },   // lamppost
        { 336, 338 },   // candle
        { 481, 435 },   // sconce
        { 595, 701 },   // torch
    };
    std::vector<std::pair<int, int>> toLight;
    const int c0x = std::max(0, (int)((x - radius) / 16.0f)), c1x = std::min(191, (int)((x + radius) / 16.0f));
    const int c0z = std::max(0, (int)((z - radius) / 16.0f)), c1z = std::min(191, (int)((z + radius) / 16.0f));
    for (int cx = c0x; cx <= c1x; ++cx)
        for (int cz = c0z; cz <= c1z; ++cz)
            for (U7Object* object : g_chunkObjectMap[cx][cz])
            {
                if (!object || object->m_isContained || object->GetIsDead())
                    continue;
                if (std::fabs(object->m_Pos.x - x) > radius || std::fabs(object->m_Pos.z - z) > radius)
                    continue;
                for (const auto& [unlit, lit] : kLights)
                    if (object->m_ObjectType == unlit)
                        toLight.push_back({ (int)object->m_ID, lit });
            }
    // Same path as set_object_shape (animation, pathfinding refresh).
    for (const auto& [id, lit] : toLight)
    {
        lua_settop(L, 0);
        lua_pushinteger(L, id);
        lua_pushinteger(L, lit);
        LuaSetObjectShape(L);
    }
    lua_settop(L, 0);
    lua_pushinteger(L, (lua_Integer)toLight.size());
    return 1;
}

// Opcode 0011
static int LuaGetObjectShape(lua_State *L)
{
    if (g_LuaDebug) NPCDebugPrint("LUA: get_object_shape called");
    int object_id = luaL_checkinteger(L, 1);
    U7Object *object = GetObjectFromID(object_id);
    if (!object)
    {
        lua_pushinteger(L, 0);
        return 1;
    }
    // Prefer live object type — shapeData metadata can desync after frame/shape changes.
    lua_pushinteger(L, object->m_ObjectType);
    return 1;
}

// Opcode 0012
static int LuaGetObjectFrame(lua_State *L)
{
    if (g_LuaDebug) NPCDebugPrint("LUA: get_object_frame called");
    int object_id = luaL_checkinteger(L, 1);
    U7Object *object = GetObjectFromID(object_id);
    if (!object)
    {
        lua_pushinteger(L, 0);
        return 1;
    }
    // Must use m_Frame (runtime lock/open state), not ShapeData::m_frame from shapetable.dat.
    lua_pushinteger(L, object->m_Frame);
    return 1;
}

// Opcode 0013
static int LuaSetObjectFrame(lua_State *L)
{
    if (g_LuaDebug) NPCDebugPrint("LUA: set_object_frame called");
    int object_id = luaL_checkinteger(L, 1);
    int frame = luaL_checkinteger(L, 2);
    U7Object *object = GetObjectFromID(object_id);
    if (object)
    {
        object->SetAbsoluteFrame(frame);
    }
    return 0;
}

// Get object position (returns x, y, z)
static int LuaGetObjectPosition(lua_State *L)
{
    if (g_LuaDebug) NPCDebugPrint("LUA: get_object_position called");
    int object_id = luaL_checkinteger(L, 1);
    U7Object *object = GetObjectFromID(object_id);
    if (object)
    {
        // Named fields for hand-written scripts + 1-based array indices for
        // decompiled usecode (aidx(pos, 1/2/3) / update_last_created({x,y,z})).
        lua_newtable(L);
        lua_pushnumber(L, object->m_Pos.x);
        lua_setfield(L, -2, "x");
        lua_pushnumber(L, object->m_Pos.y);
        lua_setfield(L, -2, "y");
        lua_pushnumber(L, object->m_Pos.z);
        lua_setfield(L, -2, "z");
        lua_pushnumber(L, object->m_Pos.x);
        lua_rawseti(L, -2, 1);
        lua_pushnumber(L, object->m_Pos.y);
        lua_rawseti(L, -2, 2);
        lua_pushnumber(L, object->m_Pos.z);
        lua_rawseti(L, -2, 3);
        return 1;
    }
    return 0;
}

// Set object position
static int LuaSetObjectPosition(lua_State *L)
{
    if (g_LuaDebug) NPCDebugPrint("LUA: set_object_position called");
    int object_id = luaL_checkinteger(L, 1);
    float x = luaL_checknumber(L, 2);
    float y = luaL_checknumber(L, 3);
    float z = luaL_checknumber(L, 4);
    U7Object *object = GetObjectFromID(object_id);
    if (object)
    {
        object->SetPos({x, y, z});
    }
    return 0;
}

// NOTE: LuaFindNearbyObjects removed - not needed for single door implementation
// Double door support can be added back later if needed
static int LuaFindObjectTypeNearNPC(lua_State *L)
{
    int npc_id = luaL_checknumber(L, 1);
    int shape = luaL_checknumber(L, 2);
    int max_distance = luaL_checknumber(L, 3);

    lua_newtable(L);  // Create result table

    Vector3 npc_pos = g_objectList[g_NPCData[npc_id]->m_objectID]->m_Pos;
    int table_index = 1;

    // Search all objects for matches near the avatar
    for (const auto& pair : g_objectList)
    {
        int candidate_id = pair.first;
        U7Object* candidate = pair.second.get();

        // Skip if shape doesn't match (or shape == -1 for any object)
        if (shape != -1 && candidate->m_ObjectType != shape)
            continue;

        // Calculate distance from player
        Vector3 candidate_pos = candidate->GetPos();
        int dx = (int)abs(candidate_pos.x - npc_pos.x);
        int dz = (int)abs(candidate_pos.z - npc_pos.z);
        int distance = (dx > dz) ? dx : dz;  // Chebyshev distance

        // Add to result table if within range
        if (distance <= max_distance)
        {
            lua_pushinteger(L, pair.first);
        }
    }

    return 1;
}

// Opcode 0014
static int LuaGetObjectQuality(lua_State *L)
{
    int object_id = luaL_checkinteger(L, 1);
    U7Object* object = GetObjectFromID(object_id);
    if (!object)
    {
        lua_pushinteger(L, 0);
        return 1;
    }
    if (g_LuaDebug)
        NPCDebugPrint("LUA: get_object_quality id=" + to_string(object_id) +
            " quality=" + to_string(object->m_Quality));
    lua_pushinteger(L, object->m_Quality);
    return 1;
}

static int LuaSetObjectQuality(lua_State *L)
{
    if (g_LuaDebug) NPCDebugPrint("LUA: set_object_quality called");
    int object_id = luaL_checkinteger(L, 1);
    int quality = luaL_checkinteger(L, 2);
    GetObjectFromID(object_id)->m_Quality = quality;
    return 0;
}

// NPC number from any usecode-style reference: 356 / -356 = Avatar, -N = NPC N,
// N = NPC N, or the world object id of an NPC (what get_npc_name returns).
static int ResolveNpcNumber(int ref)
{
    if (ref == 356 || ref == -356)
        return 0;
    if (ref < 0 && ref > -256)
        return -ref;
    if (g_NPCData.find(ref) != g_NPCData.end())
        return ref;
    for (const auto& entry : g_NPCData)
    {
        if (entry.second && entry.second->m_objectID == ref)
            return entry.first;
    }
    return ref;
}

// Opcode 0020
static int LuaGetNPCProperty(lua_State *L)
{
    if (g_LuaDebug) NPCDebugPrint("LUA: get_npc_property called");
    int npc_id = luaL_checkinteger(L, 1);
    int property_id = luaL_checkinteger(L, 2);

    npc_id = ResolveNpcNumber(npc_id);

    // Property IDs: 0=strength, 1=dexterity, 2=intelligence, 3=health, 4=combat, 5=mana, 6=magic, 7=training, 8=exp, 9=food_level, 10=sex_flag
    int value = 0;

    if (g_NPCData.find(npc_id) != g_NPCData.end())
    {
        NPCData* npc = g_NPCData[npc_id].get();
        switch (property_id)
        {
            case 0: value = npc->str; break;           // strength
            case 1: value = npc->dex; break;           // dexterity
            case 2: value = npc->iq; break;            // intelligence
            case 3:                                    // health (current HP on the NPC object)
            {
                auto it = g_objectList.find(npc->m_objectID);
                value = (it != g_objectList.end() && it->second) ? int(it->second->m_hp) : npc->str;
                break;
            }
            case 4: value = npc->combat; break;        // combat
            case 5:                                    // mana (current; max is magic)
            {
                auto it = g_objectList.find(npc->m_objectID);
                value = (it != g_objectList.end() && it->second) ? int(it->second->m_mana) : 0;
                break;
            }
            case 6: value = npc->magic; break;         // magic (max mana)
            case 7: value = npc->training; break;      // training
            case 8: value = npc->xp; break;            // experience
            case 9: value = npc->food; break;          // food level
            case 10: value = (npc->type >> 0) & 1; break; // sex flag (bit 0 of type)
            default: value = 0; break;
        }
    }

    // The Avatar's stats and training points live on the player record
    // (stats screen, trainers); read them from there so everything agrees.
    if (npc_id == 0 && g_Player)
    {
        switch (property_id)
        {
            case 0: value = g_Player->GetStr(); break;
            case 1: value = g_Player->GetDex(); break;
            case 2: value = g_Player->GetInt(); break;
            case 4: value = g_Player->GetCombat(); break;
            case 6: value = g_Player->GetMagic(); break;
            case 7: value = g_Player->GetTrainingPoints(); break;
            default: break;
        }
    }

    lua_pushinteger(L, value);
    return 1;
}

// Opcode 0021
static int LuaSetNPCProperty(lua_State *L)
{
    if (g_LuaDebug) NPCDebugPrint("LUA: set_npc_property called");
    int npc_id = luaL_checkinteger(L, 1);
    int property_id = luaL_checkinteger(L, 2);
    int value = luaL_checkinteger(L, 3);

    npc_id = ResolveNpcNumber(npc_id);

    if (g_NPCData.find(npc_id) != g_NPCData.end())
    {
        NPCData* npc = g_NPCData[npc_id].get();
        switch (property_id)
        {
            case 0: npc->str = value; break;           // strength
            case 1: npc->dex = value; break;           // dexterity
            case 2: npc->iq = value; break;            // intelligence
            case 3:                                    // health (current HP)
            {
                auto it = g_objectList.find(npc->m_objectID);
                if (it != g_objectList.end() && it->second)
                {
                    it->second->m_hp = float(value);
                    // Heal / Great Heal can bring a KO'd NPC back to HP >= 1.
                    it->second->TryWakeFromHealing();
                }
                break;
            }
            case 4: npc->combat = value; break;        // combat
            case 5:                                    // mana (current)
            {
                auto it = g_objectList.find(npc->m_objectID);
                if (it != g_objectList.end() && it->second)
                    it->second->m_mana = float(value);
                break;
            }
            case 6: npc->magic = value; break;         // magic (max mana)
            case 7: npc->training = value; break;      // training
            case 8: SetNPCExperience(npc_id, value); break; // experience (applies level-ups)
            case 9:                                    // food level
                npc->food = static_cast<unsigned char>(std::clamp(value, 0, kMaxFood));
                break;
            case 10:                                   // sex flag
                npc->type = (npc->type & ~1) | (value & 1);
                break;
        }
    }

    // Keep the player record (stats screen, trainers) in step for the Avatar.
    if (npc_id == 0 && g_Player)
    {
        switch (property_id)
        {
            case 0: g_Player->SetStr(value); break;
            case 1: g_Player->SetDex(value); break;
            case 2: g_Player->SetInt(value); break;
            case 4: g_Player->SetCombat(value); break;
            case 6: g_Player->SetMagic(value); break;
            case 7: g_Player->SetTrainingPoints(value); break;
            default: break;
        }
    }

    return 0;
}

// Usecode set_npc_prop(npc, 8, delta): add_npc_experience(npc, delta).
// Adds delta / 2, like the original, and applies level-ups.
static int LuaAddNPCExperience(lua_State *L)
{
    int npc_id = (int)luaL_checkinteger(L, 1);
    int delta = (int)luaL_checkinteger(L, 2);
    if (npc_id == 356 || npc_id == -356)
        npc_id = 0;
    else if (npc_id < 0 && npc_id > -256)
        npc_id = -npc_id;
    AddNPCExperienceFromUsecode(npc_id, delta);
    if (g_LuaDebug)
        NPCDebugPrint("LUA: add_npc_experience npc=" + to_string(npc_id) + " delta=" + to_string(delta));
    return 0;
}

// Opcode 0023
static int LuaGetPartyMemberNames(lua_State *L)
{
    if (g_LuaDebug) NPCDebugPrint("LUA: get_party_members called");
    lua_newtable(L);
    vector<string> party_members = g_Player->GetPartyMemberNames();
    for (size_t i = 0; i < party_members.size(); ++i)
    {
        string text = "Party member: " + party_members[i];
        cout << "Lua console: " << text << "\n";
        if (g_LuaDebug) DebugPrint(text);
        lua_pushstring(L, party_members[i].c_str());
        lua_rawseti(L, -2, i + 1);
    }
    return 1;
}

// Opcode 0027
static int LuaGetPlayerName(lua_State *L)
{
    if (g_LuaDebug) NPCDebugPrint("LUA: get_player_name called");
    lua_pushstring(L, g_Player->GetPlayerName().c_str());
    return 1;
}

// Opcode 002A
// Forward decls used by get_container_objects (defined with party-item helpers below).
static U7Object* ResolvePartyMemberObject(int partyNpcId);
static U7Object* GetPartyMemberBackpack(int partyNpcId);
static int AddUnitsToContainer(U7Object* container, int shape, int frame, int quality, int count);
static int GivePartyItems(int shape, int frame, int quality, int count, std::vector<int>& recipients);
static void SetStackQuantity(U7Object* item, int quantity);

// Resolve a container ref from usecode: world object id, or NPC id → backpack/NPC.
// 356/-356 = avatar; 357/-357 = party (search avatar backpack as primary — callers that
// need every party member should iterate; count_objects/get_container_objects use this).
static U7Object* ResolveContainerForSearch(int containerId)
{
    int absId = containerId < 0 ? -containerId : containerId;
    if (absId == 356 || absId == 357)
    {
        // Party / avatar → prefer Avatar backpack.
        U7Object* backpack = GetPartyMemberBackpack(0);
        if (backpack)
            return backpack;
        return ResolvePartyMemberObject(0);
    }

    if (containerId < 0)
    {
        // Usecode NPC id: -N = NPC N
        int npcId = -containerId;
        U7Object* backpack = GetPartyMemberBackpack(npcId);
        if (backpack)
            return backpack;
        return ResolvePartyMemberObject(npcId);
    }

    // Prefer equipped backpack when the id is a party NPC.
    if (containerId <= 255)
    {
        U7Object* backpack = GetPartyMemberBackpack(containerId);
        if (backpack)
            return backpack;
        U7Object* npcObj = ResolvePartyMemberObject(containerId);
        if (npcObj)
            return npcObj;
    }

    return GetObjectFromID(containerId);
}

static bool IsPartyContainerRef(int containerId)
{
    const int absId = containerId < 0 ? -containerId : containerId;
    return absId == 357;
}

static void CollectMatchingFromContainer(U7Object* container, const ContItemsArgs& args,
                                         std::vector<int>& outIds)
{
    if (!container)
        return;
    for (int item_id : container->m_inventory)
    {
        U7Object* item = GetObjectFromID(item_id);
        if (!item)
            continue;
        if (!MatchesShapeQualityFrame(item->m_ObjectType, item->m_Quality, item->m_Frame,
                                     args.shape, args.quality, args.frame))
            continue;
        outIds.push_back(item_id);
    }
}

static void CollectMatchingFromParty(const ContItemsArgs& args, std::vector<int>& outIds)
{
    if (!g_Player)
        return;
    // Avatar first, then companions.
    std::vector<int> order = {0};
    for (int id : g_Player->GetPartyMemberIds())
    {
        if (id != 0)
            order.push_back(id);
    }
    for (int npcId : order)
    {
        U7Object* backpack = GetPartyMemberBackpack(npcId);
        CollectMatchingFromContainer(backpack, args, outIds);
    }
}

// Exult get_cont_items / Lua get_container_objects.
// Decompiler order (all current call sites): (frame, quality, shape, container)
// Exult order: (container, shape, quality, frame)
// Returns nil if no matches (falsy); else 1-based array of object ids (truthy).
static int LuaGetContainerObjects(lua_State *L)
{
    ContItemsArgs args = ParseContItemsArgs(L);
    if (g_LuaDebug || args.containerId < 0)
    {
        NPCDebugPrint(std::string("LUA: get_container_objects ") + ContItemsArgsToString(args));
    }

    std::vector<int> matches;
    if (IsPartyContainerRef(args.containerId))
        CollectMatchingFromParty(args, matches);
    else
        CollectMatchingFromContainer(ResolveContainerForSearch(args.containerId), args, matches);

    if (matches.empty())
    {
        lua_pushnil(L);
        return 1;
    }

    lua_newtable(L);
    for (size_t i = 0; i < matches.size(); ++i)
    {
        lua_pushinteger(L, matches[i]);
        lua_rawseti(L, -2, (int)i + 1);
    }
    return 1;
}

// Opcode 002E
static int LuaPlayMusic(lua_State *L)
{
    if (g_LuaDebug) NPCDebugPrint("LUA: play_music called");
    int track = luaL_checkinteger(L, 1);
    if (lua_gettop(L) >= 2)
        (void)luaL_optinteger(L, 2, 0);
    if (g_SoundSystem)
        g_SoundSystem->PlayMusic(BuildU7MusicPath(track));
    return 0;
}

// Opcode 002F
static int LuaNPCIDInParty(lua_State *L)
{
    if (g_LuaDebug) NPCDebugPrint("LUA: npc_id_in_party called");
    int npc_id = luaL_checkinteger(L, 1);
    // Decompiled BG scripts often pass negative NPC ids (Exult-style).
    if (npc_id < 0 && npc_id > -256)
        npc_id = -npc_id;
    bool in_party = g_Player && g_Player->NPCIDInParty(npc_id);
    lua_pushboolean(L, in_party);
    return 1;
}

static int LuaNPCNameInParty(lua_State *L)
{
    if (g_LuaDebug) NPCDebugPrint("LUA: npc_name_in_party called");
    const char* text = luaL_checkstring(L, 1);
    bool in_party = g_Player->NPCNameInParty(text);
    lua_pushboolean(L, in_party);
    return 1;
}

// Opcode 0038
static int LuaGetTimeHour(lua_State *L)
{
    if (g_LuaDebug) NPCDebugPrint("LUA: get_time_hour called");
    lua_pushinteger(L, g_hour);
    return 1;
}

// Opcode 0039
static int LuaGetTimeMinute(lua_State *L)
{
    if (g_LuaDebug) NPCDebugPrint("LUA: get_time_minute called");
    lua_pushinteger(L, g_minute);
    return 1;
}

// Opcode 0040
// The ported scripts often pass an NPC number (12, or usecode's -12) or the
// Avatar's 356 where an object id is expected. Objects with ids below 256 are
// scenery on the map's west edge, never a script's target, so numbers in that
// range are taken as NPCs. 0 stays 0: in usecode it means no object.
static int ResolveScriptObjectRef(int ref)
{
    int npcRef = ref;
    if (npcRef == 356 || npcRef == -356)
        npcRef = 0;
    else if (npcRef == 0 || npcRef <= -256 || npcRef >= 256)
        return ref;
    auto it = g_NPCData.find(npcRef < 0 ? -npcRef : npcRef);
    if (it == g_NPCData.end() || !it->second)
        return ref;
    return it->second->m_objectID;
}

static int LuaBark(lua_State *L)
{
    int objectref = luaL_checkinteger(L, 1);
    const char *text = luaL_checkstring(L, 2);
    if (g_LuaDebug) NPCDebugPrint("LUA: bark called with object " + to_string(objectref) + " text: " + string(text));

    // NPC numbers and 356 name NPCs and the Avatar (ResolveScriptObjectRef).
    U7Object* target = GetObjectFromID(ResolveScriptObjectRef(objectref));

    if (target && g_StateMachine->GetCurrentState() == STATE_MAINSTATE)
    {
        dynamic_cast<MainState*>(g_StateMachine->GetState(STATE_MAINSTATE))->Bark(target, text);
    }
    return 0;
}

static int LuaBarkNPC(lua_State *L)
{
    int npc_id = luaL_checkinteger(L, 1);
    const char *text = luaL_checkstring(L, 2);
    auto it = g_NPCData.find(npc_id);
    if (it == g_NPCData.end() || !it->second)
        return 0;
    if (g_LuaDebug) NPCDebugPrint("LUA: bark_npc called with NPC " + string(it->second->name) + " text: " + string(text));
    if (g_StateMachine->GetCurrentState() == STATE_MAINSTATE)
    {
        dynamic_cast<MainState*>(g_StateMachine->GetState(STATE_MAINSTATE))->Bark(GetObjectFromID(it->second->m_objectID), text);
    }
    return 0;
}

// Opcode 005A
static int LuaIsAvatarFemale(lua_State *L)
{
    if (g_LuaDebug) NPCDebugPrint("LUA: is_player_female called");
    bool is_female = !g_Player->GetIsMale();
    lua_pushboolean(L, is_female);
    return 1;
}

static int LuaMove(lua_State *L)
{
    int x = luaL_checkinteger(L, 1);
    int y = luaL_checkinteger(L, 2);
    cout << "Move to (" << x << ", " << y << ")\n";

    // Basic movement - would move current object or player to position
    // In full implementation, would move object with pathfinding
    if (g_Player)
    {
        Vector3 currentPos = g_Player->GetAvatarObject()->GetPos();
        g_Player->GetAvatarObject()->SetPos({(float)x, currentPos.y, (float)y});
    }

    return 0;
}

static int LuaGetFlag(lua_State *L)
{
    int flag_id = luaL_checkinteger(L, 1);
    bool value = g_ScriptingSystem->GetFlag(flag_id);
    DebugPrint("Getting Lua flag " + to_string(flag_id) + ", value is " + to_string(value));
    lua_pushboolean(L, value);
    return 1;
}

static int LuaArmSeance(lua_State *L)
{
    (void)L;
    ArmSeanceDeadline();
    return 0;
}

static int LuaEndSeance(lua_State *L)
{
    (void)L;
    EndSeance();
    return 0;
}

static int LuaSetFlag(lua_State *L)
{
    int flag_id = luaL_checkinteger(L, 1);
    bool value = lua_toboolean(L, 2);
    DebugPrint("Setting Lua flag " + to_string(flag_id) + " to " + to_string(value));
    g_ScriptingSystem->SetFlag(flag_id, value);
    return 0;
}

static int LuaGetStat(lua_State *L)
{
    int object_id = luaL_checkinteger(L, 1);
    int stat_id = luaL_checkinteger(L, 2);
    int value = 0; // TODO: g_Player->GetStat(object_id, stat_id)
    lua_pushinteger(L, value);
    return 1;
}

static int LuaSetStat(lua_State *L)
{
    int object_id = luaL_checkinteger(L, 1);
    int stat_id = luaL_checkinteger(L, 2);
    int value = luaL_checkinteger(L, 3);
    // TODO: g_Player->SetStat(object_id, stat_id, value)
    return 0;
}

static int LuaBuyObject(lua_State *L)
{
    const char *prefix = luaL_checkstring(L, 1);
    int object_id = luaL_checkinteger(L, 2);
    int quantity = luaL_checkinteger(L, 3);
    int price = luaL_checkinteger(L, 4);
    const char *object_name = luaL_checkstring(L, 5);
    int result = 0; // 1=success, 2=can't carry, 3=no gold

    // if (g_Player->GetGold() >= price * quantity && g_Player->CanCarry(object_id, quantity))
    // {
    //     g_Player->AddObject(object_id, quantity);
    //     g_Player->SpendGold(price * quantity);
    //     result = 1;
    // }
    // else if (!g_Player->CanCarry(object_id, quantity))
    // {
    //     result = 2;
    // }
    // else
    // {
    //     result = 3;
    // }

    lua_pushinteger(L, result);
    return 1;
}

static int LuaSpawnObject(lua_State *L)
{
    int shape = luaL_checkinteger(L, 1);
    int frame = luaL_checkinteger(L, 2);
    int x = luaL_checkinteger(L, 3);
    int y = luaL_checkinteger(L, 4);
    int z = luaL_checkinteger(L, 5);

    int spawned_id = GetNextID();
    AddObject(shape, frame, spawned_id, x, y, z);

    lua_pushinteger(L, spawned_id);
    return 1;
}

// Helper function to destroy an object by ID (shared logic)
static void DestroyObjectByID(int object_id)
{
    auto it = g_objectList.find(object_id);
    if (it == g_objectList.end() || !it->second)
    {
        if (g_LuaDebug)
        {
            DebugPrint("DestroyObjectByID: Object " + to_string(object_id) + " not found in object list");
        }
        return;
    }

    U7Object* obj = it->second.get();

    // A spell fire field stays armed until ExpireFireField drops its timer.
    // Hiding it alone leaves the id in the round list.
    const int shape = obj->m_shapeData ? obj->m_shapeData->m_shape : obj->m_ObjectType;
    if (shape == kFireFieldShape || shape == kEnergyFieldShape)
    {
        obj->ExpireFireField();
        return;
    }

    if (g_LuaDebug)
    {
        DebugPrint("DestroyObjectByID: Marking object " + to_string(object_id) + " as dead");
    }

    // If object is in a container, remove it from that container's inventory
    if (obj->m_containingObjectId != -1)
    {
        auto container_it = g_objectList.find(obj->m_containingObjectId);
        if (container_it != g_objectList.end() && container_it->second)
        {
            container_it->second->RemoveObjectFromInventory(object_id);
        }
    }

    // Notify pathfinding grid before deletion if this is a non-walkable object
    if (obj->m_objectData && obj->m_objectData->m_isNotWalkable)
    {
        NotifyPathfindingGridUpdate((int)obj->m_Pos.x, (int)obj->m_Pos.z);
    }

    // Clear any active bark referencing this object to prevent crash when drawing
    if (g_mainState && g_mainState->m_barkObject == obj)
        g_mainState->ClearBarks();

    // Mark object as dead and invisible for deferred deletion
    // The main update loop will remove it from chunk map and delete it
    // This prevents iterator invalidation when called during object updates
    if (g_SoundSystem)
    {
        g_SoundSystem->StopLoopingSoundEffect(object_id);
    }

    obj->SetIsDead(true);
    obj->m_Visible = false;
}

static int LuaDestroyObject(lua_State *L)
{
    int object_id = luaL_checkinteger(L, 1);
    DestroyObjectByID(object_id);
    return 0;
}

// Silent version of destroy_object - currently just calls the regular version
static int LuaDestroyObjectSilent(lua_State *L)
{
    return LuaDestroyObject(L);
}

// 0x005B | consume_object
// Consumes an object (typically food), applying its effects and destroying it
// Parameters: event_type (91 for eating), quantity (nutrition value), object_id, eater_id
static int LuaConsumeObject(lua_State *L)
{
    int event_type = luaL_checkinteger(L, 1);  // 91 = eating
    int quantity = luaL_checkinteger(L, 2);     // nutrition/healing amount
    int object_id = luaL_checkinteger(L, 3);    // the object to consume
    int eater_id = luaL_checkinteger(L, 4);     // the NPC eating the food

    if (g_LuaDebug)
    {
        NPCDebugPrint("LUA: consume_object called - Event: " + to_string(event_type) +
                   ", Quantity: " + to_string(quantity) +
                   ", Object ID: " + to_string(object_id) +
                   ", Eater ID: " + to_string(eater_id));
    }

    // TODO: Apply effects based on event_type and eater_id
    // For now, just destroy the object after consumption
    // Future: restore health/hunger for eater_id, play sound effects, etc.

    DestroyObjectByID(object_id);
    return 0;
}

static int LuaMoveObject(lua_State *L)
{
    int object_id = luaL_checkinteger(L, 1);
    int x = luaL_checkinteger(L, 2);
    int y = luaL_checkinteger(L, 3);
    int z = luaL_checkinteger(L, 4);
    cout << "Moving object ID " << object_id << " to (" << x << ", " << y << ", " << z << ")\n";
    g_objectList[object_id]->SetPos( {float(x), float(y), float(z)} );
    return 0;
}

static int LuaStopNPCSchedule(lua_State *L)
{
    int npc_id = luaL_checkinteger(L, 1);
    DebugPrint("stop_npc_schedule called, NPC ID " + to_string(npc_id));
    g_objectList[g_NPCData[npc_id].get()->m_objectID]->m_followingSchedule = false;
    return 0;
}

static int LuaStartNPCSchedule(lua_State *L)
{
    int npc_id = luaL_checkinteger(L, 1);
    DebugPrint("start_npc_schedule called, NPC ID " + to_string(npc_id));
    U7Object* npc = g_objectList[g_NPCData[npc_id].get()->m_objectID].get();
    if (npc)
    {
        npc->m_followingSchedule = true;
        // Re-enable mid-scene: pathfind to the schedule dest, don't inherit a wake-snap teleport.
        npc->m_scheduleWakeSnapPending = false;
        npc->m_lastSchedule = -1;
    }
    return 0;
}

static int LuaSetNPCPos(lua_State *L)
{
    int npc_id = luaL_checkinteger(L, 1);
    int x = luaL_checkinteger(L, 2);
    int y = luaL_checkinteger(L, 3);
    int z = luaL_checkinteger(L, 4);
    cout << "set_npc_pos called, moving NPC ID " << npc_id << " to (" << x << ", " << y << ", " << z << ")\n";
    g_objectList[g_NPCData[npc_id]->m_objectID].get()->SetPos( {float(x), float(y), float(z)});
    return 0;
}

static int LuaSetNPCDest(lua_State *L)
{
    int npc_id = luaL_checkinteger(L, 1);
    int x = luaL_checkinteger(L, 2);
    int y = luaL_checkinteger(L, 3);
    int z = luaL_checkinteger(L, 4);
    cout << "set_npc_dest called, setting " << npc_id << " destination to (" << x << ", " << y << ", " << z << ")\n";
    U7Object* npc = GetObjectFromID(g_NPCData[npc_id]->m_objectID);
    if (npc)
        npc->PathfindToDest({ float(x), float(y), float(z) });
    return 0;
}

// Total gold coins carried by the whole party.
static int LuaGetPartyGold(lua_State *L)
{
    lua_pushinteger(L, GetPartyGold());
    return 1;
}

static int LuaGetPartyMember(lua_State *L)
{
    // BG usecode often passes a negated NPC id (e.g. -2 for Spark). Positive
    // values are treated as 1-based party-slot index when in range.
    int index = luaL_checkinteger(L, 1);
    int npc_id = 0;
    if (index < 0)
    {
        npc_id = -index;
    }
    else
    {
        const auto& ids = g_Player->GetPartyMemberIds();
        if (index >= 1 && index <= static_cast<int>(ids.size()))
            npc_id = ids[static_cast<size_t>(index - 1)];
        else if (index >= 0 && index < static_cast<int>(ids.size()))
            npc_id = ids[static_cast<size_t>(index)];
    }
    if (g_LuaDebug)
        NPCDebugPrint("LUA: get_party_member(" + std::to_string(index) + ") → " + std::to_string(npc_id));
    lua_pushinteger(L, npc_id);
    return 1;
}

static int LuaTriggerFerry(lua_State *L)
{
    int object_id = luaL_checkinteger(L, 1);
    cout << "Triggering ferry for object ID: " << object_id << "\n";
    // TODO: Start ferry transport (e.g., scene change to Skara Brae or mainland)
    return 0;
}

static int LuaGetObjectInfo(lua_State *L)
{
    int object_id = luaL_checkinteger(L, 1);
    lua_newtable(L);
    // TODO: Push x, y, z coordinates or other attributes
    return 1;
}

static int LuaRemoveObject(lua_State *L)
{
    int object_id = luaL_checkinteger(L, 1);
    return 0;
}

static int LuaGetDistance(lua_State *L)
{
    int obj1_id = luaL_checkinteger(L, 1);
    int obj2_id = luaL_checkinteger(L, 2);
    int distance = 0; // TODO: g_World->GetDistance(obj1_id, obj2_id)
    lua_pushinteger(L, distance);
    return 1;
}

static int LuaSetObjectState(lua_State *L)
{
    int object_id = luaL_checkinteger(L, 1);
    return 0;
}

static int LuaGetWearer(lua_State *L)
{
    int object_id = luaL_checkinteger(L, 1);
    int wearer_id = 0;
    lua_pushinteger(L, wearer_id);
    return 1;
}

static int LuaCheckObjectState(lua_State *L)
{
    int object_id = luaL_checkinteger(L, 1);
    int state = 0;
    lua_pushinteger(L, state);
    return 1;
}

static int LuaFindObjects(lua_State *L)
{
    int obj_id = luaL_checkinteger(L, 1);
    int type = luaL_checkinteger(L, 2);
    int distance = luaL_checkinteger(L, 3);
    int flags = luaL_checkinteger(L, 4);
    lua_newtable(L);
    // TODO: g_World->FindObjects(obj_id, type, distance, flags)
    return 1;
}

// Resolve usecode NPC/avatar refs to a world object id for spatial search.
static int ResolveFindNearbyRef(int ref)
{
    if (ref == 356 || ref == -356)
    {
        if (g_Player && g_Player->GetAvatarObject())
            return g_Player->GetAvatarObject()->m_ID;
        return -1;
    }
    if (ref < 0 && ref > -256)
        ref = -ref;
    // NPC id → world object id
    if (ref >= 0 && ref <= 255 && g_NPCData.find(ref) != g_NPCData.end() && g_NPCData[ref])
        return g_NPCData[ref]->m_objectID;
    return ref;
}

// World objects live in g_chunkObjectMap. A shape search used to walk all
// 238k objects; a waiter starting up does that dozens of times and stalls
// the frame. Visit only chunks the Chebyshev window can reach.
template <typename Fn>
static void ForObjectsNear(float worldX, float worldZ, int tiles, Fn&& visit)
{
    if (tiles < 0)
    {
        tiles = 0;
    }
    const int refX = static_cast<int>(std::floor(worldX));
    const int refZ = static_cast<int>(std::floor(worldZ));
    auto floorDiv = [](int value, int denom) -> int
    {
        int quot = value / denom;
        const int rem = value % denom;
        if (rem != 0 && value < 0)
        {
            --quot;
        }
        return quot;
    };
    // +1 tile: the distance tests truncate a float delta, so a hit can sit
    // just across the chunk edge from floor(ref) +/- tiles.
    int minCX = floorDiv(refX - tiles - 1, 16);
    int maxCX = floorDiv(refX + tiles + 1, 16);
    int minCZ = floorDiv(refZ - tiles - 1, 16);
    int maxCZ = floorDiv(refZ + tiles + 1, 16);
    if (minCX < 0) minCX = 0;
    if (minCZ < 0) minCZ = 0;
    if (maxCX > 191) maxCX = 191;
    if (maxCZ > 191) maxCZ = 191;
    for (int cz = minCZ; cz <= maxCZ; ++cz)
    {
        for (int cx = minCX; cx <= maxCX; ++cx)
        {
            for (U7Object* obj : g_chunkObjectMap[cx][cz])
            {
                if (obj)
                {
                    visit(obj);
                }
            }
        }
    }
}

// Exult intrinsic 0x35: find_nearby
// Finds objects near a reference object, filtered by shape and distance.
// Accepts Exult (ref, shape, dist, mask) or reversed (mask, dist, shape, ref).
// Returns a 1-based Lua array of matching object IDs (empty table if none).
static int LuaFindNearby(lua_State *L)
{
    FindNearbyArgs args = ParseFindNearbyArgs(L);
    if (g_LuaDebug)
        NPCDebugPrint(std::string("LUA: find_nearby ") + FindNearbyArgsToString(args));

    const int objectref = ResolveFindNearbyRef(args.objectRef);
    const int distance = args.distance;
    const bool anyShape = args.anyShape;
    const int shape = args.shape;
    // Exult and the original: 4 = creatures only, 8 = living creatures only.
    // With a shape given, the shape already says what is wanted.
    const bool creaturesOnly = anyShape && (args.mask & (4 | 8)) != 0;
    const bool livingOnly = anyShape && (args.mask & 8) != 0;

    lua_newtable(L);
    int tableIndex = 1;

    U7Object* refObj = GetObjectFromID(objectref);
    if (!refObj)
    {
        if (g_LuaDebug) NPCDebugPrint("LUA: find_nearby - reference object not found");
        return 1; // empty table
    }

    Vector3 refPos = refObj->GetPos();

    ForObjectsNear(refPos.x, refPos.z, distance, [&](U7Object* obj)
    {
        const int objId = obj->m_ID;
        if (objId == objectref)
            return;
        if (obj->m_isContained)
            return;
        // remove_item leftovers stay in g_objectList until purge.
        if (obj->GetIsDead())
            return;

        if (!anyShape && obj->m_ObjectType != shape)
            return;
        if (creaturesOnly && !obj->IsCreature())
            return;
        if (livingOnly && obj->IsDeathStatus())
            return;

        // Chebyshev distance on horizontal XZ (U7 tile distance)
        Vector3 objPos = obj->GetPos();
        int dx = (int)std::abs(objPos.x - refPos.x);
        int dz = (int)std::abs(objPos.z - refPos.z);
        int dist = (dx > dz) ? dx : dz;
        if (dist > distance)
            return;

        lua_pushinteger(L, objId);
        lua_rawseti(L, -2, tableIndex++);
    });

    if (g_LuaDebug)
        NPCDebugPrint("LUA: find_nearby found " + std::to_string(tableIndex - 1) + " object(s)");

    return 1;
}

static int LuaApplyEffect(lua_State *L)
{
    int obj_id = luaL_checkinteger(L, 1);
    int effect = luaL_checkinteger(L, 2);
    // TODO: g_EffectSystem->ApplyEffect(obj_id, effect)
    // Note: Could yield coroutine for asynchronous effects
    return 0;
}

static int LuaGetLordOrLady(lua_State *L)
{
    int lord_or_lady = 0; // TODO: g_Player->GetLordOrLady()
    if (g_Player->GetIsMale())
    {
        lua_pushstring(L, U7Localization::Tr("Milord").c_str());
    }
    else
    {
        lua_pushstring(L, U7Localization::Tr("Milady").c_str());
    }
    return 1;
}

static int LuaGetHimOrHer(lua_State *L)
{
    int lord_or_lady = 0; // TODO: g_Player->GetLordOrLady()
    if (g_Player->GetIsMale())
    {
        lua_pushstring(L, U7Localization::Tr("him").c_str());
    }
    else
    {
        lua_pushstring(L, U7Localization::Tr("her").c_str());
    }
    return 1;
}

static int LuaRandom(lua_State *L)
{
    if (g_LuaDebug) NPCDebugPrint("LUA: random called");
    int min = luaL_checkinteger(L, 1);
    int max = luaL_checkinteger(L, 2);

    // Swap if arguments are in wrong order
    if (min > max) {
        int temp = min;
        min = max;
        max = temp;
    }

    int random_value = g_VitalRNG->Random(max - (min - 1)) + min;
    lua_pushinteger(L, random_value);
    return 1;
}

static int LuaRemoveFromParty(lua_State *L)
{
    if (g_LuaDebug) NPCDebugPrint("LUA: remove_from_party called");
    int npc_id = luaL_checkinteger(L, 1);
    g_Player->RemovePartyMember(npc_id);
    return 0;
}

static int LuaAddToParty(lua_State *L)
{
    if (g_LuaDebug) NPCDebugPrint("LUA: add_to_party called");
    int npc_id = luaL_checkinteger(L, 1);
    g_Player->AddPartyMember(npc_id);
    return 0;
}

static int LuaIsIntInArray(lua_State *L)
{
    if (g_LuaDebug) NPCDebugPrint("LUA: is_int_in_array called");

    // Validate number of arguments
    if (lua_gettop(L) != 2)
    {
        DebugPrint("Expected 2 arguments: integer and table");
        return 0;
    }

    // Check first argument is an integer
    if (!lua_isinteger(L, 1))
    {
        DebugPrint( "First argument must be an integer");
        return 0;
    }
    lua_Integer value = lua_tointeger(L, 1);

    // Check second argument is a table
    if (!lua_istable(L, 2)) {
        DebugPrint( "Second argument must be a table");
        return 0;
    }

    // Get table length
    size_t len = lua_rawlen(L, 2);

    // Iterate through table
    for (size_t i = 1; i <= len; i++)
    {
        lua_rawgeti(L, 2, i); // Push table[i] onto stack
        if (lua_isinteger(L, -1))
        {
            lua_Integer array_value = lua_tointeger(L, -1);
            if (array_value == value)
            {
                lua_pop(L, 1); // Pop array value
                lua_pushboolean(L, true);
                return 1;
            }
        }
        lua_pop(L, 1); // Pop array value
    }

    // Value not found
    lua_pushboolean(L, false);
    return 1;
}

static int LuaIsStringInArray(lua_State *L)
{
    if (g_LuaDebug)
    {
        NPCDebugPrint("LUA: is_in_string_array called");
    }

    // Validate number of arguments
    if (lua_gettop(L) != 2)
    {
        DebugPrint( "Expected 2 arguments: string and table");
        return 0;
    }

    // Check first argument is a string
    if (!lua_isstring(L, 1))
    {
        DebugPrint("First argument must be a string");
        return 0;
    }
    std::string value = lua_tostring(L, 1);

    // Check second argument is a table
    if (!lua_istable(L, 2))
    {
        DebugPrint("Second argument must be a table");
        return 0;
    }

    // Get table length
    size_t len = lua_rawlen(L, 2);

    // Iterate through table
    for (size_t i = 1; i <= len; i++)
    {
        lua_rawgeti(L, 2, i); // Push table[i] onto stack
        if (lua_isstring(L, -1))
        {
            std::string array_value = lua_tostring(L, -1);
            if (array_value == value)
            {
                lua_pop(L, 1); // Pop array value
                lua_pushboolean(L, true);
                return 1;
            }
        }
        lua_pop(L, 1); // Pop array value
    }

    // Value not found
    lua_pushboolean(L, false);
    return 1;
}

// Does the container contain this specific object?
static int LuaIsObjectInNPCInventory(lua_State *L)
{
    int npc_id = luaL_checkinteger(L, 1);
    int shape = luaL_checkinteger(L, 2);

    int frame = 0;
    if (lua_isinteger(L, 3))
    {
        frame = lua_tointeger(L, 3);
    }

    int quality = -1;
    if (lua_isinteger(L, 4))
    {
        quality = lua_tointeger(L, 4);
    }
    NPCDebugPrint("LUA: is_object_in_inventory called for NPC ID " + to_string(npc_id) +
               " shape " + to_string(shape) +
               " frame " + to_string(frame) +
               " quality " + to_string(quality));

    if(GetObjectFromID(g_NPCData[npc_id].get()->m_objectID)->IsInInventory(shape, frame, quality))
    {
        lua_pushboolean(L, true);
        return 1;
    }
    else
    {
        lua_pushboolean(L, false);
        return 1;
    }
}

static int CountPartyUnits(int shape, int quality, int frame);

// Does any party member (including the Avatar) carry an item of this shape?
//   is_object_in_party_inventory(shape)
//   is_object_in_party_inventory(shape, frame, quality)
//   is_object_in_party_inventory(shape, frame, quality, min_quantity)
// frame/quality: omit, -1, -359, or 359 = wildcard (any). min_quantity defaults to 1.
static int LuaIsObjectInPartyInventory(lua_State *L)
{
    int shape = (int)luaL_checkinteger(L, 1);

    int frame = -1;
    if (lua_gettop(L) >= 2 && !lua_isnil(L, 2))
        frame = (int)lua_tointeger(L, 2);

    int quality = -1;
    if (lua_gettop(L) >= 3 && !lua_isnil(L, 3))
        quality = (int)lua_tointeger(L, 3);

    int min_quantity = 1;
    if (lua_gettop(L) >= 4 && !lua_isnil(L, 4))
    {
        min_quantity = (int)lua_tointeger(L, 4);
        if (min_quantity < 1)
            min_quantity = 1;
    }

    frame = IsUsecodeAny(frame) ? -1 : NormalizeUsecodeAny(frame);
    quality = IsUsecodeAny(quality) ? -1 : NormalizeUsecodeAny(quality);
    // shape 0 is not "any" here — callers pass a real shape for presence checks.
    shape = NormalizeUsecodeAny(shape);

    if (g_LuaDebug)
    {
        NPCDebugPrint("LUA: is_object_in_party_inventory shape " + to_string(shape) +
                      " frame " + to_string(frame) +
                      " quality " + to_string(quality) +
                      " min_qty " + to_string(min_quantity));
    }

    if (!g_Player)
    {
        lua_pushboolean(L, 0);
        return 1;
    }

    // Like usecode count_objects: every member's body (worn and held items),
    // backpack and bags inside it, and a stack counts every unit it holds.
    const int units = CountPartyUnits(shape,
        quality == -1 ? kUsecodeAny : quality, frame == -1 ? kUsecodeAny : frame);
    lua_pushboolean(L, units >= min_quantity ? 1 : 0);
    return 1;
}

// Does the container contain this specific object?
static int LuaIsObjectInContainer(lua_State *L)
{
    int npc_id = luaL_checkinteger(L, 1);
    int shape = luaL_checkinteger(L, 2);

    int frame = 0;
    if (lua_isinteger(L, 3))
    {
        frame = lua_tointeger(L, 3);
    }

    int quality = -1;
    if (lua_isinteger(L, 4))
    {
        quality = lua_tointeger(L, 4);
    }
    NPCDebugPrint("LUA: is_object_in_inventory called for NPC ID " + to_string(npc_id) +
               " shape " + to_string(shape) +
               " frame " + to_string(frame) +
               " quality " + to_string(quality));

    if(GetObjectFromID(g_NPCData[npc_id].get()->m_objectID)->IsInInventory(shape, frame, quality))
    {
        lua_pushboolean(L, true);
        return 1;
    }
    else
    {
        lua_pushboolean(L, false);
        return 1;
    }
}

// Does the container contain this specific object?
static int LuaAddObjectToContainer(lua_State *L)
{
    int object_id = luaL_checkinteger(L, 1);
    int shape = luaL_checkinteger(L, 2);

    int frame = 0;
    if (lua_isinteger(L, 3))
    {
        frame = lua_tointeger(L, 3);
    }

    int quality = -1;
    if (lua_isinteger(L, 4))
    {
        quality = lua_tointeger(L, 4);
    }
    NPCDebugPrint("LUA: add_object_to_container called for object ID " + to_string(object_id) +
               " shape " + to_string(shape) +
               " frame " + to_string(frame) +
               " quality " + to_string(quality));

    int id = GetNextID();
    AddObject(shape, frame, id, 0, 0, 0); //  Since this is going into an inventory, position doesn't matter
    g_objectList[id]->m_Quality = quality;

    bool success = GetObjectFromID(object_id)->AddObjectToInventory(id);
    lua_pushboolean(L, success);
    return 1;
}

static int LuaAddObjectToNPCInventory(lua_State *L)
{
    int npc_id = luaL_checkinteger(L, 1);
    int shape = luaL_checkinteger(L, 2);

    int frame = 0;
    if (lua_isinteger(L, 3))
    {
        frame = lua_tointeger(L, 3);
    }

    int quality = -1;
    if (lua_isinteger(L, 4))
    {
        quality = lua_tointeger(L, 4);
    }
    NPCDebugPrint("LUA: add_object_to_npc_inventory called for NPC ID " + to_string(npc_id) +
               " shape " + to_string(shape) +
               " frame " + to_string(frame) +
               " quality " + to_string(quality));

    int nextId = GetNextID();
    AddObject(shape, frame, nextId, 0, 0, 0); //  Since this is going into an inventory, position doesn't matter
    g_objectList[nextId]->m_Quality = quality;

    bool success = GetObjectFromID(g_NPCData[npc_id].get()->m_objectID)->AddObjectToInventory(nextId);
    lua_pushboolean(L, success);
    return 1;
}

// Does the container contain any object of this shape/frame type?
static int LuaHasObjectOfType(lua_State *L)
{
    if (g_LuaDebug) NPCDebugPrint("LUA: get_object called");
    int objectref = luaL_checkinteger(L, 1);
    int object_id = luaL_checkinteger(L, 2);

    if (GetObjectFromID(object_id)->IsInInventory(object_id))
    {
        lua_pushboolean(L, true);
        return 1;
    }
    else
    {
        lua_pushboolean(L, false);
        return 1;
    }
}

// Shared: resolve NPC id/name/ref and push current activity (schedule type).
static int PushNpcCurrentActivity(lua_State *L)
{
    int npc_id = -1;

    if (lua_isnumber(L, 1))
    {
        npc_id = (int)lua_tointeger(L, 1);
        if (npc_id == 356 || npc_id == -356)
            npc_id = 0;
        else if (npc_id < 0 && npc_id > -256)
            npc_id = -npc_id;

        // Object ref → NPC id when the object is an NPC.
        if (g_NPCData.find(npc_id) == g_NPCData.end())
        {
            U7Object* obj = GetObjectFromID(npc_id);
            if (obj && obj->m_NPCID >= 0)
                npc_id = obj->m_NPCID;
        }
    }
    else if (lua_isstring(L, 1))
    {
        const char* npc_name = lua_tostring(L, 1);
        if (g_Player && npc_name == g_Player->GetPlayerName())
        {
            npc_id = 0;
        }
        else
        {
            for (auto& pair : g_NPCData)
            {
                if (pair.second && npc_name == pair.second->name)
                {
                    npc_id = pair.second->id;
                    break;
                }
            }
        }
    }

    if (npc_id >= 0 && g_NPCData.find(npc_id) != g_NPCData.end() && g_NPCData[npc_id])
        lua_pushinteger(L, g_NPCData[npc_id]->m_currentActivity);
    else
        lua_pushinteger(L, -1);

    return 1;
}

static int LuaGetSchedule(lua_State *L)
{
    // Decompiled scripts use get_schedule(npc) for activity checks (often == 7 Tend Shop).
    // Accept id/name/ref like get_schedule_type.
    if (g_LuaDebug) NPCDebugPrint("LUA: get_schedule called");
    return PushNpcCurrentActivity(L);
}

static int LuaGetScheduleType(lua_State *L)
{
    if (g_LuaDebug) NPCDebugPrint("LUA: get_schedule_type called");
    return PushNpcCurrentActivity(L);
}

// Despite the name, decompiled BG Lua uses get_npc_name(npc_id) as
// "resolve NPC id → world object id" (itemref). Call sites pass the result to
// bark/item_say, execute_usecode_array, find_nearest, get_cont_items, etc.
// Avatar usecode sentinel is -356 / 356.
static int LuaGetNPCNameFromId(lua_State *L)
{
    if (g_LuaDebug) NPCDebugPrint("LUA: get_npc_name called");
    int npc_id = (int)luaL_checkinteger(L, 1);

    if (npc_id == 356 || npc_id == -356)
        npc_id = 0;
    else if (npc_id < 0 && npc_id > -256)
        npc_id = -npc_id;

    auto it = g_NPCData.find(npc_id);
    if (it == g_NPCData.end() || !it->second)
    {
        if (g_LuaDebug)
            NPCDebugPrint("get_npc_name: unknown npc_id " + std::to_string(npc_id));
        lua_pushnil(L);
        return 1;
    }

    const int objectId = it->second->m_objectID;
    if (g_LuaDebug)
        NPCDebugPrint("get_npc_name: npc " + std::to_string(npc_id) +
                      " (" + std::string(it->second->name) + ") → object " +
                      std::to_string(objectId));

    lua_pushinteger(L, objectId);
    return 1;
}

static int LuaGetNPCIdFromName(lua_State *L)
{
    if (g_LuaDebug) NPCDebugPrint("LUA: get_npc_id_from_name called");
    string npc_name = luaL_checkstring(L, 1);
    int npc_id = 1;
    if (npc_name == g_Player->GetPlayerName())
    {
        npc_id = 0;
    }
    else
    {
        for (int i = 0; i < g_NPCData.size(); i++)
        {
            if (npc_name == g_NPCData[i]->name)
            {
                npc_id = g_NPCData[i]->id;
            }
        }
    }
    if (g_LuaDebug) DebugPrint("NPC Id: " + npc_id);

    lua_pushinteger(L, npc_id);
    return 1;
}

static int LuaEndConversation(lua_State *L)
{
    if (!g_ConversationState) {
        return luaL_error(L, "ConversationState not initialized");
    }
    ConversationState::ConversationStep step;
    step.type = ConversationState::ConversationStepType::STEP_END_CONVERSATION;
    g_ConversationState->AddStep(step);

    return lua_yield(L, 0);
}

static int LuaClearAnswers(lua_State *L)
{
    if (!g_ConversationState) {
        return luaL_error(L, "ConversationState not initialized");
    }
    g_ConversationState->ClearAnswers();
    return 0;
}

static int LuaIsPlayerWearingMedallion(lua_State *L)
{
    if (g_LuaDebug) NPCDebugPrint("LUA: is_player_wearing_fellowship_medallion called");
    bool wearing = g_Player->IsWearingFellowshipMedallion();
    lua_pushboolean(L, wearing);
    return 1;
}

static int LuaGetScheduleTime(lua_State *L)
{
    if (g_LuaDebug) NPCDebugPrint("LUA: get_schedule_time called");
    lua_pushinteger(L, g_scheduleTime);
    return 1;
}

static int LuaGetNPCTrainingPoints(lua_State *L)
{
    if (g_LuaDebug) NPCDebugPrint("LUA: get_npc_training_points called");
    int npc_id = luaL_checkinteger(L, 1);
    // Any usecode reference works: -356/356, -N, N, or the NPC's object id.
    npc_id = ResolveNpcNumber(npc_id);
    if (npc_id != 0 && (g_NPCData.find(npc_id) == g_NPCData.end() || !g_NPCData[npc_id]))
    {
        lua_pushinteger(L, 0);
        return 1;
    }
    int training_points = 0;
    if (npc_id == 0) // Avatar
    {
        training_points = g_Player->GetTrainingPoints();
    }
    else
    {
        training_points = g_NPCData[npc_id]->training;
    }

    lua_pushinteger(L, training_points);
    return 1;
}
// 0 - Strength
// 1 - Dexterity
// 2 - Intelligence
// 4 - Combat skill
// 6 - Magic skill

static int LuaGetNPCTrainingLevel(lua_State *L)
{
    if (g_LuaDebug) NPCDebugPrint("LUA: get_training_level called");
    int npc_id = luaL_checkinteger(L, 1);
    // Any usecode reference works: -356/356, -N, N, or the NPC's object id.
    npc_id = ResolveNpcNumber(npc_id);
    if (npc_id != 0 && (g_NPCData.find(npc_id) == g_NPCData.end() || !g_NPCData[npc_id]))
    {
        lua_pushinteger(L, 0);
        return 1;
    }
    int npc_skill = luaL_checkinteger(L, 2);
    int training_level = 0;

    if (npc_id == 0) // Avatar
    {
        switch (npc_skill)
        {
        case 0:
            training_level = g_Player->GetStr();
            break;
        case 1:
            training_level = g_Player->GetDex();
            break;
        case 2:
            training_level = g_Player->GetInt();
            break;
        case 4:
            training_level = g_Player->GetCombat();
            break;
        case 6:
            training_level = g_Player->GetMagic();
            break;
        }
    }
    else
    {
        switch (npc_skill)
        {
        case 0:
            training_level = g_NPCData[npc_id]->str;
            break;
        case 1:
            training_level = g_NPCData[npc_id]->dex;
            break;
        case 2:
            training_level = g_NPCData[npc_id]->iq;
            break;
        case 4:
            training_level = g_NPCData[npc_id]->combat;
            break;
        case 6:
            training_level = g_NPCData[npc_id]->magic;
            break;

        }
    }

    lua_pushinteger(L, training_level);
    return 1;
}

static int LuaSetTrainingLevel(lua_State *L)
{
    if (g_LuaDebug) NPCDebugPrint("LUA: set_training_level called");
    int npc_id = luaL_checkinteger(L, 1);
    // Any usecode reference works: -356/356, -N, N, or the NPC's object id.
    npc_id = ResolveNpcNumber(npc_id);
    if (npc_id != 0 && (g_NPCData.find(npc_id) == g_NPCData.end() || !g_NPCData[npc_id]))
    {
        return 0;
    }
    int npc_skill = luaL_checkinteger(L, 2);
    int value = luaL_checkinteger(L, 3);

    if (npc_id == 0) // Avatar
    {
        switch (npc_skill)
        {
        case 0:
            g_Player->SetStr(value);
            break;
        case 1:
            g_Player->SetDex(value);
            break;
        case 2:
            g_Player->SetInt(value);
            break;
        case 4:
            g_Player->SetCombat(value);
            break;
        case 6:
            g_Player->SetMagic(value);
            break;
        }
    }
    else
    {
        if (g_NPCData.find(npc_id) != g_NPCData.end())
        {
            switch (npc_skill)
            {
            case 0:
                g_NPCData[npc_id]->str = value;
                break;
            case 1:
                g_NPCData[npc_id]->dex = value;
                break;
            case 2:
                g_NPCData[npc_id]->iq = value;
                break;
            case 4:
                g_NPCData[npc_id]->combat = value;
                break;
            case 6:
                g_NPCData[npc_id]->magic = value;
                break;
            }
        }
    }

    return 0;
}

static int LuaSetCameraDestinationAngle(lua_State *L)
{
    int new_angle = luaL_checkinteger(L, 1);
    if (g_LuaDebug) NPCDebugPrint("LUA: set_camera_angle called with angle " + to_string(new_angle));
    //  Convert angle to radians
    float new_angle_rads = new_angle % 360;
    if (new_angle_rads < 0) new_angle_rads += 360;
    new_angle_rads = (new_angle_rads * 3.14159f) / 180.0f;
    g_cameraRotationTarget = new_angle_rads;
    g_autoRotate = true;
    return 0;
}

static int LuaJumpCameraAngle(lua_State *L)
{
    int new_angle = luaL_checkinteger(L, 1);
    if (g_LuaDebug) NPCDebugPrint("LUA: set_camera_angle called with angle " + to_string(new_angle));
    //  Convert angle to radians
    float new_angle_rads = new_angle % 360;
    if (new_angle_rads < 0) new_angle_rads += 360;
    new_angle_rads = (new_angle_rads * 3.14159f) / 180.0f;
    g_cameraRotation = new_angle_rads;
    CameraUpdate(true);
    return 0;
}

// camera_fly_to(x, z, zoom, angle, seconds)
// Pans, zooms and rotates together. Returns at once; wait(seconds) to let it
// finish. 0 seconds jumps there. Angle is in degrees.
static int LuaCameraFlyTo(lua_State *L)
{
    const float x = std::clamp((float)luaL_checknumber(L, 1), 0.0f, 3071.0f);
    const float z = std::clamp((float)luaL_checknumber(L, 2), 0.0f, 3071.0f);
    const float zoom = std::clamp((float)luaL_checknumber(L, 3), 8.0f, 80.0f);
    const float angle = (float)luaL_checknumber(L, 4);
    const float seconds = (float)luaL_optnumber(L, 5, 0.0);
    StartCameraFlight(Vector3{ x, 0.0f, z }, zoom, angle * DEG2RAD, seconds);
    return 0;
}

// camera_orbit(x, z, zoom, turn, seconds)
// Moves like camera_fly_to while swinging around by turn degrees from the current
// angle: 360 goes once all the way round, -360 the other way. Returns at once.
static int LuaCameraOrbit(lua_State *L)
{
    const float x = std::clamp((float)luaL_checknumber(L, 1), 0.0f, 3071.0f);
    const float z = std::clamp((float)luaL_checknumber(L, 2), 0.0f, 3071.0f);
    const float zoom = std::clamp((float)luaL_checknumber(L, 3), 8.0f, 80.0f);
    const float turn = (float)luaL_checknumber(L, 4);
    const float seconds = (float)luaL_checknumber(L, 5);
    StartCameraOrbit(Vector3{ x, 0.0f, z }, zoom, turn * DEG2RAD, seconds);
    return 0;
}

// camera_fly_path(seconds, x, z, zoom, angle, x, z, zoom, angle, ...)
// One flight through each view in turn: eases out of the current view and into
// the last, at an even speed in between, without stopping on the way. Returns
// at once, like camera_fly_to.
static int LuaCameraFlyPath(lua_State *L)
{
    const float seconds = (float)luaL_checknumber(L, 1);
    std::vector<CameraPathKey> keys;
    for (int i = 2; i + 3 <= lua_gettop(L); i += 4)
    {
        CameraPathKey key;
        key.target = Vector3{ std::clamp((float)luaL_checknumber(L, i), 0.0f, 3071.0f), 0.0f,
                              std::clamp((float)luaL_checknumber(L, i + 1), 0.0f, 3071.0f) };
        key.distance = std::clamp((float)luaL_checknumber(L, i + 2), 8.0f, 80.0f);
        key.rotation = (float)luaL_checknumber(L, i + 3) * DEG2RAD;
        keys.push_back(key);
    }
    StartCameraPath(keys, seconds);
    return 0;
}

// clear_barks() - takes every spoken line off the screen now.
static int LuaClearBarks(lua_State *L)
{
    (void)L;
    if (g_mainState)
        g_mainState->ClearBarks();
    return 0;
}

// open_all_roofs(on) - every building shows its ground floor while on (the
// release tour turns it off at the end).
static int LuaOpenAllRoofs(lua_State *L)
{
    g_allRoofsOpen = lua_toboolean(L, 1) != 0;
    return 0;
}

// camera_follow_npc(npc_id, zoom, angle, seconds)
// Moves to an NPC like camera_fly_to, then stays with them until the next move.
static int LuaCameraFollowNpc(lua_State *L)
{
    const int npc_id = (int)luaL_checkinteger(L, 1);
    const float zoom = std::clamp((float)luaL_checknumber(L, 2), 8.0f, 80.0f);
    const float angle = (float)luaL_checknumber(L, 3);
    const float seconds = (float)luaL_optnumber(L, 4, 0.0);
    auto it = g_NPCData.find(npc_id);
    if (it != g_NPCData.end() && it->second)
        StartCameraFollow(it->second->m_objectID, zoom, angle * DEG2RAD, seconds);
    return 0;
}

// set_time_of_day(hour [, minute]) - changes the clock, not the date.
static int LuaSetTimeOfDay(lua_State *L)
{
    g_hour = (unsigned int)std::clamp((int)luaL_checkinteger(L, 1), 0, 23);
    g_minute = (unsigned int)std::clamp((int)luaL_optinteger(L, 2, 0), 0, 59);
    g_scheduleTime = g_hour / 3;
    g_lastTime = (float)GetTime();
    return 0;
}

// open_roof(x, z [, floor_y]) -> bool
// Takes the roof and upper floors off the building over this tile, wherever the
// Avatar is. False if no building stands there.
static int LuaOpenRoof(lua_State *L)
{
    const int x = (int)floor(luaL_checknumber(L, 1));
    const int z = (int)floor(luaL_checknumber(L, 2));
    const float floorY = (float)luaL_optnumber(L, 3, 0.0);
    lua_pushboolean(L, OpenBuildingRoof(x, z, floorY) ? 1 : 0);
    return 1;
}

// close_roof(x, z) -> bool. False if that building wasn't open.
static int LuaCloseRoof(lua_State *L)
{
    const int x = (int)floor(luaL_checknumber(L, 1));
    const int z = (int)floor(luaL_checknumber(L, 2));
    lua_pushboolean(L, CloseBuildingRoof(x, z) ? 1 : 0);
    return 1;
}

// close_all_roofs()
static int LuaCloseAllRoofs(lua_State *L)
{
    (void)L;
    g_openBuildings.clear();
    return 0;
}

// tour_spawn_monster(shape, x, z) - hostile, on the ground. Returns the object id, or
// -1. The release tour removes its monsters when it ends.
static int LuaTourSpawnMonster(lua_State *L)
{
    lua_pushinteger(L, TourSpawnMonster((int)luaL_checkinteger(L, 1), (int)luaL_checkinteger(L, 2), (int)luaL_checkinteger(L, 3)));
    return 1;
}

// tour_fight([spell_id, ...]) - turn-based, and both sides play themselves.
static int LuaTourFight(lua_State *L)
{
    std::vector<int> spells;
    for (int i = 1; i <= lua_gettop(L); ++i)
        spells.push_back((int)luaL_checkinteger(L, i));
    TourStartFight(spells);
    return 0;
}

// tour_fight_original([spell_id]) - original (real-time) combat, under way at
// once; the Avatar opens with the spell on the nearest enemy.
static int LuaTourFightOriginal(lua_State *L)
{
    std::vector<int> spells;
    for (int i = 1; i <= lua_gettop(L); ++i)
        spells.push_back((int)luaL_checkinteger(L, i));
    TourStartFight(spells, true);
    return 0;
}

static int LuaTourStopFight(lua_State *L)
{
    TourStopFight();
    return 0;
}

// tour_load_voice(path) -> seconds: get a recorded line ready; 0 if there is no such file
static int LuaTourLoadVoice(lua_State *L)
{
    lua_pushnumber(L, g_SoundSystem ? g_SoundSystem->LoadVoice(luaL_checkstring(L, 1)) : 0.0f);
    return 1;
}

// tour_play_voice(path) -> bool: play a line loaded with tour_load_voice
static int LuaTourPlayVoice(lua_State *L)
{
    lua_pushboolean(L, g_SoundSystem && g_SoundSystem->PlayVoice(luaL_checkstring(L, 1)));
    return 1;
}

// tour_music(track, fade_seconds): fade out the music, then loop this track; 0 for silence
static int LuaTourMusic(lua_State *L)
{
    const int track = static_cast<int>(luaL_checkinteger(L, 1));
    const float fadeSeconds = static_cast<float>(luaL_optnumber(L, 2, 1.0));
    if (g_SoundSystem)
        g_SoundSystem->ChangeMusic(track > 0 ? BuildU7MusicPath(track) : "", fadeSeconds);
    return 0;
}

// tour_pointer(x, y) shows the tour's own mouse pointer there; tour_pointer() hides it
static int LuaTourPointer(lua_State *L)
{
    if (lua_gettop(L) < 2)
        TourShowPointer(false);
    else
        TourShowPointer(true, { (float)luaL_checknumber(L, 1), (float)luaL_checknumber(L, 2) });
    return 0;
}

// tour_point_at(what, seconds) -> bool: glide the pointer to an answer on screen
// ("job"), or to the prop backpack's Sort button ("sort" with no conversation on)
static int LuaTourPointAt(lua_State *L)
{
    const std::string what = luaL_checkstring(L, 1);
    const float seconds = (float)luaL_optnumber(L, 2, 1.0);
    Vector2 spot = { 0.0f, 0.0f };
    const bool talking = g_StateMachine->GetCurrentState() == STATE_CONVERSATIONSTATE;
    const bool found = talking ? g_ConversationState->GetAnswerSpot(what, spot)
                               : (what == "sort" && TourPackSortButton(spot));
    if (found)
        TourPointAt(spot, seconds);
    lua_pushboolean(L, found);
    return 1;
}

// tour_click(): a left click where the tour's pointer is
static int LuaTourClick(lua_State *L)
{
    (void)L;
    TourClick();
    return 0;
}

// tour_end_talk(): leave the conversation on screen, wherever it has got to
static int LuaTourEndTalk(lua_State *L)
{
    (void)L;
    TourEndTalk();
    return 0;
}

// tour_set_flag(flag, value): set a game flag that is put back when the tour ends
static int LuaTourSetFlag(lua_State *L)
{
    TourSetFlag((int)luaL_checkinteger(L, 1), lua_toboolean(L, 2) != 0);
    return 0;
}

// tour_open_pack(x, y, { { shape, frame, x, y }, ... }): open a prop backpack
static int LuaTourOpenPack(lua_State *L)
{
    const Vector2 at = { (float)luaL_checknumber(L, 1), (float)luaL_checknumber(L, 2) };
    luaL_checktype(L, 3, LUA_TTABLE);
    std::vector<TourPackItem> items;
    const lua_Integer count = luaL_len(L, 3);
    for (lua_Integer i = 1; i <= count; ++i)
    {
        lua_rawgeti(L, 3, i);
        luaL_checktype(L, -1, LUA_TTABLE);
        int value[4] = { 0, 0, 0, 0 };
        for (int k = 0; k < 4; ++k)
        {
            lua_rawgeti(L, -1, k + 1);
            value[k] = (int)lua_tointeger(L, -1);
            lua_pop(L, 1);
        }
        lua_pop(L, 1);
        items.push_back({ value[0], value[1], { (float)value[2], (float)value[3] } });
    }
    TourOpenPack(at, items);
    return 0;
}

// tour_close_pack(): close the prop backpack and do away with it
static int LuaTourClosePack(lua_State *L)
{
    (void)L;
    TourClosePack();
    return 0;
}

// tour_load_title(picture, text): get a title ready, a picture near the
// top of the screen and a line of text at the bottom
static int LuaTourLoadTitle(lua_State *L)
{
    TourLoadTitle(luaL_checkstring(L, 1), luaL_checkstring(L, 2));
    return 0;
}

// tour_show_title(seconds): fade in the title that tour_load_title got ready
static int LuaTourShowTitle(lua_State *L)
{
    TourShowTitle((float)luaL_optnumber(L, 1, 1.0));
    return 0;
}

// tour_hide_title(seconds): fade the title out again
static int LuaTourHideTitle(lua_State *L)
{
    TourHideTitle((float)luaL_optnumber(L, 1, 1.0));
    return 0;
}

// tour_spells_left() -> int: how many of tour_fight's spells the Avatar has yet to cast
static int LuaTourSpellsLeft(lua_State *L)
{
    lua_pushinteger(L, static_cast<lua_Integer>(g_releaseTourSpells.size()));
    return 1;
}

static int LuaTourEnemiesLeft(lua_State *L)
{
    lua_pushinteger(L, TourEnemiesLeft());
    return 1;
}

// tour_cast(npc_id, spell_id [, target_object_id]) or tour_cast(npc_id, spell_id, x, z)
// A real cast, as from the spellbook: it uses mana and reagents.
static int LuaTourCast(lua_State *L)
{
    auto it = g_NPCData.find((int)luaL_checkinteger(L, 1));
    U7Object* caster = (it != g_NPCData.end() && it->second) ? GetObjectFromID(it->second->m_objectID) : nullptr;
    const int spell = (int)luaL_checkinteger(L, 2);
    if (!caster)
        return 0;
    if (lua_gettop(L) >= 4)
    {
        g_mainState->SetForcedSpellTile(0, (int)luaL_checkinteger(L, 3), (int)luaL_checkinteger(L, 4), caster->m_Pos.y);
        GumpSpellbook::RunSpellCast(spell, caster, -1);
    }
    else
        GumpSpellbook::RunSpellCast(spell, caster, (int)luaL_optinteger(L, 3, -1));
    return 0;
}

// set_off_firework() - same shell as Shift+F2: lands at the middle of the
// view and launches 3 seconds later.
// set_off_firework() lands a shell at the middle of the view, 3 second fuse.
// set_off_firework(x, z [, fuse_seconds [, color]]) puts one on the ground at a
// world tile. Colors: 0 red, 1 gold, 2 green, 3 blue, 4 purple, 5 white.
static int LuaSetOffFirework(lua_State *L)
{
    if (lua_gettop(L) >= 2)
    {
        SetOffFireworkAt((int)luaL_checkinteger(L, 1), (int)luaL_checkinteger(L, 2),
            (float)luaL_optnumber(L, 3, 0.0), (int)luaL_optinteger(L, 4, -1));
        return 0;
    }
    SetOffFirework();
    return 0;
}

// tour_first_person(on [, yaw, pitch]) - from the Avatar's eyes, degrees.
// Yaw 0 looks east, 90 south; pitch up is positive (81 at most).
static int LuaTourFirstPerson(lua_State *L)
{
    TourFirstPerson(lua_toboolean(L, 1) != 0, (float)luaL_optnumber(L, 2, 0.0), (float)luaL_optnumber(L, 3, 0.0));
    return 0;
}

// tour_first_person_look(yaw, pitch, seconds [, height]) - a smooth turn to that
// look; height (eye height, default 3.5, up to 20) rises or falls with it.
static int LuaTourFirstPersonLook(lua_State *L)
{
    TourFirstPersonLook((float)luaL_checknumber(L, 1), (float)luaL_checknumber(L, 2), (float)luaL_checknumber(L, 3),
                        (float)luaL_optnumber(L, 4, -1.0));
    return 0;
}

// tour_shooting_star(right, up, across, down, seconds) - a shooting star in the
// current view: it starts `right` and `up` degrees from the centre of the
// view and crosses `across` degrees to the right (negative: to the left),
// falling `down` degrees, over `seconds`.
static int LuaTourShootingStar(lua_State *L)
{
    if (!g_WeatherSystem)
        return 0;
    const float right = (float)luaL_checknumber(L, 1) * DEG2RAD;
    const float up = (float)luaL_checknumber(L, 2) * DEG2RAD;
    const float across = (float)luaL_checknumber(L, 3) * DEG2RAD;
    const float down = (float)luaL_checknumber(L, 4) * DEG2RAD;
    const float seconds = (float)luaL_checknumber(L, 5);
    Vector3 forward = Vector3Subtract(g_camera.target, g_camera.position);
    if (Vector3LengthSqr(forward) < 1.0e-6f || seconds <= 0.0f)
        return 0;
    forward = Vector3Normalize(forward);
    Vector3 rightV = Vector3CrossProduct(forward, Vector3{ 0.0f, 1.0f, 0.0f });
    if (Vector3LengthSqr(rightV) < 1.0e-6f)
        return 0;
    rightV = Vector3Normalize(rightV);
    const Vector3 upV = Vector3CrossProduct(rightV, forward);
    auto look = [&](float r, float u) {
        return Vector3Normalize(Vector3Add(forward,
            Vector3Add(Vector3Scale(rightV, std::tan(r)), Vector3Scale(upV, std::tan(u)))));
    };
    const Vector3 from = look(right, up);
    const Vector3 to = look(right + across, up - down);
    const float angle = std::acos(std::clamp(Vector3DotProduct(from, to), -1.0f, 1.0f)) * RAD2DEG;
    g_WeatherSystem->LaunchShootingStar(from, Vector3Subtract(to, from), angle / seconds, seconds);
    return 0;
}

// Takes gold coins from the party. Returns false, and takes nothing, if the
// party does not have that much.
static int LuaRemovePartyGold(lua_State *L)
{
    if (g_LuaDebug) NPCDebugPrint("LUA: remove_party_gold called");
    const int gold_to_remove = (int)luaL_checkinteger(L, 1);
    lua_pushboolean(L, RemovePartyGold(gold_to_remove) ? 1 : 0);
    return 1;
}

static int LuaIncreaseNPCCombatLevel(lua_State *L)
{
    if (g_LuaDebug) NPCDebugPrint("LUA: increase_npc_combat_level called");
    int npc_id = luaL_checkinteger(L, 1);
    // Any usecode reference works: -356/356, -N, N, or the NPC's object id.
    npc_id = ResolveNpcNumber(npc_id);
    if (npc_id != 0 && (g_NPCData.find(npc_id) == g_NPCData.end() || !g_NPCData[npc_id]))
    {
        return 0;
    }
    int amount_to_increase = luaL_checkinteger(L, 2);

    if (npc_id == 0)
    {
        g_Player->SetCombat(g_Player->GetCombat() + amount_to_increase);
        g_Player->SetTrainingPoints(g_Player->GetTrainingPoints() - 1);
    }
    else
    {
        g_NPCData[npc_id]->combat += amount_to_increase;
        g_NPCData[npc_id]->training -= amount_to_increase;
    }

    return 0;
}

//  Parameters: shape, frame, cost per, amount
//  Return flags: 1 - success, 2 - too heavy, 3 - can't afford
// purchase_object(shape, frame, price, amount [, per_unit]): buys `amount`
// purchases at `price` each; each purchase is `per_unit` items (default 1,
// 12 for a dozen arrows). Returns 0 none, 1 bought, 2 too heavy, 3 not enough gold.
static int LuaPurchaseObject(lua_State *L)
{
    if (g_LuaDebug) NPCDebugPrint("LUA: purchase_object called");
    int shape = luaL_checkinteger(L, 1);
    int frame = luaL_checkinteger(L, 2);
    int cost_per = luaL_checkinteger(L, 3);
    int amount = luaL_checkinteger(L, 4);
    const int per_unit = std::max(1, (int)luaL_optinteger(L, 5, 1));

    //  Player aborted by choosing 0 units
    if (amount == 0)
    {
        lua_pushinteger(L, 0);
        return 1;
    }

    //  Check cost against the coins the party carries
    if (cost_per * amount > GetPartyGold())
    {
        lua_pushinteger(L, 3);
        return 1;
    }

    //  Whoever in the party can carry it takes it, Avatar first, as in the
    //  original's shop purchase (0x8F8). Quantity items arrive as stacks.
    const int items = amount * per_unit;
    std::vector<int> recipients;
    const int given = GivePartyItems(shape, ClampShapeFrame(frame), 0, items, recipients);
    if (given <= 0)
    {
        lua_pushinteger(L, 2);
        return 1;
    }

    //  Pay only for the purchases that were carried off (a partly-filled dozen counts).
    const int bought = (given + per_unit - 1) / per_unit;
    RemovePartyGold(cost_per * bought);

    //  Second result: the party members (objects) who took some, as add_party_items.
    lua_pushinteger(L, 1);
    lua_newtable(L);
    for (size_t k = 0; k < recipients.size(); ++k)
    {
        lua_pushinteger(L, static_cast<lua_Integer>(k + 1));
        lua_pushinteger(L, recipients[k]);
        lua_settable(L, -3);
    }
    return 2;
}

static int LuaSwitchTalkTo(lua_State *L)
{
    if (g_inProximityUsecode)
        return 0;
    if (!g_ConversationState) {
        return luaL_error(L, "ConversationState not initialized");
    }
    int npc_id = luaL_checkinteger(L, 1);
    int frame = 0;
    if (lua_gettop(L) > 1)
    {
        frame = luaL_checkinteger(L, 2);
    }
    if (g_LuaDebug) NPCDebugPrint("LUA: switch_talk_to called with " + std::to_string(npc_id));
    ConversationState::ConversationStep step;
    step.type = ConversationState::ConversationStepType::STEP_CHANGE_PORTRAIT;
    step.dialog = "";
    step.npcId = npc_id;
    step.frame = frame;
    g_ConversationState->AddStep(step);
    cout << "Switching talk to NPC ID: " << npc_id << "\n";

    return 0;
}

// A "book" is a static image with static text overlaid, so it encompasses scripts, plaques, signs and gravestones as well.
static int LuaOpenBook(lua_State *L)
{
    int book_type = luaL_checkinteger(L, 1);

    // Table: iterate over elements and add strings
    vector<string> bookText;
    int table_len = lua_rawlen(L, 2);
    for (int i = 1; i <= table_len; ++i)
    {
        lua_rawgeti(L, 2, i);
        if (lua_isstring(L, -1))
        {
            const char *thisBookText = lua_tostring(L, -1);
            bookText.push_back(thisBookText);
            std::cout << "Added book text: " << thisBookText << "\n";
        }
        else
        {
            std::cout << "Warning: Non-string element at index " << i << " ignored\n";
        }
    }

     lua_pop(L, 2); // Pop value and array

    GumpBook bookGump;
    bookGump.Setup(book_type, bookText);
    g_gumpManager->AddGump(make_shared<GumpBook>(bookGump));

    return 0;
}

// Exult display_runes. Arg order is (gump number, text). Gump 49 is a wooden
// sign, 50 a gravestone, 51 a gold plaque. A string or a line table both work.
static int LuaDisplaySign(lua_State *L)
{
    int gumpNum = 49;
    int textIndex = 2;
    const bool textFirst = lua_istable(L, 1) || (lua_isstring(L, 1) && !lua_isnumber(L, 1));
    if (textFirst)
    {
        textIndex = 1;
        gumpNum = static_cast<int>(lua_tointeger(L, 2));
    }
    else if (lua_gettop(L) >= 1)
    {
        gumpNum = static_cast<int>(lua_tointeger(L, 1));
    }

    vector<string> lines;
    if (lua_istable(L, textIndex))
    {
        const int count = static_cast<int>(lua_rawlen(L, textIndex));
        for (int i = 1; i <= count; ++i)
        {
            lua_rawgeti(L, textIndex, i);
            if (lua_isstring(L, -1))
            {
                lines.emplace_back(lua_tostring(L, -1));
            }
            lua_pop(L, 1);
        }
    }
    else if (lua_isstring(L, textIndex))
    {
        lines.emplace_back(lua_tostring(L, textIndex));
    }

    int bookType = static_cast<int>(BookType::BOOK_WOODEN_SIGN);
    if (gumpNum == 50)
    {
        bookType = static_cast<int>(BookType::BOOK_GRAVESTONE);
    }
    else if (gumpNum == 51)
    {
        bookType = static_cast<int>(BookType::BOOK_PLAQUE);
    }

    GumpBook signGump;
    signGump.Setup(bookType, lines);
    g_gumpManager->AddGump(make_shared<GumpBook>(signGump));
    return 0;
}

// static int LuaWait(lua_State *L)
// {
//     if (g_LuaDebug)
//     {
//         NPCDebugPrint("LUA: wait called");
//     }
//
//     // Validate argument
//     if (lua_gettop(L) != 1 || !lua_isnumber(L, 1))
//     {
//         luaL_error(L, "Expected one number argument (seconds)");
//         return 0;
//     }
//
//     // Get delay time and current game time
//     double delay = lua_tonumber(L, 1);
//     if (delay < 0)
//     {
//         luaL_error(L, "Delay must be non-negative");
//         return 0;
//     }
//
//     // Add coroutine to waiting list
//     g_mainState->m_waitTime = delay;
//
//     // Yield coroutine
//     return lua_yield(L, 0);
// }

// static int LuaWait(lua_State *L)
// {
//     if (g_LuaDebug)
//     {
//         NPCDebugPrint("LUA: wait called");
//     }
//
//     if (lua_gettop(L) != 1 || !lua_isnumber(L, 1))
//     {
//         luaL_error(L, "Expected one number argument (seconds)");
//         return 0;
//     }
//
//     double delay = lua_tonumber(L, 1);
//     if (delay < 0)
//     {
//         luaL_error(L, "Delay must be non-negative");
//         return 0;
//     }
//
//     if (!lua_isthread(L, -1))
//     {
//         luaL_error(L, "wait must be called from a coroutine");
//         return 0;
//     }
//
//     // Push delay as yield result
//     lua_pushnumber(L, delay);
//     return lua_yield(L, 1);
// }

static int LuaShowUIElements(lua_State *L)
{
    if (g_LuaDebug) NPCDebugPrint("LUA: block_input called");
    g_mainState->m_showUIElements = true;
    return 0;
}

static int LuaHideUIElements(lua_State *L)
{
    if (g_LuaDebug) NPCDebugPrint("LUA: block_input called");
    g_mainState->m_showUIElements = false;
    return 0;
}


static int LuaBlockInput(lua_State *L)
{
    if (g_LuaDebug) NPCDebugPrint("LUA: block_input called");
    g_allowInput = false;
    return 0;
}

static int LuaResumeInput(lua_State *L)
{
    if (g_LuaDebug) NPCDebugPrint("LUA: resume_input called");
    g_allowInput = true;
    return 0;
}

static int LuaSetPause(lua_State *L)
{
    if (g_LuaDebug) NPCDebugPrint("LUA: pause_game called");
    int paused = luaL_checkinteger(L, 1);
    g_mainState->m_paused = bool(paused);
    return 0;
}

static int LuaFadeIn(lua_State *L)
{
    if (g_LuaDebug) NPCDebugPrint("LUA: fade_in called");
    const float duration = (float)luaL_checknumber(L, 1);
    g_mainState->m_fadeState = MainState::FadeState::FADE_IN;
    g_mainState->m_fadeDuration = duration;
    g_mainState->m_fadeTime = duration;
    return 0;
}

static int LuaFadeOut(lua_State *L)
{
    if (g_LuaDebug) NPCDebugPrint("LUA: fade_out called");
    const float duration = (float)luaL_checknumber(L, 1);
    g_mainState->m_fadeState = MainState::FadeState::FADE_OUT;
    g_mainState->m_fadeDuration = duration;
    g_mainState->m_fadeTime = 0;
    return 0;
}

// start_cutscene(): the calling script takes the game over until it ends
// (MainState::BeginCutscene).
// The "Auto-eat on rest" setting of the options menu.
static int LuaAutoEatOnRest(lua_State *L)
{
    lua_pushboolean(L, GetAutoEatOnRest());
    return 1;
}

static int LuaStartCutscene(lua_State *L)
{
    const std::string script = g_ScriptingSystem->GetFuncNameFromCo(L);
    if (g_mainState && !script.empty())
        g_mainState->BeginCutscene(script);
    return 0;
}

// 0x0078 | advance_time(ticks): 25 ticks a minute, 1500 an hour
static int LuaAdvanceTime(lua_State *L)
{
    const int ticks = (int)luaL_checkinteger(L, 1);
    if (ticks > 0)
        SkipGameMinutes(ticks / 25);
    return 0;
}

static int LuaIsConversationRunning(lua_State *L)
{
    if (g_LuaDebug) NPCDebugPrint("LUA: is_conversation_running called");
    bool running = g_ConversationState && g_StateMachine->GetCurrentState() == STATE_CONVERSATIONSTATE;
    DebugPrint("Conversation is running: " + string(running ? "true" : "false"));
    lua_pushboolean(L, running);
    return 1;
}

// animate_object(object_id, seconds)
// Plays the object's model animation for that long. For props an NPC is working
// (spinning wheel, loom): their frames all share one model, so changing the
// frame shows nothing.
static int LuaAnimateObject(lua_State *L)
{
    U7Object* object = GetObjectFromID((int)luaL_checkinteger(L, 1));
    if (object)
        object->AnimateMeshFor((float)luaL_checknumber(L, 2));
    return 0;
}

static int LuaSetModelAnimationFrame(lua_State *L)
{
    int object_id = luaL_checkinteger(L, 1);
    string anim = luaL_checkstring(L, 2);
    int frame = luaL_checkinteger(L, 3);
    if (g_objectList.find(object_id) != g_objectList.end())
    {
        if (g_LuaDebug) NPCDebugPrint("LUA: set_model_animation_frame called on object ID " + to_string(object_id) + " anim " + anim + " frame " + to_string(frame));
        g_objectList[object_id]->m_shapeData->m_customMesh->SetAnimationFrame(anim, frame);
    }
    return 0;
}

// play_model_animation(object, clip [, holdFrom, holdTo]) -> true if started.
// Plays one clip of the object's model once from its start, at its authored
// speed, then holds the last frame. With holdFrom/holdTo (seconds into the clip)
// that span loops until release_model_animation, then the clip plays on to its
// end.
static int LuaPlayModelAnimation(lua_State *L)
{
    U7Object* object = GetObjectFromID((int)luaL_checkinteger(L, 1));
    const std::string anim = luaL_optstring(L, 2, "idle");
    const float holdFrom = (float)luaL_optnumber(L, 3, -1.0);
    const float holdTo = (float)luaL_optnumber(L, 4, -1.0);
    lua_pushboolean(L, object && object->BeginMeshOneShot(anim, holdFrom, holdTo));
    return 1;
}

// release_model_animation(object): end the hold; the clip goes on from the end
// of the held span to its own end.
static int LuaReleaseModelAnimation(lua_State *L)
{
    U7Object* object = GetObjectFromID((int)luaL_checkinteger(L, 1));
    if (object)
        object->ReleaseMeshHold();
    return 0;
}

// is_model_animation_playing(object): true until a play_model_animation clip
// has reached its last frame (a held clip counts as playing).
static int LuaIsModelAnimationPlaying(lua_State *L)
{
    U7Object* object = GetObjectFromID((int)luaL_checkinteger(L, 1));
    lua_pushboolean(L, object && object->IsMeshOneShotPlaying());
    return 1;
}

// NPC from npc.dat first. A world object only if set_schedule_type armed it.
static U7Object* ResolveScheduleActor(int id)
{
    auto nit = g_NPCData.find(id);
    if (nit != g_NPCData.end() && nit->second)
    {
        auto oit = g_objectList.find(nit->second->m_objectID);
        if (oit != g_objectList.end())
            return oit->second.get();
        return nullptr;
    }

    U7Object* obj = GetObjectFromID(id);
    if (!obj)
        return nullptr;
    if (obj->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC)
        return nullptr;
    if (!obj->m_usecodeObjectSchedule)
        return nullptr;
    return obj;
}

// Set NPC frame (for changing appearance - standing, sitting, lying down, etc.)
// This is the same as LuaNPCFrame defined later, kept here for backwards compatibility
static int LuaSetNPCFrame(lua_State *L)
{
    int npc_id = luaL_checkinteger(L, 1);
    int frame = luaL_checkinteger(L, 2);

    U7Object* npc = ResolveScheduleActor(npc_id);
    if (!npc)
        return 0;

    // Sit/sleep frames must go through the pose override (halts pathing + draws
    // Exult sit/sleep art). Plain SetFrame alone would be overwritten by walk anim.
    if (frame == 10 || frame == 26)
    {
        npc->SetOverrideFrame(npc->GetSitFrameForFacing());
        return 0;
    }
    if (frame == 13 || frame == 29)
    {
        npc->SetOverrideFrame(npc->GetSleepFrameForFacing());
        return 0;
    }

    // Standing / walk frames: leave furniture immediately. Activity scripts call
    // npc_frame(0) when switching to stand/wander — without this they stay seated
    // until a later schedule path clears the override (noticeable stand-up lag).
    if (npc->IsSittingPose() || npc->IsSleepingPose() || npc->GetFurnitureObjectId() >= 0)
        npc->ClearOverrideFrame();

    npc->SetFrame(frame);
    return 0;
}

static int LuaSetObjectVisibility(lua_State *L)
{
    int object_id = luaL_checkinteger(L, 1);
    bool visible = lua_toboolean(L, 2);

    if (g_objectList.find(object_id) != g_objectList.end())
    {
        if (g_LuaDebug) NPCDebugPrint("LUA: set_object_visibility called on object " + to_string(object_id) +
        " set to " + to_string(visible));
        g_objectList[object_id]->m_ShouldDraw = visible;
    }
    return 0;
}

static int LuaSetNPCVisibility(lua_State *L)
{
    int npc_id = luaL_checkinteger(L, 1);
    bool visible = lua_toboolean(L, 2);

    if (g_objectList.find(g_NPCData[npc_id]->m_objectID) != g_objectList.end())
    {
        if (g_LuaDebug) NPCDebugPrint("LUA: set_object_visibility called on " + to_string(npc_id) +
        " set to " + to_string(visible));
        g_objectList[g_NPCData[npc_id]->m_objectID]->m_ShouldDraw = visible;
    }
    return 0;
}

static int LuaAbort(lua_State *L)
{
    if (g_LuaDebug) NPCDebugPrint("LUA: abort called - terminating script");
    return luaL_error(L, "SCRIPT_ABORTED");
}

// ============================================================================
// EXULT INTRINSICS - HIGH PRIORITY
// ============================================================================

// 0x000E | find_nearest
// Exult/engine: (objectref, shape, max_distance)
// Decompiler often: (max_distance, shape, objectref)
static int LuaFindNearest(lua_State *L)
{
    int a1 = (int)lua_tointeger(L, 1);
    int a2 = (int)lua_tointeger(L, 2);
    int a3 = (int)lua_tointeger(L, 3);

    int object_id = a1;
    int shape = a2;
    int max_distance = a3;

    // Reversed: small distance first, shape in middle, ref last (npc/object id).
    const bool reversed = (a1 >= 0 && a1 <= 256) &&
        (a2 > 1 && a2 < 1024) &&
        (a3 < 0 || a3 > 256 || GetObjectFromID(a3) != nullptr);
    if (reversed && GetObjectFromID(a1) == nullptr)
    {
        max_distance = a1;
        shape = a2;
        object_id = a3;
    }

    if (object_id == 356 || object_id == -356)
    {
        if (g_NPCData.find(0) != g_NPCData.end() && g_NPCData[0])
            object_id = g_NPCData[0]->m_objectID;
    }

    // Validate source object exists
    if (g_objectList.find(object_id) == g_objectList.end())
    {
        lua_pushnil(L);
        return 1;
    }

    Vector3 source_pos = g_objectList[object_id]->GetPos();
    int closest_id = -1;
    int best_dist_sq = max_distance * max_distance + 1;
    // Negative distances only accept a tile or two under the test above.
    const int reach = max_distance < 0 ? 1 : max_distance;

    ForObjectsNear(source_pos.x, source_pos.z, reach, [&](U7Object* candidate)
    {
        const int candidate_id = candidate->m_ID;

        // Skip self
        if (candidate_id == object_id)
            return;

        // Check if shape matches (or shape == -1 for any object). A dead NPC or
        // monster stays its own object, drawn as remains; the original found
        // bodies by their remains shape (healers look for 400 and 414).
        if (shape != -1 && candidate->m_ObjectType != shape
            && GetRemainsShapeForDeadObject(candidate) != shape)
            return;

        // Calculate distance squared (Chebyshev-ish, but using actual distance for better accuracy)
        Vector3 candidate_pos = candidate->GetPos();
        int dx = (int)abs(candidate_pos.x - source_pos.x);
        int dy = (int)abs(candidate_pos.y - source_pos.y);
        int dz = (int)abs(candidate_pos.z - source_pos.z);
        int dist_sq = dx * dx + dy * dy + dz * dz;

        // Check if within range and closer than previous best
        if (dist_sq < best_dist_sq)
        {
            best_dist_sq = dist_sq;
            closest_id = candidate_id;
        }
    });

    if (closest_id == -1)
    {
        lua_pushnil(L);
    }
    else
    {
        lua_pushinteger(L, closest_id);
    }
    return 1;
}

// Depth-first search of a container and everything nested in it.
// Returns the first matching object id, or -1.
static int FindMatchingInContainerTree(U7Object* container, const ContItemsArgs& args, int depth)
{
    if (!container || depth > 8)
        return -1;
    for (int item_id : container->m_inventory)
    {
        U7Object* item = GetObjectFromID(item_id);
        if (!item)
            continue;
        if (MatchesShapeQualityFrame(item->m_ObjectType, item->m_Quality, item->m_Frame,
                                     args.shape, args.quality, args.frame))
            return item_id;
    }
    for (int item_id : container->m_inventory)
    {
        U7Object* item = GetObjectFromID(item_id);
        if (!item || !item->m_isContainer || item->m_inventory.empty())
            continue;
        int found = FindMatchingInContainerTree(item, args, depth + 1);
        if (found != -1)
            return found;
    }
    return -1;
}

// 0x0029 | find_object — first matching item in a container (nil if none).
// Accepts Exult (container, shape, quality, frame) or reversed decompiler order.
static int LuaFindObject(lua_State *L)
{
    ContItemsArgs args = ParseFindObjectArgs(L);
    if (g_LuaDebug)
        NPCDebugPrint(std::string("LUA: find_object ") + ContItemsArgsToString(args));

    // Like Exult, search nested containers too (a bag inside the backpack, etc.).
    int found = FindMatchingInContainerTree(ResolveContainerForSearch(args.containerId), args, 0);

    // For an NPC ref the search above starts in the backpack; NPCs who are not
    // in the party often carry things on their body instead, so search that too.
    if (found == -1)
    {
        int absId = args.containerId < 0 ? -args.containerId : args.containerId;
        int npcId = -1;
        if (absId == 356 || absId == 357)
            npcId = 0;
        else if (absId <= 255)
            npcId = absId;
        if (npcId >= 0)
            found = FindMatchingInContainerTree(ResolvePartyMemberObject(npcId), args, 0);

        // The whole party (357): like Exult, every member's things count.
        if (found == -1 && absId == 357 && g_Player)
        {
            for (int memberId : g_Player->GetPartyMemberIds())
            {
                if (memberId == 0)
                    continue;
                found = FindMatchingInContainerTree(ResolvePartyMemberObject(memberId), args, 0);
                if (found != -1)
                    break;
            }
        }
    }

    if (found == -1)
        lua_pushnil(L);
    else
        lua_pushinteger(L, found);
    return 1;
}

// add_spell(spell, 0, spellbook): writes a spell (0-71) into a spellbook.
// Like Exult, returns false if the book already has it.
static int LuaAddSpell(lua_State *L)
{
    const int spell = (int)luaL_checkinteger(L, 1);
    const int bookId = (int)luaL_checkinteger(L, 3);
    U7Object* book = GetObjectFromID(bookId);
    if (!book || book->m_ObjectType != 761 || spell < 0 || spell >= 72)
    {
        lua_pushboolean(L, 0);
        return 1;
    }
    unsigned char& circle = book->m_spellCircles[spell / 8];
    const unsigned char bit = static_cast<unsigned char>(1 << (spell % 8));
    if (circle & bit)
    {
        lua_pushboolean(L, 0);
        return 1;
    }
    circle |= bit;
    lua_pushboolean(L, 1);
    return 1;
}

// 0x0019 | get_distance
static int LuaGetDistanceBetween(lua_State *L)
{
    int obj1_id = (int)lua_tointeger(L, 1);
    int obj2_id = (int)lua_tointeger(L, 2);

    // Get both objects
    if (g_objectList.find(obj1_id) == g_objectList.end() ||
        g_objectList.find(obj2_id) == g_objectList.end())
    {
        lua_pushinteger(L, 0);
        return 1;
    }

    U7Object* obj1 = g_objectList[obj1_id].get();
    U7Object* obj2 = g_objectList[obj2_id].get();

    // Calculate Chebyshev distance (tile-based, like Exult)
    Vector3 pos1 = obj1->GetPos();
    Vector3 pos2 = obj2->GetPos();

    int dx = abs((int)pos1.x - (int)pos2.x);
    int dz = abs((int)pos1.z - (int)pos2.z);
    int distance = (dx > dz) ? dx : dz; // max(dx, dz)

    lua_pushinteger(L, distance);
    return 1;
}

// Direction 0-7 must match UC_FACE_DIR / Exult: 0=N, 1=NE, 2=E, 3=SE, 4=S, 5=SW, 6=W, 7=NW.
// Engine axes: +X east, +Z south, so north is -Z.
static int DirectionFromDelta(float dx, float dz)
{
    if (dx * dx + dz * dz < 1e-8f)
        return 0;

    float degrees = atan2f(dx, -dz) * (180.0f / 3.14159265f);
    if (degrees < 0.0f)
        degrees += 360.0f;

    int direction = (int)((degrees + 22.5f) / 45.0f) % 8;
    if (direction < 0)
        direction += 8;
    return direction;
}

// find_screen_direction(fromId, tileX, tileZ): the world direction (0 = north,
// clockwise) of a click, judged on screen. The camera's turn and tilt crowd
// some directions' lines together on screen (with the isometric view N, NE and
// E all point right, 30 degrees apart, while SE points straight down), so
// find_direction's even world wedges look very narrow there. Instead each
// direction gets an even 45 degree fan of the screen, in the same order,
// turned to sit as close as it can to where the directions' lines really
// point. For picking by click (the Orb of the Moons).
static int LuaFindScreenDirection(lua_State *L)
{
    int from_obj_id = (int)lua_tointeger(L, 1);
    if (g_objectList.find(from_obj_id) == g_objectList.end() || !lua_isnumber(L, 2) || !lua_isnumber(L, 3))
    {
        lua_pushinteger(L, 0);
        return 1;
    }

    const Vector3 from = g_objectList[from_obj_id]->GetPos();
    const float tx = (float)lua_tonumber(L, 2);
    const float tz = (float)lua_tonumber(L, 3);

    const Vector2 s0 = GetWorldToScreen(from, g_camera);
    const Vector2 s1 = GetWorldToScreen(Vector3{ tx, from.y, tz }, g_camera);
    const float cx = s1.x - s0.x;
    const float cy = s1.y - s0.y;
    if (cx * cx + cy * cy < 1.0f)
    {
        lua_pushinteger(L, DirectionFromDelta(tx - from.x, tz - from.z));
        return 1;
    }

    // Screen angle of each direction's line out from the object.
    float lineAngle[8];
    for (int dir = 0; dir < 8; ++dir)
    {
        // Direction 0 is north (-z), then clockwise in 45 degree steps.
        const float a = (float)dir * (PI / 4.0f);
        const Vector3 step = { from.x + sinf(a) * 4.0f, from.y, from.z - cosf(a) * 4.0f };
        const Vector2 sd = GetWorldToScreen(step, g_camera);
        lineAngle[dir] = atan2f(sd.y - s0.y, sd.x - s0.x);
    }

    // Fans go round the screen the same way the lines do (clockwise unless the
    // view is mirrored). Their turn is the circular mean of each line's
    // offset from an even 45 degree step.
    const float sweep = PI / 4.0f;
    float bestBase = 0.0f;
    float bestSign = 1.0f;
    float bestFit = -1.0f;
    for (float sign : { 1.0f, -1.0f })
    {
        float sx = 0.0f;
        float sy = 0.0f;
        for (int dir = 0; dir < 8; ++dir)
        {
            const float off = lineAngle[dir] - sign * sweep * (float)dir;
            sx += cosf(off);
            sy += sinf(off);
        }
        const float fit = sqrtf(sx * sx + sy * sy);
        if (fit > bestFit)
        {
            bestFit = fit;
            bestBase = atan2f(sy, sx);
            bestSign = sign;
        }
    }

    float rel = (atan2f(cy, cx) - bestBase) * bestSign;
    rel = fmodf(rel + sweep * 0.5f, 2.0f * PI);
    if (rel < 0.0f)
        rel += 2.0f * PI;
    const int dir = ((int)(rel / sweep)) % 8;
    lua_pushinteger(L, dir);
    return 1;
}

// 0x001A | find_direction
// find_direction(fromId, toId) or find_direction(fromId, tileX, tileZ).
static int LuaFindDirectionBetween(lua_State *L)
{
    int from_obj_id = (int)lua_tointeger(L, 1);
    if (g_objectList.find(from_obj_id) == g_objectList.end())
    {
        lua_pushinteger(L, 0);
        return 1;
    }

    Vector3 from_pos = g_objectList[from_obj_id]->GetPos();

    if (lua_gettop(L) >= 3 && lua_isnumber(L, 2) && lua_isnumber(L, 3))
    {
        const float dx = (float)lua_tonumber(L, 2) - from_pos.x;
        const float dz = (float)lua_tonumber(L, 3) - from_pos.z;
        lua_pushinteger(L, DirectionFromDelta(dx, dz));
        return 1;
    }

    int to_obj_id = (int)lua_tointeger(L, 2);
    if (g_objectList.find(to_obj_id) == g_objectList.end())
    {
        lua_pushinteger(L, 0);
        return 1;
    }

    Vector3 to_pos = g_objectList[to_obj_id]->GetPos();
    lua_pushinteger(L, DirectionFromDelta(to_pos.x - from_pos.x, to_pos.z - from_pos.z));
    return 1;
}

// 0x0087 | direction_from
static int LuaDirectionFrom(lua_State *L)
{
    int object_id = (int)lua_tointeger(L, 1);

    // This returns the object's current facing direction
    if (g_objectList.find(object_id) == g_objectList.end())
    {
        lua_pushinteger(L, 0);
        return 1;
    }

    U7Object* obj = g_objectList[object_id].get();

    // Convert object's angle to 0-7 direction
    float degrees = obj->m_Angle;
    if (degrees < 0) degrees += 360.0f;

    int direction = (int)((degrees + 22.5f) / 45.0f) % 8;

    lua_pushinteger(L, direction);
    return 1;
}

// 0x0028 | count_objects
// Stack size of a quantity item (shape class 3, e.g. coins); 1 for anything else.
// Same rule as Exult get_quantity: quality & 0x7f, with 0 meaning 1.
static int GetObjectQuantity(const U7Object* obj)
{
    if (!obj)
        return 0;
    const int shape = obj->m_shapeData ? obj->m_shapeData->GetShape() : obj->m_ObjectType;
    if (shape >= 0 && shape < 1024 && g_objectDataTable[shape].m_shapeType == 3)
    {
        const int q = obj->m_Quality & 0x7f;
        return q ? q : 1;
    }
    return 1;
}

static bool IsQuantityObject(const U7Object* obj)
{
    if (!obj)
        return false;
    const int shape = obj->m_shapeData ? obj->m_shapeData->GetShape() : obj->m_ObjectType;
    return shape >= 0 && shape < 1024 && g_objectDataTable[shape].m_shapeType == 3;
}

// Every matching item in a container and everything nested in it.
static void CollectMatchingDeep(U7Object* container, const ContItemsArgs& args,
                                std::vector<int>& outIds, int depth)
{
    if (!container || depth > 8)
        return;
    for (int item_id : container->m_inventory)
    {
        U7Object* item = GetObjectFromID(item_id);
        if (!item)
            continue;
        if (MatchesShapeQualityFrame(item->m_ObjectType, item->m_Quality, item->m_Frame,
                                     args.shape, args.quality, args.frame))
            outIds.push_back(item_id);
        if (item->m_isContainer && !item->m_inventory.empty())
            CollectMatchingDeep(item, args, outIds, depth + 1);
    }
}

// Everything the party carries: each member's body, backpack and bags, Avatar first.
static void CollectMatchingFromPartyDeep(const ContItemsArgs& args, std::vector<int>& outIds)
{
    if (!g_Player)
        return;
    std::vector<int> order = {0};
    for (int id : g_Player->GetPartyMemberIds())
    {
        if (id != 0)
            order.push_back(id);
    }
    for (int npcId : order)
    {
        U7Object* body = ResolvePartyMemberObject(npcId);
        if (body)
            CollectMatchingDeep(body, args, outIds, 0);
        else
            CollectMatchingDeep(GetPartyMemberBackpack(npcId), args, outIds, 0);
    }
}

static int LuaCountObjects(lua_State *L)
{
    // Same Exult/reversed layouts as find_object / get_container_objects.
    ContItemsArgs args = ParseFindObjectArgs(L);

    // Like Exult, count every unit (a stack of 30 coins counts 30), bags included.
    std::vector<int> matches;
    if (IsPartyContainerRef(args.containerId))
        CollectMatchingFromPartyDeep(args, matches);
    else
        CollectMatchingDeep(ResolveContainerForSearch(args.containerId), args, matches, 0);

    int count = 0;
    for (int item_id : matches)
        count += GetObjectQuantity(GetObjectFromID(item_id));

    lua_pushinteger(L, count);
    return 1;
}

// 0x0030 | find_nearby_avatar
static int LuaFindNearbyAvatar(lua_State *L)
{
    int shape = (int)lua_tointeger(L, 1);
    int max_distance = 40;  // Broad search; Exult uses a large default

    lua_newtable(L);
    int table_index = 1;

    if (!g_Player || !g_Player->GetAvatarObject())
    {
        return 1;  // empty table
    }

    Vector3 player_pos = g_Player->GetAvatarObject()->m_Pos;

    for (const auto& pair : g_objectList)
    {
        int candidate_id = pair.first;
        U7Object* candidate = pair.second.get();
        if (candidate == nullptr || candidate->m_isContained)
            continue;

        if (!IsUsecodeAny(shape) && shape != 0 && candidate->m_ObjectType != shape)
            continue;

        Vector3 candidate_pos = candidate->GetPos();
        int dx = (int)std::abs(candidate_pos.x - player_pos.x);
        int dz = (int)std::abs(candidate_pos.z - player_pos.z);
        int distance = (dx > dz) ? dx : dz;

        if (distance <= max_distance)
        {
            lua_pushinteger(L, candidate_id);
            lua_rawseti(L, -2, table_index++);
        }
    }

    return 1;
}

// 0x0016 | get_item_quantity
static int LuaGetItemQuantity(lua_State *L)
{
    int object_id = (int)lua_tointeger(L, 1);

    if (g_objectList.find(object_id) == g_objectList.end())
    {
        lua_pushinteger(L, 0);
        return 1;
    }

    U7Object* obj = g_objectList[object_id].get();
    // In Ultima 7, quality field is used as quantity for stackable items (shape type 3)
    // For stackable items, lower 7 bits = quantity, high bit (0x80) is a flag
    // For non-stackable items, quantity is implicitly 1
    int quantity = 1;
    if (obj->m_shapeData)
    {
        int shape = obj->m_shapeData->GetShape();
        if (shape >= 0 && shape < 1024 && g_objectDataTable[shape].m_shapeType == 3)
        {
            quantity = obj->m_Quality & 0x7f;
            if (quantity == 0) quantity = 1;
        }
    }

    lua_pushinteger(L, quantity);
    return 1;
}

// 0x0017 | set_item_quantity
static int LuaSetItemQuantity(lua_State *L)
{
    int object_id = (int)lua_tointeger(L, 1);
    int quantity = (int)lua_tointeger(L, 2);

    if (g_objectList.find(object_id) == g_objectList.end())
    {
        return 0;
    }

    U7Object* obj = g_objectList[object_id].get();
    // Set quality field which represents quantity for stackable items
    // Preserve the high bit (0x80) flag when setting quantity
    if (obj->m_shapeData)
    {
        int shape = obj->m_shapeData->GetShape();
        if (shape >= 0 && shape < 1024 && g_objectDataTable[shape].m_shapeType == 3)
        {
            obj->m_Quality = (quantity & 0x7f) | (obj->m_Quality & 0x80);
        }
    }
    // For non-stackable items, don't modify quality field based on "quantity"
    
    // TODO: If quantity reaches 0, should the object be destroyed?
    // Exult does this, but leaving it for now to avoid breaking things

    return 0;
}

// 0x002B | remove_party_items
// Party member list stores NPC ids; resolve to world object.
static U7Object* ResolvePartyMemberObject(int partyNpcId)
{
    if (g_NPCData.find(partyNpcId) != g_NPCData.end() && g_NPCData[partyNpcId])
    {
        auto it = g_objectList.find(g_NPCData[partyNpcId]->m_objectID);
        if (it != g_objectList.end())
            return it->second.get();
    }
    auto it = g_objectList.find(partyNpcId);
    if (it != g_objectList.end())
        return it->second.get();
    return nullptr;
}

// Carried loot goes in the equipped backpack, never the NPC object itself.
static U7Object* GetPartyMemberBackpack(int partyNpcId)
{
    if (g_NPCData.find(partyNpcId) == g_NPCData.end() || !g_NPCData[partyNpcId])
        return nullptr;
    int backpackId = g_NPCData[partyNpcId]->GetEquippedItem(EquipmentSlot::SLOT_BACKPACK);
    if (backpackId < 0)
        return nullptr;
    return GetObjectFromID(backpackId);
}

// Units the whole party carries, bags included.
static int CountPartyUnits(int shape, int quality, int frame)
{
    ContItemsArgs match;
    match.shape = shape;
    match.quality = quality;
    match.frame = frame;

    std::vector<int> matches;
    CollectMatchingFromPartyDeep(match, matches);

    int count = 0;
    for (int item_id : matches)
        count += GetObjectQuantity(GetObjectFromID(item_id));
    return count;
}

// Takes `count` units from the party, Avatar first. Like Exult, if the party
// does not have enough, nothing is taken. A stack shrinks instead of vanishing.
static bool RemovePartyUnits(int shape, int quality, int frame, int count)
{
    if (!g_Player || count <= 0 || IsUsecodeAny(shape))
        return false;

    ContItemsArgs match;
    match.shape = shape;
    match.quality = quality;
    match.frame = frame;

    std::vector<int> matches;
    CollectMatchingFromPartyDeep(match, matches);

    int available = 0;
    for (int item_id : matches)
        available += GetObjectQuantity(GetObjectFromID(item_id));
    if (available < count)
        return false;

    int remaining = count;
    for (int item_id : matches)
    {
        if (remaining <= 0)
            break;
        U7Object* item = GetObjectFromID(item_id);
        if (!item)
            continue;
        const int quantity = GetObjectQuantity(item);
        if (IsQuantityObject(item) && quantity > remaining)
        {
            SetStackQuantity(item, quantity - remaining);
            if (U7Object* holder = GetObjectFromID(item->m_containingObjectId))
                holder->InvalidateWeightCache();
            remaining = 0;
            break;
        }
        remaining -= quantity;
        DestroyObjectByID(item_id);
    }
    return true;
}

// Largest stack of a quantity item (Exult caps stacks at 100).
static constexpr int kMaxStackQuantity = 100;

// Shapes whose picture shows the pile size (Exult shape_info.txt, quantity_frames).
// Ammo uses frames 24-31; coins, lockpicks and musket ammo use 0-7.
static int QuantityFrameBase(int shape)
{
    switch (shape)
    {
        case 417: case 723: case 948:                         // bolts
        case 554: case 556: case 558: case 560: case 568: case 722:  // arrows
            return 24;
        case 581:   // musket ammo
        case 627:   // lockpicks
        case 644:   // gold coins
            return 0;
        default:
            return -1;
    }
}

// Sets a stack's quantity and, for coins/arrows/etc., the matching pile picture.
// Same frame rule as Exult's modify_quantity ("Verified" against the original).
static void SetStackQuantity(U7Object* item, int quantity)
{
    if (!item)
        return;
    item->m_Quality = (item->m_Quality & 0x80) | (quantity & 0x7f);
    const int base = QuantityFrameBase(item->m_ObjectType);
    if (base >= 0 && quantity > 0)
        item->SetFrame(base + (quantity > 12 ? 7 : (quantity > 6 ? 6 : quantity - 1)));
}

// A spot in the container window not covered by another item, so a new pile
// does not hide under something else. Falls back to the top-left corner.
static Vector2 FindFreeInventorySpot(U7Object* container, U7Object* item)
{
    if (!container || !item || !item->m_shapeData)
        return { 0.0f, 0.0f };
    const float w = float(item->m_shapeData->GetDefaultTextureImage().width);
    const float h = float(item->m_shapeData->GetDefaultTextureImage().height);
    // Fits inside the smallest container window (bag/basket/chest boxes).
    const float areaW = 90.0f;
    const float areaH = 40.0f;
    for (float y = 0.0f; y + h <= areaH; y += 4.0f)
    {
        for (float x = 0.0f; x + w <= areaW; x += 4.0f)
        {
            const Rectangle spot = { x, y, w, h };
            bool covered = false;
            for (int other_id : container->m_inventory)
            {
                U7Object* other = GetObjectFromID(other_id);
                if (!other || other == item || !other->m_shapeData)
                    continue;
                const Rectangle r = { other->m_InventoryPos.x, other->m_InventoryPos.y,
                    float(other->m_shapeData->GetDefaultTextureImage().width),
                    float(other->m_shapeData->GetDefaultTextureImage().height) };
                if (CheckCollisionRecs(spot, r))
                {
                    covered = true;
                    break;
                }
            }
            if (!covered)
                return { x, y };
        }
    }
    return { 0.0f, 0.0f };
}

// Puts `count` units into a container and returns how many went in.
// Quantity items (coins, arrows, reagents) top up existing stacks and then
// form new stacks of up to 100; anything else is one object per unit.
// Like Exult's add_quantity, coins and arrows merge whatever their pile
// picture, since the picture only shows the pile size.
static int AddUnitsToContainer(U7Object* container, int shape, int frame, int quality, int count)
{
    if (!container || count <= 0 || shape <= 0 || shape >= 1024)
        return 0;

    const bool stackable = g_objectDataTable[shape].m_shapeType == 3;
    const bool pileFrames = QuantityFrameBase(shape) >= 0;
    int given = 0;

    if (stackable)
    {
        for (int item_id : container->m_inventory)
        {
            if (given >= count)
                break;
            U7Object* item = GetObjectFromID(item_id);
            if (!item || item->m_ObjectType != shape)
                continue;
            if (!pileFrames && item->m_Frame != frame)
                continue;
            const int quantity = GetObjectQuantity(item);
            const int room = kMaxStackQuantity - quantity;
            if (room <= 0)
                continue;
            const int add = std::min(room, count - given);
            SetStackQuantity(item, quantity + add);
            given += add;
        }
        if (given > 0)
            container->InvalidateWeightCache();
    }

    while (given < count)
    {
        const int object_id = (int)GetNextID();
        U7Object* obj = AddObject(shape, frame, object_id,
                                  kEtherealVoidPos.x, kEtherealVoidPos.y, kEtherealVoidPos.z);
        if (!obj)
            break;

        UnassignObjectChunk(obj);
        const int units = stackable ? std::min(kMaxStackQuantity, count - given) : 1;
        obj->m_Quality = quality;
        obj->m_Visible = false;
        obj->m_isContained = false;
        obj->m_containingObjectId = -1;
        if (frame != 0)
            obj->SetFrame(frame);
        if (stackable)
            SetStackQuantity(obj, units);

        AddObjectToContainer(object_id, container->m_ID);
        if (obj->m_containingObjectId != container->m_ID &&
            !container->IsInInventoryById(object_id))
        {
            // Did not fit: drop the orphan.
            g_objectList.erase(object_id);
            break;
        }
        obj->m_InventoryPos = FindFreeInventorySpot(container, obj);
        given += units;
    }
    return given;
}

// Gold is the coins the party carries (shape 644), as in the original game
// and Exult. There is no separate gold counter.
static constexpr int kGoldCoinShape = 644;

int GetPartyGold()
{
    return CountPartyUnits(kGoldCoinShape, kUsecodeAny, kUsecodeAny);
}

bool RemovePartyGold(int amount)
{
    if (amount <= 0)
        return true;
    return RemovePartyUnits(kGoldCoinShape, kUsecodeAny, kUsecodeAny, amount);
}

int AddPartyGold(int amount)
{
    if (!g_Player || amount <= 0)
        return 0;
    std::vector<int> order = {0};
    for (int id : g_Player->GetPartyMemberIds())
    {
        if (id != 0)
            order.push_back(id);
    }
    int given = 0;
    for (int npcId : order)
    {
        if (given >= amount)
            break;
        given += AddUnitsToContainer(GetPartyMemberBackpack(npcId), kGoldCoinShape, 0, 0, amount - given);
    }
    return given;
}

static int LuaRemovePartyItems(lua_State *L)
{
    PartyItemsArgs args = ParsePartyItemsArgs(L);
    NPCDebugPrint(std::string("remove_party_items: ") + PartyItemsArgsToString(args));

    lua_pushboolean(L, RemovePartyUnits(args.shape, args.quality, args.frame, args.count) ? 1 : 0);
    return 1;
}

// Like Exult (Black Gate): go through the party, Avatar first, and give each
// member as much as they can carry. Fills `recipients` with the members
// (their objects) who took any and returns how many items were given.
// Whatever does not fit is not given.
static int GivePartyItems(int shape, int frame, int quality, int count, std::vector<int>& recipients)
{
    recipients.clear();
    if (!g_Player || count <= 0 || shape <= 0 || shape >= 1024)
        return 0;

    std::vector<int> tryOrder = {0};
    for (int id : g_Player->GetPartyMemberIds())
    {
        if (id != 0)
            tryOrder.push_back(id);
    }

    const bool stackable = g_objectDataTable[shape].m_shapeType == 3;
    const float unitWeight = g_objectDataTable[shape].m_weight;

    int remaining = count;
    for (int npcId : tryOrder)
    {
        if (remaining <= 0)
            break;
        U7Object* member = ResolvePartyMemberObject(npcId);
        U7Object* backpack = GetPartyMemberBackpack(npcId);
        if (!member || !backpack)
            continue;

        // A stack weighs the same whatever its count, so room for one is room for all.
        int canTake = remaining;
        if (unitWeight > 0.0f)
        {
            const float room = member->GetRemainingCarryCapacity();
            if (room < unitWeight)
                canTake = 0;
            else if (!stackable)
                canTake = std::min(remaining, static_cast<int>(room / unitWeight));
        }
        if (canTake <= 0)
            continue;

        const int given = AddUnitsToContainer(backpack, shape, frame, quality, canTake);
        if (given > 0)
        {
            remaining -= given;
            recipients.push_back(member->m_ID);
            NPCDebugPrint("GivePartyItems: gave " + std::to_string(given) + "x shape " +
                std::to_string(shape) + " to NPC " + std::to_string(npcId));
        }
    }
    return count - remaining;
}

// 0x002C | add_party_items(count, shape, quality, frame [, temporary])
// Also accepts reversed Lua decompiler order (temporary, frame, quality, shape, count).
// Items go into party members' equipped SLOT_BACKPACK containers (GivePartyItems).
// Returns a table of the members (objects) who took some; false if nobody could.
static int LuaAddPartyItems(lua_State *L)
{
    PartyItemsArgs args = ParsePartyItemsArgs(L);
    NPCDebugPrint(std::string("add_party_items: ") + PartyItemsArgsToString(args));

    if (!g_Player || args.count <= 0 || IsUsecodeAny(args.shape) || args.shape <= 0)
    {
        NPCDebugPrint("add_party_items: bad args " + PartyItemsArgsToString(args));
        lua_pushboolean(L, 0);
        return 1;
    }

    const int frameToUse = ClampShapeFrame(args.frame);
    const int qualityToUse = IsUsecodeAny(args.quality) ? 0 : args.quality;
    const int count = args.count;
    const int shape = args.shape;

    std::vector<int> recipients;
    GivePartyItems(shape, frameToUse, qualityToUse, count, recipients);

    if (recipients.empty())
    {
        lua_pushboolean(L, 0);
        return 1;
    }

    lua_newtable(L);
    for (size_t k = 0; k < recipients.size(); ++k)
    {
        lua_pushinteger(L, static_cast<lua_Integer>(k + 1));
        lua_pushinteger(L, recipients[k]);
        lua_settable(L, -3);
    }
    return 1;
}

// 0x0024 | create_new_object(shape) — create in Ethereal Void, set last_created
static int LuaCreateNewObject(lua_State *L)
{
    int shape = (int)luaL_checkinteger(L, 1);
    if (shape <= 0)
    {
        lua_pushnil(L);
        return 1;
    }

    int object_id = (int)GetNextID();
    // Place off-map so AssignObjectChunk no-ops (void / not in world yet).
    U7Object* obj = AddObject(shape, 0, object_id,
                              kEtherealVoidPos.x, kEtherealVoidPos.y, kEtherealVoidPos.z);
    if (!obj)
    {
        lua_pushnil(L);
        return 1;
    }

    // Ensure not registered in a world chunk (belt-and-suspenders).
    UnassignObjectChunk(obj);
    obj->m_isContained = false;
    obj->m_containingObjectId = -1;
    obj->m_Visible = false;

    // Original create_new_object(154) is a Monster_actor. Arm sit/sleep/loiter
    // on this UNIT_TYPE_OBJECT so activities and event 0 can run.
    if (IsMonsterShape(shape))
        obj->InitUsecodeObjectSchedule();

    SetLastCreatedObjectId(object_id);

    if (g_LuaDebug)
    {
        NPCDebugPrint("LUA: create_new_object shape=" + to_string(shape) +
                      " id=" + to_string(object_id));
    }

    lua_pushinteger(L, object_id);
    return 1;
}

// 0x0025 | set_last_created — take item off map and remember it
static int LuaSetLastCreated(lua_State *L)
{
    int object_id = (int)lua_tointeger(L, 1);

    auto it = g_objectList.find(object_id);
    if (it == g_objectList.end() || !it->second)
    {
        lua_pushnil(L);
        return 1;
    }

    U7Object* obj = it->second.get();

    // Detach from container if needed
    if (obj->m_isContained && obj->m_containingObjectId != -1)
    {
        auto cit = g_objectList.find(obj->m_containingObjectId);
        if (cit != g_objectList.end() && cit->second)
            cit->second->RemoveObjectFromInventory(object_id);
        obj->m_isContained = false;
        obj->m_containingObjectId = -1;
    }

    UnassignObjectChunk(obj);
    obj->SetPos(kEtherealVoidPos);
    UnassignObjectChunk(obj); // SetPos may re-register; void coords skip, but be safe
    obj->m_Visible = false;

    SetLastCreatedObjectId(object_id);

    lua_pushinteger(L, object_id);
    return 1;
}

// Helper: read x,y,z from a Lua table (array indices or .x/.y/.z fields)
static bool ReadPosTable(lua_State *L, int index, float& x, float& y, float& z)
{
    if (!lua_istable(L, index))
        return false;

    lua_rawgeti(L, index, 1);
    lua_rawgeti(L, index, 2);
    lua_rawgeti(L, index, 3);
    bool haveArray = lua_isnumber(L, -3) && lua_isnumber(L, -2) && lua_isnumber(L, -1);
    if (haveArray)
    {
        x = (float)lua_tonumber(L, -3);
        y = (float)lua_tonumber(L, -2);
        z = (float)lua_tonumber(L, -1);
        lua_pop(L, 3);
        return true;
    }
    lua_pop(L, 3);

    lua_getfield(L, index, "x");
    lua_getfield(L, index, "y");
    lua_getfield(L, index, "z");
    if (lua_isnumber(L, -3) && lua_isnumber(L, -2) && lua_isnumber(L, -1))
    {
        x = (float)lua_tonumber(L, -3);
        y = (float)lua_tonumber(L, -2);
        z = (float)lua_tonumber(L, -1);
        lua_pop(L, 3);
        return true;
    }
    lua_pop(L, 3);
    return false;
}

// 0x0026 | update_last_created({x,y,z}) — place last-created into the world
static int LuaUpdateLastCreated(lua_State *L)
{
    int object_id = PeekLastCreatedObjectId();
    if (object_id == -1 || g_objectList.find(object_id) == g_objectList.end())
    {
        lua_pushboolean(L, 0);
        return 1;
    }

    float x = 0, y = 0, z = 0;
    if (!ReadPosTable(L, 1, x, y, z))
    {
        // Single-element / destroy case: Exult removes if sz==1; we treat as failure.
        lua_pushboolean(L, 0);
        return 1;
    }

    U7Object* obj = g_objectList[object_id].get();
    obj->m_isContained = false;
    obj->m_containingObjectId = -1;
    obj->m_Visible = true;
    obj->SetPos({x, y, z});

    // Exult pops last_created after placing.
    TakeLastCreatedObjectId();

    if (g_LuaDebug)
    {
        NPCDebugPrint("LUA: update_last_created id=" + to_string(object_id) +
                      " -> (" + to_string(x) + "," + to_string(y) + "," + to_string(z) + ")");
    }

    lua_pushboolean(L, 1);
    return 1;
}

// Resolve recipient: object id, or NPC id / usecode ±356 avatar refs.
static U7Object* ResolveRecipientContainer(int recipient_id)
{
    if (recipient_id == 356 || recipient_id == -356)
        recipient_id = 0;

    // Direct object id
    auto it = g_objectList.find(recipient_id);
    if (it != g_objectList.end() && it->second)
        return it->second.get();

    // Negative usecode NPC number → positive NPC id
    int npc_id = recipient_id;
    if (npc_id < 0 && npc_id > -256)
        npc_id = -npc_id;

    auto nit = g_NPCData.find(npc_id);
    if (nit != g_NPCData.end() && nit->second)
    {
        auto oit = g_objectList.find(nit->second->m_objectID);
        if (oit != g_objectList.end())
            return oit->second.get();
    }
    return nullptr;
}

// Move an existing world/inventory object into a container (prefers party backpack
// when recipient is Avatar/NPC). Used by bucket pickup, etc.
static int LuaMoveObjectToContainer(lua_State *L)
{
    int object_id = (int)luaL_checkinteger(L, 1);
    int recipient_id = (int)luaL_checkinteger(L, 2);

    U7Object* obj = GetObjectFromID(object_id);
    if (!obj)
    {
        lua_pushboolean(L, 0);
        return 1;
    }

    // Avatar / party NPC → equipped backpack (party loot rule).
    int npc_id = recipient_id;
    if (npc_id == 356 || npc_id == -356)
        npc_id = 0;
    else if (npc_id < 0 && npc_id > -256)
        npc_id = -npc_id;

    U7Object* dest = nullptr;
    if (npc_id >= 0 && npc_id <= 255 && g_NPCData.find(npc_id) != g_NPCData.end() && g_NPCData[npc_id])
    {
        int backpackId = g_NPCData[npc_id]->GetEquippedItem(EquipmentSlot::SLOT_BACKPACK);
        if (backpackId >= 0)
            dest = GetObjectFromID(backpackId);
        if (!dest)
        {
            auto oit = g_objectList.find(g_NPCData[npc_id]->m_objectID);
            if (oit != g_objectList.end())
                dest = oit->second.get();
        }
    }
    if (!dest)
        dest = ResolveRecipientContainer(recipient_id);
    if (!dest)
    {
        lua_pushboolean(L, 0);
        return 1;
    }

    if (!dest->m_isContainer)
        dest->m_isContainer = true;

    // Detach from previous container/world.
    if (obj->m_isContained && obj->m_containingObjectId != -1)
    {
        U7Object* prev = GetObjectFromID(obj->m_containingObjectId);
        if (prev)
            prev->RemoveObjectFromInventory(object_id);
    }
    UnassignObjectChunk(obj);
    obj->m_Visible = false;

    bool success = dest->AddObjectToInventory(object_id);
    if (g_LuaDebug)
    {
        NPCDebugPrint("move_object_to_container obj=" + std::to_string(object_id) +
                      " dest=" + std::to_string(dest->m_ID) +
                      " ok=" + (success ? "1" : "0"));
    }
    lua_pushboolean(L, success ? 1 : 0);
    return 1;
}

// 0x0036 | give_last_created(container) — move last-created into a container/NPC
static int LuaGiveLastCreated(lua_State *L)
{
    int recipient_id = (int)lua_tointeger(L, 1);
    int object_id = PeekLastCreatedObjectId();

    if (object_id == -1 || g_objectList.find(object_id) == g_objectList.end())
    {
        lua_pushboolean(L, 0);
        return 1;
    }

    // Usecode NPC refs (356 / -356 = Avatar, -N = NPC N): carried items go in the
    // equipped backpack, same as move_object_to_container. Positive ids are objects.
    U7Object* recipient = nullptr;
    if (recipient_id == 356 || recipient_id == -356)
        recipient = GetPartyMemberBackpack(0);
    else if (recipient_id < 0 && recipient_id > -256)
        recipient = GetPartyMemberBackpack(-recipient_id);
    if (!recipient)
        recipient = ResolveRecipientContainer(recipient_id);
    if (!recipient)
    {
        lua_pushboolean(L, 0);
        return 1;
    }

    // Ensure container semantics (NPCs are containers for inventory).
    if (!recipient->m_isContainer && recipient->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC)
        recipient->m_isContainer = true;

    bool success = recipient->AddObjectToInventory(object_id);
    if (success)
    {
        UnassignObjectChunk(g_objectList[object_id].get());
        TakeLastCreatedObjectId();
    }

    if (g_LuaDebug)
    {
        NPCDebugPrint("LUA: give_last_created obj=" + to_string(object_id) +
                      " to=" + to_string(recipient_id) +
                      " ok=" + string(success ? "1" : "0"));
    }

    lua_pushboolean(L, success ? 1 : 0);
    return 1;
}

// 0x006F | remove_item
// Soft-delete via DestroyObjectByID so chunk maps / visible lists never hold
// dangling pointers. Hard erase here used to crash (e.g. waiter plate cleanup).
static int LuaRemoveItem(lua_State *L)
{
    int object_id = (int)lua_tointeger(L, 1);
    if (object_id < 0)
        return 0;
    DestroyObjectByID(object_id);
    return 0;
}

// 0x006E | get_container
static int LuaGetContainerOf(lua_State *L)
{
    int object_id = (int)lua_tointeger(L, 1);

    if (g_objectList.find(object_id) == g_objectList.end())
    {
        lua_pushnil(L);
        return 1;
    }

    U7Object* obj = g_objectList[object_id].get();

    // Return the containing object ID if this object is contained
    if (obj->m_isContained && obj->m_containingObjectId != -1)
    {
        lua_pushinteger(L, obj->m_containingObjectId);
    }
    else
    {
        lua_pushnil(L);
    }

    return 1;
}

// Exult UI_begin_casting_mode(npc [, shape=859]) — arm glow for next cast script.
static int LuaBeginCastingMode(lua_State *L)
{
    const int n = lua_gettop(L);
    if (n < 1)
        return 0;

    int objId = (int)lua_tointeger(L, 1);
    const int shape = (n >= 2) ? (int)lua_tointeger(L, 2) : 859;

    U7Object* obj = GetObjectFromID(objId);
    if (!obj && g_NPCData.find(objId) != g_NPCData.end() && g_NPCData[objId])
        obj = GetObjectFromID(g_NPCData[objId]->m_objectID);
    if (!obj)
        return 0;

    obj->BeginCasting(shape);
    return 0;
}

// spawn_floating_combat_text(objectref, text [, r, g, b])
// World-anchored rising text (same system as combat damage numbers). Works in
// and out of combat. Default color is white when r,g,b omitted.
static int LuaSpawnFloatingCombatText(lua_State *L)
{
	const int n = lua_gettop(L);
	if (n < 2)
		return 0;

	const int objId = (int)luaL_checkinteger(L, 1);
	const char* text = luaL_checkstring(L, 2);
	if (!text || !text[0])
		return 0;

	unsigned char r = 255, g = 255, b = 255;
	if (n >= 5)
	{
		r = static_cast<unsigned char>(std::clamp((int)luaL_checkinteger(L, 3), 0, 255));
		g = static_cast<unsigned char>(std::clamp((int)luaL_checkinteger(L, 4), 0, 255));
		b = static_cast<unsigned char>(std::clamp((int)luaL_checkinteger(L, 5), 0, 255));
	}

	U7Object* obj = GetObjectFromID(objId);
	if (!obj && g_NPCData.find(objId) != g_NPCData.end() && g_NPCData[objId])
		obj = GetObjectFromID(g_NPCData[objId]->m_objectID);
	if (!obj)
		return 0;

	Vector3 pos = obj->m_centerPoint;
	pos.y += 1.35f; // same head anchor as damage numbers / HP bars
	SpawnFloatingCombatText(pos, text, Color{ r, g, b, 255 });
	return 0;
}

// Spell gate used by Lua spell scripts. Mana/reagents are already checked by the
// spellbook for book casts. On success, start casting-mode so the next usecode
// array shows SHAPES.VGA 859 (blue arms).
static int LuaCheckSpellRequirements(lua_State *L)
{
    int casterId = -1;
    if (lua_gettop(L) >= 1 && lua_isnumber(L, 1))
        casterId = (int)lua_tointeger(L, 1);
    else if (g_currentSpellCasterObjectId >= 0)
        casterId = g_currentSpellCasterObjectId;

    if (casterId >= 0)
    {
        U7Object* caster = GetObjectFromID(casterId);
        if (!caster && g_NPCData.find(casterId) != g_NPCData.end() && g_NPCData[casterId])
            caster = GetObjectFromID(g_NPCData[casterId]->m_objectID);
        if (caster)
            caster->BeginCasting(859);
    }

    lua_pushboolean(L, 1);
    return 1;
}

// 0x0041 | set_to_attack(from, to, weaponshape)  — Exult order
// Decompiler often emits set_to_attack(weaponshape, to, from).
// Object ids and shape ids share the same integer space, so never treat
// "GetObjectFromID(shape) != null" as proof that arg1 is an attacker.
// Stores target + weapon for UC_ATTACK (0x7A) so cast scripts can fire mid-anim.
static int LuaSetToAttack(lua_State *L)
{
    const int n = lua_gettop(L);
    if (n < 3)
    {
        lua_pushinteger(L, 0);
        return 1;
    }

    const int a = (int)lua_tointeger(L, 1);
    const int b = (int)lua_tointeger(L, 2);
    const int c = (int)lua_tointeger(L, 3);

    auto asActor = [](int id) -> U7Object* {
        U7Object* o = GetObjectFromID(id);
        if (!o)
            return nullptr;
        if (o->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC ||
            o->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_MONSTER)
            return o;
        return nullptr;
    };

    U7Object* attacker = nullptr;
    int targetId = b;
    int weaponShape = 0;

    if (U7Object* atk = asActor(a))
    {
        // Exult: (attacker, target, weaponShape)
        attacker = atk;
        weaponShape = c;
    }
    else if (U7Object* atk = asActor(c); atk && a > 0 && a < 1024)
    {
        // Decompiler: (weaponShape, target, attacker)
        attacker = atk;
        weaponShape = a;
    }
    else
    {
        attacker = GetObjectFromID(a);
        weaponShape = c;
    }

    if (!attacker || weaponShape <= 0 || weaponShape >= 1024)
    {
        lua_pushinteger(L, 0);
        return 1;
    }

    int resolvedTarget = targetId;
    if (U7Object* t = GetObjectFromID(targetId))
        resolvedTarget = static_cast<int>(t->m_ID);

    attacker->SetUsecodeAttackTarget(resolvedTarget, weaponShape);
    if (attacker->m_NPCData)
        attacker->m_NPCData->oppressor = resolvedTarget;

    lua_pushinteger(L, 1);
    return 1;
}

// Actor from an object id, an NPC id, or an Exult avatar ref.
static U7Object* ResolveAttackModeActor(int id)
{
    if (id == 356 || id == -356)
        id = 0;
    if (id < 0 && id > -256)
        id = -id;
    if (id >= 0 && id <= 255 && g_NPCData.find(id) != g_NPCData.end() && g_NPCData[id])
    {
        U7Object* npc = GetObjectFromID(g_NPCData[id]->m_objectID);
        if (npc)
            return npc;
    }
    return GetObjectFromID(id);
}

// 0x004B | set_attack_mode
// Exult (actor, mode) or decompiler (mode, actor). Mode 7 is flee.
static int LuaSetAttackMode(lua_State *L)
{
    const int a = (int)luaL_checkinteger(L, 1);
    const int b = (int)luaL_checkinteger(L, 2);

    U7Object* actor = nullptr;
    int mode = 0;
    U7Object* fromA = ResolveAttackModeActor(a);
    U7Object* fromB = ResolveAttackModeActor(b);
    if (fromA && b >= 0 && b <= 15)
    {
        actor = fromA;
        mode = b;
    }
    else if (fromB && a >= 0 && a <= 15)
    {
        actor = fromB;
        mode = a;
    }
    else if (fromA)
    {
        actor = fromA;
        mode = b;
    }

    if (actor)
        actor->SetAttackMode(mode);
    return 0;
}

// 0x004C | set_oppressor
static int LuaSetOppressor(lua_State *L)
{
    int npc_id = (int)lua_tointeger(L, 1);
    int oppressor_id = (int)lua_tointeger(L, 2);

    // Set who is attacking this NPC
    if (g_NPCData.find(npc_id) != g_NPCData.end())
    {
        g_NPCData[npc_id]->oppressor = oppressor_id;
    }

    return 0;
}

// 0x0054 | attack_object
static int LuaAttackObject(lua_State *L)
{
    int attacker_id = (int)lua_tointeger(L, 1);
    int target_id = (int)lua_tointeger(L, 2);
    // int weapon_id = (int)lua_tointeger(L, 3);

    // Simplified combat - set oppressor relationship
    if (g_NPCData.find(attacker_id) != g_NPCData.end())
    {
        g_NPCData[attacker_id]->oppressor = target_id;
    }
    if (g_NPCData.find(target_id) != g_NPCData.end())
    {
        g_NPCData[target_id]->oppressor = attacker_id;
    }

    // Return hit points dealt (simplified)
    lua_pushinteger(L, 5);
    return 1;
}

// 0x0076 | fire_projectile(shape, from_id, to_id, speed [, damage [, damage_type]])
// Spawns a homing missile (e.g. shape 856 fire bolt for Vas Flam). Damage is
// applied on impact; damage_type 1 = fire. Defaults: damage=10, damage_type=1.
static int LuaFireProjectile(lua_State *L)
{
    const int n = lua_gettop(L);
    if (n < 3)
    {
        lua_pushboolean(L, 0);
        return 1;
    }

    const int shape = (int)luaL_checkinteger(L, 1);
    const int fromId = (int)luaL_checkinteger(L, 2);
    const int toId = (int)luaL_checkinteger(L, 3);
    const float speed = (n >= 4) ? (float)luaL_optnumber(L, 4, 18.0) : 18.0f;
    const int damage = (n >= 5) ? (int)luaL_optinteger(L, 5, 10) : 10;
    const int damageType = (n >= 6) ? (int)luaL_optinteger(L, 6, 1) : 1;

    const bool ok = SpawnFlyingProjectile(shape, fromId, toId, speed, damage, damageType);
    lua_pushboolean(L, ok ? 1 : 0);
    return 1;
}

// 0x007A | call_guards
static int LuaCallGuards(lua_State *L)
{
    // int caller_id = (int)lua_tointeger(L, 1);

    // Guard summoning not implemented
    // Would spawn/teleport guards to location
    return 0;
}

// 0x008E | in_combat
static int LuaInCombat(lua_State *L)
{
    // The original asks whether the battle music is playing. The save's
    // "oppressor" field says nothing about now: it stays set after a fight.
    lua_pushboolean(L, IsCombatImminent());
    return 1;
}

// 0x0061 | apply_damage(base, hit_points, damage_type, target_id [, attacker_id])
static int LuaApplyDamage(lua_State *L)
{
    int base_damage = (int)lua_tointeger(L, 1);
    int hit_points = (int)lua_tointeger(L, 2);
    int damage_type = (int)lua_tointeger(L, 3);
    int target_id = (int)lua_tointeger(L, 4);
    int attacker_id = (lua_gettop(L) >= 5) ? (int)lua_tointeger(L, 5) : -1;
    (void)base_damage;
    (void)damage_type;

    if (g_objectList.find(target_id) == g_objectList.end())
    {
        lua_pushboolean(L, 0);
        return 1;
    }

    U7Object* target = g_objectList[target_id].get();
    if (target->IsDeathStatus() || target->GetIsDead())
    {
        lua_pushboolean(L, 1);
        return 1;
    }

    U7Object* attacker = nullptr;
    if (attacker_id >= 0)
    {
        auto it = g_objectList.find(attacker_id);
        if (it != g_objectList.end() && it->second)
            attacker = it->second.get();
    }

    const bool died = ApplyCombatDamage(target, static_cast<float>(hit_points), attacker);
    lua_pushboolean(L, died ? 1 : 0);
    return 1;
}

// 0x0071 | reduce_health
static int LuaReduceHealth(lua_State *L)
{
    int object_id = (int)lua_tointeger(L, 1);
    int hit_points = (int)lua_tointeger(L, 2);
    // int damage_type = (int)lua_tointeger(L, 3);

    // Direct HP reduction
    if (g_objectList.find(object_id) != g_objectList.end())
    {
        U7Object* target = g_objectList[object_id].get();
        if (!target->IsDeathStatus() && !target->GetIsDead())
            ApplyCombatDamage(target, static_cast<float>(hit_points), nullptr);
    }

    return 0;
}

// 0x0088 | get_item_flag
static int LuaGetItemFlag(lua_State *L)
{
    // NPC numbers and 356 name NPCs and the Avatar (ResolveScriptObjectRef).
    int object_id = ResolveScriptObjectRef((int)lua_tointeger(L, 1));
    int flag_id = (int)lua_tointeger(L, 2);

    // A boolean, as usecode means it: the scripts test it with if/not, and a
    // number would always be true in Lua (0 included).
    if (g_objectList.find(object_id) == g_objectList.end())
    {
        lua_pushboolean(L, 0);
        return 1;
    }

    U7Object* obj = g_objectList[object_id].get();

    // Check if the bit is set (1 << flag_id creates a mask for that bit)
    const bool flag_set = (obj->m_flags & (1 << flag_id)) != 0;

    lua_pushboolean(L, flag_set ? 1 : 0);
    return 1;
}

// 0x0089 | set_item_flag
static int LuaSetItemFlag(lua_State *L)
{
    // NPC numbers and 356 name NPCs and the Avatar (ResolveScriptObjectRef).
    int object_id = ResolveScriptObjectRef((int)lua_tointeger(L, 1));
    int flag_id = (int)lua_tointeger(L, 2);

    if (g_objectList.find(object_id) == g_objectList.end())
    {
        return 0;
    }

    U7Object* obj = g_objectList[object_id].get();

    // Exult set_flag(asleep) → ForceSleep (pose + Npc_sleep_timer).
    if (flag_id == 1)
    {
        const bool was = (obj->m_flags & kObjFlagAsleep) != 0;
        obj->ForceSleep();
        if (!was && (obj->m_flags & kObjFlagAsleep) != 0 && obj->m_hp > 0.0f)
            obj->AnnounceStatusFlag(kObjFlagAsleep, true);
        return 0;
    }

    // Exult set_flag(invisible): actors get the spell timer unless a ring is worn.
    // A chest or other item keeps the flag until something clears it.
    if (flag_id == 0)
    {
        obj->m_flags |= kObjFlagInvisible;
        const bool actor = obj->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC
            || obj->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_MONSTER;
        if (actor && !obj->WearsInvisibilityRing())
            obj->StartInvisibilityTimer();
        else
            obj->StopInvisibilityTimer();
        obj->StopAttacksOnInvisible();
        return 0;
    }

    // Set the bit to 1 using bitwise OR
    const unsigned int bit = 1u << flag_id;
    const bool was = (obj->m_flags & bit) != 0;
    obj->m_flags |= bit;
    // Exult set_flag(poisoned) starts Npc_poison_timer (DoT + wear-off).
    if (flag_id == 8)
        obj->StartPoisonTimer();
    if (!was)
        obj->AnnounceStatusFlag(bit, true);

    return 0;
}

// 0x008A | clear_item_flag
static int LuaClearItemFlag(lua_State *L)
{
    // NPC numbers and 356 name NPCs and the Avatar (ResolveScriptObjectRef).
    int object_id = ResolveScriptObjectRef((int)lua_tointeger(L, 1));
    int flag_id = (int)lua_tointeger(L, 2);

    if (g_objectList.find(object_id) == g_objectList.end())
    {
        return 0;
    }

    U7Object* obj = g_objectList[object_id].get();

    // Exult clear_flag(asleep) stands the NPC up when on the sleep frame.
    if (flag_id == 1)
    {
        const bool was = (obj->m_flags & kObjFlagAsleep) != 0 && obj->m_hp > 0.0f;
        obj->ClearSleep();
        obj->StopSleepTimer();
        if (was && (obj->m_flags & kObjFlagAsleep) == 0)
            obj->AnnounceStatusFlag(kObjFlagAsleep, false);
        return 0;
    }

    // Exult clear_flag(invisible) drops the spell timer immediately.
    if (flag_id == 0)
    {
        obj->m_flags &= ~kObjFlagInvisible;
        obj->StopInvisibilityTimer();
        return 0;
    }

    // Clear the bit to 0 using bitwise AND with inverted mask
    const unsigned int bit = 1u << flag_id;
    const bool was = (obj->m_flags & bit) != 0;
    obj->m_flags &= ~bit;
    if (flag_id == 8)
        obj->StopPoisonTimer();
    if (was)
        obj->AnnounceStatusFlag(bit, false);

    return 0;
}

// 0x0042 | get_lift
static int LuaGetLift(lua_State *L)
{
    int object_id = (int)lua_tointeger(L, 1);

    if (g_objectList.find(object_id) == g_objectList.end())
    {
        lua_pushinteger(L, 0);
        return 1;
    }

    U7Object* obj = g_objectList[object_id].get();
    // Lift is the Y coordinate (vertical position/elevation)
    int lift = (int)obj->m_Pos.y;

    lua_pushinteger(L, lift);
    return 1;
}

// 0x0043 | set_lift
static int LuaSetLift(lua_State *L)
{
    int object_id = (int)lua_tointeger(L, 1);
    int lift = (int)lua_tointeger(L, 2);

    if (g_objectList.find(object_id) == g_objectList.end())
    {
        return 0;
    }

    U7Object* obj = g_objectList[object_id].get();
    Vector3 pos = obj->GetPos();
    pos.y = (float)lift;
    obj->SetPos(pos);

    return 0;
}

// ============================================================================
// EXULT INTRINSICS - MEDIUM PRIORITY
// ============================================================================

// 0x0031 | is_npc
static int LuaIsNPC(lua_State *L)
{
    int object_id = (int)lua_tointeger(L, 1);

    if (g_objectList.find(object_id) == g_objectList.end())
    {
        lua_pushboolean(L, 0);
        return 1;
    }

    U7Object* obj = g_objectList[object_id].get();
    bool is_npc = obj->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC;

    lua_pushboolean(L, is_npc);
    return 1;
}

// NPCs and monsters. is_npc stays NPC-only so other scripts are unchanged.
static int LuaIsCreature(lua_State *L)
{
    int object_id = (int)lua_tointeger(L, 1);

    if (g_objectList.find(object_id) == g_objectList.end())
    {
        lua_pushboolean(L, 0);
        return 1;
    }

    U7Object* obj = g_objectList[object_id].get();
    const bool creature = obj->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC
        || obj->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_MONSTER;
    lua_pushboolean(L, creature);
    return 1;
}

// Combat side. 0 = neutral/party, 1 = hostile, 2 = allied summon.
static int LuaGetTeam(lua_State *L)
{
    int object_id = (int)lua_tointeger(L, 1);

    if (g_objectList.find(object_id) == g_objectList.end())
    {
        lua_pushinteger(L, -1);
        return 1;
    }

    lua_pushinteger(L, g_objectList[object_id]->m_Team);
    return 1;
}

// 0x0037 | is_dead
static int LuaIsDead(lua_State *L)
{
    int object_id = (int)lua_tointeger(L, 1);

    // Check if object exists and is an NPC
    if (g_objectList.find(object_id) == g_objectList.end())
    {
        lua_pushboolean(L, 0);
        return 1;
    }

    U7Object* obj = g_objectList[object_id].get();
    // destroy_object / remove_item mark any object dead without the NPC death flag.
    if (obj->GetIsDead())
    {
        lua_pushboolean(L, 1);
        return 1;
    }
    if (obj->m_UnitType != U7Object::UnitTypes::UNIT_TYPE_NPC || !obj->m_NPCData)
    {
        lua_pushboolean(L, 0);
        return 1;
    }

    // Dead = Obj_flags::dead / npc.dat bit 15 — not status 0x0008 (that is Good alignment).
    lua_pushboolean(L, obj->IsDeathStatus() ? 1 : 0);
    return 1;
}

// 0x003A | get_npc_number
static int LuaGetNPCNumber(lua_State *L)
{
    int object_id = (int)lua_tointeger(L, 1);

    if (g_objectList.find(object_id) == g_objectList.end())
    {
        lua_pushinteger(L, -1);
        return 1;
    }

    U7Object* obj = g_objectList[object_id].get();
    if (obj->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC)
    {
        lua_pushinteger(L, obj->m_NPCID);
    }
    else
    {
        lua_pushinteger(L, -1); // Not an NPC
    }
    return 1;
}

// 0x003C | get_alignment
static int LuaGetAlignment(lua_State *L)
{
    int npc_id = (int)lua_tointeger(L, 1);

    if (g_NPCData.find(npc_id) == g_NPCData.end())
    {
        lua_pushinteger(L, 0);
        return 1;
    }

    NPCData* npc = g_NPCData[npc_id].get();
    // In Exult, alignment is stored in bits 2-3 of status
    // 0=good/friendly, 1=neutral, 2=chaotic/hostile, 3=evil
    int alignment = (npc->status >> 2) & 0x03;

    lua_pushinteger(L, alignment);
    return 1;
}

// 0x003D | set_alignment
static int LuaSetAlignment(lua_State *L)
{
    int npc_id = (int)lua_tointeger(L, 1);
    int alignment = (int)lua_tointeger(L, 2);

    if (g_NPCData.find(npc_id) == g_NPCData.end())
    {
        return 0;
    }

    NPCData* npc = g_NPCData[npc_id].get();
    // Clear bits 2-3 and set new alignment
    npc->status = (npc->status & ~0x000C) | ((alignment & 0x03) << 2);

    return 0;
}

// 0x0049 | kill_npc
static int LuaKillNPC(lua_State *L)
{
    int npc_id = (int)lua_tointeger(L, 1);

    if (g_NPCData.find(npc_id) != g_NPCData.end() && g_NPCData[npc_id])
    {
        U7Object* obj = GetObjectFromID(g_NPCData[npc_id]->m_objectID);
        if (obj)
            obj->ApplyDeath();
        else
            g_NPCData[npc_id]->status |= kNpcDatStatusDead;
    }

    return 0;
}

// 0x003F | remove_npc(npc): takes a person off the map for good. Nothing is left
// behind and nothing is announced, unlike kill_npc. They count as dead here, so
// that no schedule brings them back.
static int LuaRemoveNPC(lua_State *L)
{
    int npc_id = (int)lua_tointeger(L, 1);
    if (npc_id < 0)
        npc_id = -npc_id;
    // Never the Avatar.
    if (npc_id == 0 || npc_id == 356)
        return 0;

    auto it = g_NPCData.find(npc_id);
    if (it == g_NPCData.end() || !it->second)
        return 0;

    U7Object* obj = GetObjectFromID(it->second->m_objectID);
    if (!obj)
    {
        it->second->status |= kNpcDatStatusDead;
        return 0;
    }

    // Off the map first, so that no blood is left where they stood.
    UnassignObjectChunk(obj);
    obj->SetPos(kEtherealVoidPos);
    obj->ApplyDeath(true);
    obj->m_flags &= ~kObjFlagInParty;   // gone, not a fallen companion
    obj->m_Visible = false;
    return 0;
}

// 0x0051 | resurrect
// resurrect(body) — the body is what find_nearest(…, 400 or 414, …) returned,
// or an NPC number (356/-356 Avatar, N or -N). Returns true if they live again.
// Only people come back; a monster's remains stay where they are.
static int LuaResurrect(lua_State *L)
{
    const int arg = (int)lua_tointeger(L, 1);

    U7Object* obj = GetObjectFromID(arg);
    if (!obj || obj->m_UnitType != U7Object::UnitTypes::UNIT_TYPE_NPC || !obj->IsDeathStatus())
    {
        obj = nullptr;
        int npc_id = arg < 0 ? -arg : arg;
        if (npc_id == 356)
            npc_id = 0;
        if (g_NPCData.find(npc_id) != g_NPCData.end() && g_NPCData[npc_id])
        {
            obj = GetObjectFromID(g_NPCData[npc_id]->m_objectID);
            if (!obj)
            {
                const bool wasDead = (g_NPCData[npc_id]->status & kNpcDatStatusDead) != 0;
                g_NPCData[npc_id]->status &= ~kNpcDatStatusDead;
                lua_pushboolean(L, wasDead ? 1 : 0);
                return 1;
            }
        }
    }

    bool revived = false;
    if (obj && obj->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC && obj->IsDeathStatus())
    {
        obj->ResurrectFromDeath();
        revived = !obj->IsDeathStatus();
    }
    lua_pushboolean(L, revived ? 1 : 0);
    return 1;
}

// 0x0047 | summon([unknown_bool,] shape) — spawn a monster of the given SHAPES shape
// near the Avatar (Swarm uses insects shape 517). Exult decompiles as summon(false, shape).
static int LuaSummon(lua_State *L)
{
	const int n = lua_gettop(L);
	int shape = 0;
	if (n >= 2 && lua_isboolean(L, 1))
		shape = (int)lua_tointeger(L, 2);
	else if (n >= 1)
		shape = (int)lua_tointeger(L, 1);

	if (shape <= 0 || shape >= 1024 || !g_mainState)
	{
		lua_pushnil(L);
		return 1;
	}

	int monsterType = -1;
	for (int i = 0; i < (int)g_monsterData.size(); ++i)
	{
		if (g_monsterData[i].m_shape == shape)
		{
			monsterType = i;
			break;
		}
	}
	if (monsterType < 0)
	{
		lua_pushnil(L);
		return 1;
	}

	U7Object* anchor = g_Player ? g_Player->GetAvatarObject() : nullptr;
	if (!anchor && g_currentSpellCasterObjectId >= 0)
		anchor = GetObjectFromID(g_currentSpellCasterObjectId);
	if (!anchor)
	{
		lua_pushnil(L);
		return 1;
	}

	// Scatter around the caster/Avatar (Swarm is not a targeted spell).
	const int ox = (g_NonVitalRNG ? (int)g_NonVitalRNG->RandomRange(0, 10) - 5 : 0);
	const int oz = (g_NonVitalRNG ? (int)g_NonVitalRNG->RandomRange(0, 10) - 5 : 0);
	const int tx = (int)anchor->m_Pos.x + ox;
	const int tz = (int)anchor->m_Pos.z + oz;
	const int ty = (int)anchor->m_Pos.y;

	const int id = g_mainState->SpawnMonster(monsterType, tx, ty, tz);
	if (id < 0)
	{
		lua_pushnil(L);
		return 1;
	}

	// Party-aligned. Damage stays whatever SpawnMonster copied: the monster
	// nibble, or WEAPONS.DAT when the shape itself is a weapon (insects 0).
	// SpawnMonster enrolled them while they were still hostile. Re-enroll after
	// the team change so a failed hostile path check cannot leave them out.
	if (U7Object* spawned = GetObjectFromID(id))
	{
		spawned->m_Team = 2;
		spawned->m_cooldownTimer = g_NonVitalRNG
			? g_NonVitalRNG->RandomRangeFloat(0.0f, 0.5f)
			: 0.25f;
		if (g_isCombatMode)
			g_mainState->EnsureCombatParticipant(id, false);
	}

	lua_pushinteger(L, id);
	return 1;
}

// 0x0046 | sit_down(npc, chair)  — Exult: npc sits on chair object.
// Args may be NPC id (0–255 / ±356) or object id; chair is always an object id.
static int LuaSitDown(lua_State *L)
{
    int a1 = (int)luaL_checkinteger(L, 1);
    int a2 = (int)luaL_checkinteger(L, 2);

    auto resolveNpc = [](int id) -> U7Object* {
        if (id == 356 || id == -356)
            id = 0;
        if (id < 0 && id > -256)
            id = -id;
        if (g_NPCData.find(id) != g_NPCData.end() && g_NPCData[id])
        {
            auto it = g_objectList.find(g_NPCData[id]->m_objectID);
            if (it != g_objectList.end())
                return it->second.get();
        }
        return ResolveScheduleActor(id);
    };

    U7Object* npc = resolveNpc(a1);
    U7Object* chair = nullptr;
    auto chairIt = g_objectList.find(a2);
    if (chairIt != g_objectList.end())
        chair = chairIt->second.get();

    // Decompiler sometimes swaps args: sit_down(chair, npc).
    if ((!npc || !chair) || (chair && chair->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC))
    {
        U7Object* maybeNpc = resolveNpc(a2);
        U7Object* maybeChair = nullptr;
        auto it = g_objectList.find(a1);
        if (it != g_objectList.end())
            maybeChair = it->second.get();
        if (maybeNpc && maybeChair)
        {
            npc = maybeNpc;
            chair = maybeChair;
        }
    }

    if (!npc || !chair)
        return 0;

    npc->SitOnObject(chair);
    return 0;
}

// lie_down(npc_id, bed_id): into the bed, along it, head on the pillow
// (Exult Sleep_schedule). The NPC steps back to where it stood on waking.
static int LuaLieDown(lua_State *L)
{
    int npc_id = (int)luaL_checkinteger(L, 1);
    int bed_id = (int)luaL_checkinteger(L, 2);
    if (npc_id == 356 || npc_id == -356)
        npc_id = 0;
    if (npc_id < 0 && npc_id > -256)
        npc_id = -npc_id;

    U7Object* npc = ResolveScheduleActor(npc_id);
    auto bedIt = g_objectList.find(bed_id);
    if (!npc || bedIt == g_objectList.end() || !bedIt->second)
    {
        lua_pushboolean(L, 0);
        return 1;
    }
    if (!U7Object::IsBedShape(bedIt->second->m_ObjectType))
    {
        lua_pushboolean(L, 0);
        return 1;
    }
    npc->LieOnObject(bedIt->second.get());
    lua_pushboolean(L, npc->IsSleepingPose()); // no if somebody else is in it
    return 1;
}

// 0x001D | set_schedule_type(npc_id, activity)
// Immediately switches the NPC's activity (e.g. Camille → Talk during Paws venom quest).
static int LuaSetScheduleType(lua_State *L)
{
    int npc_id = (int)lua_tointeger(L, 1);
    int schedule_type = (int)lua_tointeger(L, 2);

    // Allow ±NPC usecode refs
    if (npc_id == 356 || npc_id == -356)
        npc_id = 0;
    if (npc_id < 0 && npc_id > -256)
        npc_id = -npc_id;

    if (g_NPCData.find(npc_id) != g_NPCData.end() && g_NPCData[npc_id])
    {
        g_NPCData[npc_id]->m_currentActivity = schedule_type;
        // Force activity restart on next NPCUpdate (clears old coroutine via lastActivity mismatch).
        g_NPCData[npc_id]->m_lastActivity = -1;

        U7Object* npc = g_objectList[g_NPCData[npc_id]->m_objectID].get();
        if (npc)
        {
            // Drop any in-flight schedule/path so the new activity (e.g. Talk approach) can start now.
            npc->m_pathWaypoints.clear();
            npc->m_currentWaypointIndex = 0;
            npc->m_pathfindingPending = false;
            npc->m_isSchedulePath = false;
            npc->m_isMoving = false;
            npc->m_followingSchedule = true;
            // Exult: a usecode-set activity lasts until the next schedule change.
            // Count the current slot as applied, or the slot's own activity would
            // replace this one on the next update (right after start_npc_schedule,
            // or while the NPC was still walking to the slot's spot).
            npc->m_lastSchedule = (int)g_scheduleTime;
            npc->m_pendingScheduleTime = -1;
            npc->ClearPendingUsecode();
            npc->HaltUsecodeScript(false);
        }

        if (g_LuaDebug)
            NPCDebugPrint("set_schedule_type: NPC " + std::to_string(npc_id) +
                " → activity " + std::to_string(schedule_type));

        return 0;
    }

    // Monster-shape UNIT_TYPE_OBJECT (Erethian, golems). Items (sword/gem/mirror)
    // stay unflagged. Do not invert args; do not Halt a running pose list (0407).
    if (schedule_type < 0 || schedule_type > 31)
        return 0;

    U7Object* obj = GetObjectFromID(npc_id);
    if (!obj || obj->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC)
        return 0;
    if (!IsMonsterShape(obj->m_ObjectType))
        return 0;

    // The combat activity script stands still, so a monster put on it wanders
    // until it finds a foe, the same as one hatched on the combat schedule.
    if (schedule_type == 0 && obj->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_MONSTER)
        schedule_type = 12;

    obj->InitUsecodeObjectSchedule();
    obj->m_currentActivity = static_cast<unsigned int>(schedule_type);

    if (g_LuaDebug)
        NPCDebugPrint("set_schedule_type: object " + std::to_string(npc_id) +
            " → activity " + std::to_string(schedule_type));

    return 0;
}

// npc_interact(npc_id [, event=1]) — same as double-clicking the NPC (starts conversation).
// Run an NPC's own usecode with the proximity event (0), where NPCs keep their
// barks. MainState::UpdateNpcProximityBarks calls this for NPCs near the
// Avatar. Dialogue calls are ignored for the duration (see g_inProximityUsecode).
bool RunNpcProximityUsecode(int npc_id)
{
    if (npc_id < 0 && npc_id > -256)
        npc_id = -npc_id;
    if (npc_id <= 0 || g_inProximityUsecode)
        return false;
    if (g_ConversationState && g_StateMachine &&
        g_StateMachine->GetCurrentState() == STATE_CONVERSATIONSTATE)
        return false;

    auto it = g_NPCData.find(npc_id);
    if (it == g_NPCData.end() || !it->second)
        return false;
    auto objIt = g_objectList.find(it->second->m_objectID);
    if (objIt == g_objectList.end() || !objIt->second)
        return false;
    U7Object* npc = objIt->second.get();
    if (npc->IsDeathStatus() || !npc->m_hasConversationTree)
        return false;

    const std::string scriptName = FindNPCScriptByID(npc_id);
    if (scriptName.empty())
        return false;

    g_inProximityUsecode = true;
    g_ScriptingSystem->CallScript(scriptName, { 0, npc_id });
    g_inProximityUsecode = false;
    return true;
}

static int LuaNpcProximityUsecode(lua_State *L)
{
    RunNpcProximityUsecode((int)luaL_checkinteger(L, 1));
    return 0;
}

static int LuaNpcInteract(lua_State *L)
{
    int npc_id = (int)luaL_checkinteger(L, 1);
    int event = (int)luaL_optinteger(L, 2, 1);

    if (npc_id == 356 || npc_id == -356)
        npc_id = 0;
    if (npc_id < 0 && npc_id > -256)
        npc_id = -npc_id;

    // Never start a conversation as/on the Avatar from schedule Talk.
    if (npc_id == 0)
    {
        NPCDebugPrint("npc_interact: ignoring Avatar (npc 0)");
        return 0;
    }

    if (g_NPCData.find(npc_id) == g_NPCData.end() || !g_NPCData[npc_id])
        return 0;

    U7Object* npc = g_objectList[g_NPCData[npc_id]->m_objectID].get();
    if (!npc)
        return 0;

    // Don't stack conversations
    if (g_ConversationState && g_StateMachine &&
        g_StateMachine->GetCurrentState() == STATE_CONVERSATIONSTATE)
        return 0;

    NPCDebugPrint("npc_interact: NPC " + std::to_string(npc_id) +
        " event " + std::to_string(event));
    npc->Interact(event);
    return 0;
}

// face_npc(npc_id, target_npc_id) — turn npc to face target (sets m_Direction).
static int LuaFaceNpc(lua_State *L)
{
    int npc_id = (int)luaL_checkinteger(L, 1);
    int target_id = (int)luaL_checkinteger(L, 2);

    auto resolve = [](int id) -> U7Object* {
        if (id == 356 || id == -356) id = 0;
        if (id < 0 && id > -256) id = -id;
        if (g_NPCData.find(id) != g_NPCData.end() && g_NPCData[id])
            return g_objectList[g_NPCData[id]->m_objectID].get();
        return GetObjectFromID(id);
    };

    U7Object* npc = resolve(npc_id);
    U7Object* target = resolve(target_id);
    if (!npc || !target)
        return 0;

    float dx = target->m_Pos.x - npc->m_Pos.x;
    float dz = target->m_Pos.z - npc->m_Pos.z;
    Vector3 dir{ dx, 0.0f, dz };
    if (Vector3Length(dir) > 1e-4f)
    {
        npc->m_Direction = Vector3Normalize(dir);
        float degrees = atan2f(dz, dx) * 180.0f / 3.14159265f - 90.0f;
        if (degrees < 0) degrees += 360.0f;
        npc->m_Angle = degrees;
    }
    return 0;
}

// set_npc_facing(npc_id, dir): turn an NPC to one of the original's eight
// directions (0 north, 1 north-east, 2 east ... 6 west, 7 north-west).
// Facing is kept apart from the frame here, so scripts that spin or turn a
// character (dance) cannot do it with npc_frame alone.
static int LuaSetNpcFacing(lua_State *L)
{
    int npc_id = (int)luaL_checkinteger(L, 1);
    const int dir = (int)(((luaL_checkinteger(L, 2) % 8) + 8) % 8);

    if (npc_id == 356 || npc_id == -356)
        npc_id = 0;
    if (npc_id < 0 && npc_id > -256)
        npc_id = -npc_id;

    U7Object* npc = nullptr;
    if (g_NPCData.find(npc_id) != g_NPCData.end() && g_NPCData[npc_id])
        npc = g_objectList[g_NPCData[npc_id]->m_objectID].get();
    else
        npc = GetObjectFromID(npc_id);
    if (!npc)
        return 0;

    // North is -Z, east is +X (as in face_npc).
    const float radians = (float)dir * 45.0f * 3.14159265f / 180.0f;
    const float dx = sinf(radians);
    const float dz = -cosf(radians);
    npc->m_Direction = Vector3Normalize(Vector3{ dx, 0.0f, dz });
    float degrees = atan2f(dz, dx) * 180.0f / 3.14159265f - 90.0f;
    if (degrees < 0)
        degrees += 360.0f;
    npc->m_Angle = degrees;
    return 0;
}

// get_npc_object_id(npc_id) -> object id
static int LuaGetNpcObjectId(lua_State *L)
{
    int npc_id = (int)luaL_checkinteger(L, 1);
    if (npc_id == 356 || npc_id == -356) npc_id = 0;
    if (npc_id < 0 && npc_id > -256) npc_id = -npc_id;
    if (g_NPCData.find(npc_id) == g_NPCData.end() || !g_NPCData[npc_id])
    {
        lua_pushinteger(L, -1);
        return 1;
    }
    lua_pushinteger(L, g_NPCData[npc_id]->m_objectID);
    return 1;
}

// 0x0022 | get_avatar_ref
static int LuaGetAvatarRef(lua_State *L)
{
    // Return the player's object ID (Avatar is always NPC 0)
    if (g_NPCData.find(0) != g_NPCData.end())
    {
        lua_pushinteger(L, g_NPCData[0]->m_objectID);
    }
    else
    {
        lua_pushinteger(L, -1); // -1 if no player
    }
    return 1;
}

// 0x008D | get_party_list2
static int LuaGetPartyList2(lua_State *L)
{
    lua_newtable(L);

    if (!g_Player)
    {
        return 1;  // Return empty table
    }

    std::vector<int>& party_ids = g_Player->GetPartyMemberIds();
    int table_index = 1;

    for (int party_member_id : party_ids)
    {
        lua_pushinteger(L, table_index);
        lua_pushinteger(L, party_member_id);
        lua_settable(L, -3);
        table_index++;
    }

    return 1;
}

// 0x0093 | get_dead_party
static int LuaGetDeadParty(lua_State *L)
{
    lua_newtable(L);

    U7Object* ref = GetObjectFromID((int)lua_tointeger(L, 1));
    if (!ref)
        return 1;  // Return empty table

    // The dead leave the party list; ApplyDeath marks them so they can return.
    // Exult counts bodies within 50 tiles.
    constexpr float kMaxTiles = 50.0f;
    int table_index = 1;
    for (const auto& [npc_id, npc] : g_NPCData)
    {
        U7Object* body = npc ? GetObjectFromID(npc->m_objectID) : nullptr;
        if (!body || !body->IsDeathStatus() || (body->m_flags & kObjFlagInParty) == 0)
            continue;
        if (std::max(fabsf(body->m_Pos.x - ref->m_Pos.x), fabsf(body->m_Pos.z - ref->m_Pos.z)) >= kMaxTiles)
            continue;
        lua_pushinteger(L, npc->m_objectID);
        lua_rawseti(L, -2, table_index++);
    }

    return 1;
}

// Resolve object id for usecode scripts (±356 avatar, negative NPC, or object id).
static U7Object* ResolveUsecodeScriptTarget(int id)
{
    if (id == 356 || id == -356)
        id = 0;
    if (g_NPCData.find(id) != g_NPCData.end() && g_NPCData[id])
    {
        auto oit = g_objectList.find(g_NPCData[id]->m_objectID);
        if (oit != g_objectList.end())
            return oit->second.get();
    }
    if (id < 0 && id > -256)
    {
        int npc = -id;
        if (g_NPCData.find(npc) != g_NPCData.end() && g_NPCData[npc])
        {
            auto oit = g_objectList.find(g_NPCData[npc]->m_objectID);
            if (oit != g_objectList.end())
                return oit->second.get();
        }
    }
    return GetObjectFromID(id);
}

// Flatten a Lua usecode array (ints, strings, nested tables) into elems.
static void FlattenUsecodeArray(lua_State *L, int idx, std::vector<U7Object::UsecodeScriptElem>& out)
{
    if (!lua_istable(L, idx))
        return;
    const int absIdx = lua_absindex(L, idx);
    const int len = (int)lua_rawlen(L, absIdx);
    for (int i = 1; i <= len; ++i)
    {
        lua_rawgeti(L, absIdx, i);
        if (lua_isnumber(L, -1))
            out.push_back((int)lua_tointeger(L, -1));
        else if (lua_isstring(L, -1))
            out.push_back(std::string(lua_tostring(L, -1)));
        else if (lua_istable(L, -1))
            FlattenUsecodeArray(L, -1, out);
        lua_pop(L, 1);
    }
}

// Lua decompiler stores script arrays in reverse execution order.
static void ReverseUsecodeArray(std::vector<U7Object::UsecodeScriptElem>& code)
{
    std::reverse(code.begin(), code.end());
}

// Decompiler often embeds start-delay ticks as table[1]:
//   delayed_execute_usecode_array(obj, {16, "@text@", {17490, 7715}})
//   execute_usecode_array(obj, {0, "@text@", {17490, 7715}})
// Peel that leading delay when the caller did not already supply one.
// Do not peel when delaySec was set from a 3-arg form, or when the leading
// int is a usecode function id (e.g. {617, 17493, 7715} with explicit delay).
static void PeelLeadingUsecodeDelay(std::vector<U7Object::UsecodeScriptElem>& code, float& delaySec)
{
    if (delaySec > 0.0f || code.size() < 2)
        return;
    if (!std::holds_alternative<int>(code[0]))
        return;

    const int n = std::get<int>(code[0]);
    if (n < 0 || n > 255)
        return;

    bool looksLikeDelayPrefix = false;
    if (std::holds_alternative<std::string>(code[1]))
    {
        looksLikeDelayPrefix = true;
    }
    else
    {
        for (size_t i = 1; i < code.size(); ++i)
        {
            if (std::holds_alternative<int>(code[i]) && std::get<int>(code[i]) > 255)
            {
                looksLikeDelayPrefix = true;
                break;
            }
            if (std::holds_alternative<std::string>(code[i]))
            {
                looksLikeDelayPrefix = true;
                break;
            }
        }
    }

    if (!looksLikeDelayPrefix)
        return;

    delaySec = (float)n * 0.05f;
    code.erase(code.begin());
}

static bool ParseExecuteUsecodeArgs(lua_State *L, int& outObjId, int& outTableIdx, float& outDelaySec)
{
    outDelaySec = 0.0f;
    const int n = lua_gettop(L);
    if (n < 2)
        return false;

    // Forms:
    //   execute_usecode_array(obj, table)
    //   execute_usecode_array(table, obj)          -- reversed
    //   delayed_execute_usecode_array(obj, table, delay)
    //   delayed_execute_usecode_array(delay, table, obj)  -- common Lua decompile
    //   delayed_execute_usecode_array(delay, table)       -- rare
    if (n >= 3)
    {
        if (lua_istable(L, 2) && lua_isnumber(L, 1) && lua_isnumber(L, 3))
        {
            // delay, table, obj  OR  obj, table, delay
            int a = (int)lua_tointeger(L, 1);
            int c = (int)lua_tointeger(L, 3);
            // Delays are usually small (<1000 ticks); object ids are large.
            if (a >= 0 && a < 512 && (c > 512 || c < 0 || GetObjectFromID(c) || ResolveUsecodeScriptTarget(c)))
            {
                outDelaySec = (float)a * 0.05f; // ticks → seconds
                outTableIdx = 2;
                outObjId = c;
                return true;
            }
            outObjId = a;
            outTableIdx = 2;
            outDelaySec = (float)c * 0.05f;
            return true;
        }
    }

    if (lua_istable(L, 1) && lua_isnumber(L, 2))
    {
        outTableIdx = 1;
        outObjId = (int)lua_tointeger(L, 2);
        return true;
    }
    if (lua_isnumber(L, 1) && lua_istable(L, 2))
    {
        outObjId = (int)lua_tointeger(L, 1);
        outTableIdx = 2;
        return true;
    }
    return false;
}

// 0x0001 | execute_usecode_array
static int LuaExecuteUsecodeArray(lua_State *L)
{
    int objId = 0;
    int tableIdx = 0;
    float delaySec = 0.0f;
    if (!ParseExecuteUsecodeArgs(L, objId, tableIdx, delaySec))
    {
        lua_pushinteger(L, 0);
        return 1;
    }

    U7Object* obj = ResolveUsecodeScriptTarget(objId);
    if (!obj)
    {
        lua_pushinteger(L, 0);
        return 1;
    }

    std::vector<U7Object::UsecodeScriptElem> code;
    FlattenUsecodeArray(L, tableIdx, code);
    PeelLeadingUsecodeDelay(code, delaySec);
    ReverseUsecodeArray(code);
    obj->StartUsecodeScript(std::move(code), delaySec);

    lua_pushinteger(L, 0); // event id (Exult often returns 0)
    return 1;
}

// 0x0002 | delayed_execute_usecode_array
static int LuaDelayedExecuteUsecodeArray(lua_State *L)
{
    // Same parser — delay forms included.
    return LuaExecuteUsecodeArray(L);
}

// 0x0079 | in_usecode
static int LuaInUsecode(lua_State *L)
{
    int object_id = (int)lua_tointeger(L, 1);
    U7Object* obj = ResolveUsecodeScriptTarget(object_id);
    lua_pushboolean(L, obj && obj->IsInUsecodeScript());
    return 1;
}

// Helper: read a dest table as engine (x, y_height, z). Supports 1-based array or .x/.y/.z.
static bool LuaReadDestTable(lua_State *L, int idx, float& outX, float& outY, float& outZ)
{
    if (!lua_istable(L, idx))
        return false;

    lua_rawgeti(L, idx, 1);
    lua_rawgeti(L, idx, 2);
    lua_rawgeti(L, idx, 3);
    bool haveArray = lua_isnumber(L, -3) && lua_isnumber(L, -2) && lua_isnumber(L, -1);
    if (haveArray)
    {
        outX = (float)lua_tonumber(L, -3);
        outY = (float)lua_tonumber(L, -2);
        outZ = (float)lua_tonumber(L, -1);
    }
    lua_pop(L, 3);

    if (!haveArray)
    {
        lua_getfield(L, idx, "x");
        lua_getfield(L, idx, "y");
        lua_getfield(L, idx, "z");
        if (!lua_isnumber(L, -3) || !lua_isnumber(L, -2) || !lua_isnumber(L, -1))
        {
            lua_pop(L, 3);
            return false;
        }
        outX = (float)lua_tonumber(L, -3);
        outY = (float)lua_tonumber(L, -2);
        outZ = (float)lua_tonumber(L, -1);
        lua_pop(L, 3);
    }

    return true;
}

// Snap dest Y to nearest walkable surface at (floor(x), floor(z)), preferring near preferY.
static float SnapDestSurfaceY(float worldX, float worldZ, float preferY)
{
    if (!g_pathfindingSystem || !g_pathfindingSystem)
        return preferY;

    const int tx = (int)floorf(worldX);
    const int tz = (int)floorf(worldZ);
    auto heights = g_pathfindingSystem->GetWalkableSurfaceHeights(tx, tz);
    if (heights.empty())
        return preferY;

    float best = heights[0];
    float bestD = fabsf(best - preferY);
    for (float h : heights)
    {
        const float d = fabsf(h - preferY);
        if (d < bestD)
        {
            bestD = d;
            best = h;
        }
    }
    return best;
}

// 0x007D | path_run_usecode
// Exult: path_run_usecode(loc, usecode#, itemref, eventid [, simode])
// Walk Avatar to loc; on arrival call item's Lua script with eventid (usually 7).
// Also accepts reversed decompiler forms:
//   path_run_usecode(event, item, shape, loc)  or  path_run_usecode(event, shape, item, loc)
static int LuaPathRunUsecode(lua_State *L)
{
    float destX = 0, destY = 0, destZ = 0;
    int itemId = -1;
    int eventId = 7;
    int usecodeOrShape = -1; // usecode to run on the item on arrival (InteractVia)
    // Optional 5th arg (table-first form): walk all the way onto dest instead
    // of firing as soon as the item is in use range. The Orb's gate opens two
    // tiles away, inside that range, so without this the Avatar never moved.
    bool exact = false;

    const int nargs = lua_gettop(L);

    if (nargs >= 4 && lua_istable(L, 1))
    {
        // Exult / rewritten helpers: (dest, usecode/shape, item, event)
        if (!LuaReadDestTable(L, 1, destX, destY, destZ))
        {
            lua_pushboolean(L, 0);
            return 1;
        }
        usecodeOrShape = (int)luaL_optinteger(L, 2, -1);
        itemId = (int)luaL_checkinteger(L, 3);
        eventId = (int)luaL_optinteger(L, 4, 7);
        exact = (nargs >= 5 && lua_isboolean(L, 5) && lua_toboolean(L, 5));
    }
    else if (nargs >= 4 && lua_istable(L, 4))
    {
        // Decompiler-reversed: event first, dest last
        eventId = (int)luaL_checkinteger(L, 1);
        int a2 = (int)luaL_checkinteger(L, 2);
        int a3 = (int)luaL_checkinteger(L, 3);
        if (!LuaReadDestTable(L, 4, destX, destY, destZ))
        {
            lua_pushboolean(L, 0);
            return 1;
        }

        // Prefer the arg that resolves as a live object as itemref.
        U7Object* asItem2 = GetObjectFromID(a2);
        U7Object* asItem3 = GetObjectFromID(a3);
        if (asItem3 && !asItem2)
        {
            // (event, shape, item, dest)
            usecodeOrShape = a2;
            itemId = a3;
        }
        else if (asItem2 && !asItem3)
        {
            // (event, item, shape, dest)
            itemId = a2;
            usecodeOrShape = a3;
        }
        else if (asItem2)
        {
            // Both look like objects — treat as (event, item, shape, dest)
            itemId = a2;
            usecodeOrShape = a3;
        }
        else
        {
            // Fall back: (event, shape, item, dest)
            usecodeOrShape = a2;
            itemId = a3;
        }
    }
    else
    {
        NPCDebugPrint("path_run_usecode: bad arguments (need dest table + item + event)");
        lua_pushboolean(L, 0);
        return 1;
    }

    if (g_NPCData.find(0) == g_NPCData.end())
    {
        lua_pushboolean(L, 0);
        return 1;
    }

    U7Object* avatar = g_objectList[g_NPCData[0]->m_objectID].get();
    if (!avatar)
    {
        lua_pushboolean(L, 0);
        return 1;
    }

    // Dest from scripts may carry classic lift in Y; snap to walkable surface.
    destY = SnapDestSurfaceY(destX, destZ, avatar->m_Pos.y);
    Vector3 dest{ destX, destY, destZ };

    // Tall solids bake their tiles as impassable. Walk-to-use often targets the
    // object tile or a blocked offset — retarget to nearest walkable stand (r<=2).
    if (g_pathfindingSystem)
    {
        const int gx = (int)floorf(dest.x);
        const int gz = (int)floorf(dest.z);
        if (!g_pathfindingSystem->IsPositionWalkable(gx, gz, avatar->m_Pos.y, avatar))
        {
            Vector3 stand{};
            if (g_pathfindingSystem->FindNearestWalkableStand(dest, avatar->m_Pos.y, avatar, stand, 2))
            {
                NPCDebugPrint("path_run_usecode: dest (" +
                    std::to_string(gx) + "," + std::to_string(gz) +
                    ") blocked — standing at (" +
                    std::to_string((int)floorf(stand.x)) + "," +
                    std::to_string((int)floorf(stand.z)) + ")");
                dest = stand;
            }
        }
    }

    auto chebyshevTo = [](const Vector3& a, const Vector3& b) {
        const float dx = fabsf(a.x - b.x);
        const float dz = fabsf(a.z - b.z);
        return (dx > dz) ? dx : dz;
    };

    U7Object* itemObj = GetObjectFromID(itemId);
    const bool itemCarried = itemObj && itemObj->m_isContained;

    // Close enough already? For carried tools (bucket in pack @ 0,0,0), measure
    // against the stand destination; for world items, against the item.
    const float toDest = chebyshevTo(avatar->m_Pos, dest);
    const float toItem = (itemObj && !itemCarried)
        ? chebyshevTo(avatar->m_Pos, itemObj->m_Pos)
        : 1.0e9f;
    const float alreadyClose = exact ? toDest : ((toDest < toItem) ? toDest : toItem);
    const float useRange = exact ? U7Object::kPathRunExactRange : U7Object::kPathRunUseRange;

    if (itemObj && alreadyClose <= useRange)
    {
        avatar->ClearPendingUsecode();
        avatar->m_pathWaypoints.clear();
        avatar->m_currentWaypointIndex = 0;
        avatar->m_isMoving = false;
        avatar->SetDest(avatar->m_Pos);
        NPCDebugPrint("path_run_usecode: already in use-range (dest=" +
            std::to_string(toDest) + " item=" + std::to_string(toItem) +
            "), Interact(" + std::to_string(eventId) + ") on " + std::to_string(itemId));
        itemObj->InteractVia(usecodeOrShape, eventId);
        lua_pushboolean(L, 1);
        return 1;
    }

    avatar->ClearPendingUsecode();
    // Flat tile A* for walk-to-use — chunk hierarchy often fails when centers
    // sit inside buildings even though a tile path exists around them.
    avatar->PathfindToDest(dest, /*allowHierarchical=*/false);

    auto logPathDiag = [&](const char* tag) {
        if (!g_pathfindingSystem)
            return;
        const auto& d = g_pathfindingSystem->m_lastPathDiag;
        std::ostringstream ss;
        ss << "path_run_usecode " << tag
           << " avatar=(" << (int)avatar->m_Pos.x << "," << (int)avatar->m_Pos.z << ")"
           << " start=(" << d.startX << "," << d.startZ << ") walk=" << (d.startWalkable ? "Y" : "N")
           << " goal=(" << d.goalX << "," << d.goalZ << ") walk=" << (d.goalWalkable ? "Y" : "N")
           << " manh=" << d.manhattan
           << " nodes=" << d.nodesExplored << "/" << d.nodeBudget
           << (d.hitNodeBudget ? " BUDGET" : "")
           << " closest=" << d.closestDistToGoal << " @(" << d.closestX << "," << d.closestZ << ")";
        NPCDebugPrint(ss.str());
    };

    // PathfindToDest clears a trivial "already on tile" path — treat as arrived.
    if (avatar->m_pathWaypoints.empty() &&
        chebyshevTo(avatar->m_Pos, dest) <= useRange)
    {
        if (itemObj)
        {
            NPCDebugPrint("path_run_usecode: trivial/empty path but in range, Interact(" +
                std::to_string(eventId) + ") on " + std::to_string(itemId));
            itemObj->InteractVia(usecodeOrShape, eventId);
            lua_pushboolean(L, 1);
            return 1;
        }
    }

    if (avatar->m_pathWaypoints.empty())
    {
        logPathDiag("FAIL");
        // Try every walkable stand in r<=2 (not just the nearest).
        if (g_pathfindingSystem)
        {
            const int gx = (int)floorf(dest.x);
            const int gz = (int)floorf(dest.z);
            for (int r = 0; r <= 2 && avatar->m_pathWaypoints.empty(); ++r)
            {
                for (int dz = -r; dz <= r && avatar->m_pathWaypoints.empty(); ++dz)
                {
                    for (int dx = -r; dx <= r && avatar->m_pathWaypoints.empty(); ++dx)
                    {
                        if (std::max(std::abs(dx), std::abs(dz)) != r && r > 0)
                            continue;
                        const int tx = gx + dx;
                        const int tz = gz + dz;
                        if (!g_pathfindingSystem->IsPositionWalkable(tx, tz, avatar->m_Pos.y, avatar))
                            continue;
                        Vector3 stand{ tx + 0.5f, SnapDestSurfaceY((float)tx, (float)tz, avatar->m_Pos.y), tz + 0.5f };
                        avatar->PathfindToDest(stand, /*allowHierarchical=*/false);
                        if (!avatar->m_pathWaypoints.empty())
                        {
                            dest = stand;
                            NPCDebugPrint("path_run_usecode: alt stand (" +
                                std::to_string(tx) + "," + std::to_string(tz) + ") OK");
                        }
                    }
                }
            }
        }
    }

    if (avatar->m_pathWaypoints.empty())
    {
        // No path — use if already near stand point (or world item).
        if (itemObj && alreadyClose <= useRange)
        {
            NPCDebugPrint("path_run_usecode: no path but in use-range, Interact(" +
                std::to_string(eventId) + ") on " + std::to_string(itemId));
            itemObj->InteractVia(usecodeOrShape, eventId);
            lua_pushboolean(L, 1);
            return 1;
        }

        logPathDiag("FAIL-final");
        NPCDebugPrint("path_run_usecode: no path to (" +
            std::to_string(dest.x) + "," + std::to_string(dest.y) + "," +
            std::to_string(dest.z) + ")");
        lua_pushboolean(L, 0);
        return 1;
    }

    // Always remember stand point so proximity works for carried usecode items.
    avatar->SetPendingUsecode(itemId, eventId, dest.x, dest.z);
    avatar->SetPendingUsecodeFunction(usecodeOrShape);
    avatar->SetPendingUsecodeExact(exact);
    NPCDebugPrint("path_run_usecode: walking to (" +
        std::to_string(dest.x) + "," + std::to_string(dest.y) + "," +
        std::to_string(dest.z) + ") then event " + std::to_string(eventId) +
        " on object " + std::to_string(itemId));
    lua_pushboolean(L, 1);
    return 1;
}

// 0x005C | halt_scheduled
static int LuaHaltScheduled(lua_State *L)
{
    int object_id = (int)lua_tointeger(L, 1);

    // Avatar / ±356: stop walk-to-use as well as schedule
    if (object_id == 356 || object_id == -356)
        object_id = 0;

    auto haltObj = [](U7Object* obj) {
        if (!obj) return;
        obj->ClearPendingUsecode();
        obj->HaltUsecodeScript(false); // respects dont_halt
    };

    // Stop NPC's scheduled activity
    if (g_NPCData.find(object_id) != g_NPCData.end())
    {
        g_NPCData[object_id]->m_currentActivity = -1;  // Clear activity
        haltObj(g_objectList[g_NPCData[object_id]->m_objectID].get());
    }
    else
    {
        // Also accept raw object ids (get_avatar_ref returns object id)
        haltObj(GetObjectFromID(object_id));
    }

    return 0;
}

// 0x008B | set_path_failure
static int LuaSetPathFailure(lua_State *L)
{
    // callback function, object_id, event
    // Pathfinding callback not fully implemented
    // Would set function to call when pathfinding fails
    return 0;
}

// 0x0044 | get_weather — canonical IDs: 0 clear, 1 snow, 2 rain/storm, 3 sparkle,
// 4 fog, 5 overcast, 6 cloudy (see WeatherSystem / original SetWeather).
static int LuaGetWeather(lua_State *L)
{
    const int weather = g_WeatherSystem ? g_WeatherSystem->GetWeather() : 0;
    lua_pushinteger(L, weather);
    return 1;
}

// get_weather_intensity — 0 Light, 1 Medium (BG default), 2 Heavy (rain/snow density).
static int LuaGetWeatherIntensity(lua_State *L)
{
    const int intensity = g_WeatherSystem
        ? static_cast<int>(g_WeatherSystem->GetIntensity())
        : 1;
    lua_pushinteger(L, intensity);
    return 1;
}

// 0x0045 | set_weather(type [, duration_minutes [, intensity]])
// duration 0 = continuous (engine uses 6000 game minutes, matching original eggs).
// intensity omit/-1 = Medium; 0 Light, 1 Medium, 2 Heavy (rain/snow only).
static int LuaSetWeather(lua_State *L)
{
    const int type = (int)lua_tointeger(L, 1);
    const int duration = (int)luaL_optinteger(L, 2, 0);
    const int intensity = (int)luaL_optinteger(L, 3, -1);
    const bool atOnce = lua_toboolean(L, 4) != 0;   // skip the build-up
    if (g_WeatherSystem)
    {
        g_WeatherSystem->SetWeather(type, duration, false, {0, 0, 0}, -1, intensity);
        if (atOnce)
            g_WeatherSystem->SkipWeatherBuildUp();
    }
    return 0;
}

// get_weather_wind — returns dir (0=N … 7=NW), speed (0 Off / 1 Light / 2 Medium / 3 Heavy).
static int LuaGetWeatherWind(lua_State *L)
{
    const int dir = g_WeatherSystem ? g_WeatherSystem->GetWindDir() : 0;
    const int speed = g_WeatherSystem
        ? static_cast<int>(g_WeatherSystem->GetWindSpeed())
        : 0;
    lua_pushinteger(L, dir);
    lua_pushinteger(L, speed);
    return 2;
}

// set_weather_wind(dir [, speed]) — dir 0–7; speed omit/-1 keeps current (0–3 Off…Heavy).
static int LuaSetWeatherWind(lua_State *L)
{
    const int dir = (int)lua_tointeger(L, 1);
    const int speed = (int)luaL_optinteger(L, 2, -1);
    if (g_WeatherSystem)
    {
        g_WeatherSystem->SetWeatherWind(dir, speed);
    }
    return 0;
}

// 0x0090 | is_water
static int LuaIsWater(lua_State *L)
{
    int x = (int)lua_tointeger(L, 1);
    int y = (int)lua_tointeger(L, 2);

    // Check if coordinates are valid
    if (x < 0 || x >= 3072 || y < 0 || y >= 3072)
    {
        lua_pushboolean(L, 0);
        return 1;
    }

    // In Ultima 7, tiles 0-79 are typically water
    // Check the terrain tile at this position
    if (g_World.size() > (size_t)y && g_World[y].size() > (size_t)x)
    {
        unsigned short tile = g_World[y][x];
        bool is_water = (tile >= 0 && tile <= 79);
        lua_pushboolean(L, is_water);
    }
    else
    {
        lua_pushboolean(L, 0);
    }

    return 1;
}

// 0x000F | play_sound_effect(sound_id [, object_id [, max_range]])
// A string plays that file through the same player as a numbered effect.
static int LuaPlaySoundEffect(lua_State *L)
{
    if (lua_type(L, 1) == LUA_TSTRING)
    {
        const char* path = lua_tostring(L, 1);
        if (path && path[0] != '\0' && g_SoundSystem)
        {
            g_SoundSystem->PlaySound(path);
        }
        return 0;
    }

    int sound_id = (int)luaL_checkinteger(L, 1);
    if (sound_id < 0)
    {
        return 0;
    }

    std::string path = BuildU7SfxPath(sound_id);
    if (lua_gettop(L) >= 2 && lua_isnumber(L, 2))
    {
        int objectId = (int)lua_tointeger(L, 2);
        float maxRange = (float)luaL_optnumber(L, 3, g_SoundSystem->GetSpatialDefaultRange());
        g_SoundSystem->PlaySoundAtObject(path, objectId, maxRange);
    }
    else
    {
        g_SoundSystem->PlaySound(path);
    }

    return 0;
}

// Instrument stinger: Audio/Music/NNbg.ogg via PlaySound (does not replace BGM stream).
// play_instrument(object_id, track) — returns true if started, false if stopped (toggle).
static int LuaPlayInstrument(lua_State *L)
{
    int objectId = (int)luaL_checkinteger(L, 1);
    int track = (int)luaL_checkinteger(L, 2);
    if (track < 0)
    {
        lua_pushboolean(L, 0);
        return 1;
    }

    float maxRange = (float)luaL_optnumber(L, 3, g_SoundSystem->GetSpatialDefaultRange());
    bool started = g_SoundSystem->PlayInstrument(objectId, BuildU7MusicPath(track), maxRange);
    lua_pushboolean(L, started ? 1 : 0);
    return 1;
}

static int LuaStopInstrument(lua_State *L)
{
    int objectId = (int)luaL_checkinteger(L, 1);
    bool stopped = g_SoundSystem->StopInstrument(objectId);
    lua_pushboolean(L, stopped ? 1 : 0);
    return 1;
}

static int LuaPlayLoopingSoundEffect(lua_State *L)
{
    int objectId = (int)luaL_checkinteger(L, 1);
    int soundId = (int)luaL_checkinteger(L, 2);
    float maxRange = (float)luaL_optnumber(L, 3, g_SoundSystem->GetSpatialDefaultRange());
    bool stopWhenNotVisible = lua_toboolean(L, 4) != 0;
    if (soundId < 0)
        return 0;
    g_SoundSystem->PlayLoopingSoundEffect(objectId, BuildU7SfxPath(soundId), maxRange, stopWhenNotVisible);
    return 0;
}

static int LuaStopLoopingSoundEffect(lua_State *L)
{
    int objectId = (int)luaL_checkinteger(L, 1);
    g_SoundSystem->StopLoopingSoundEffect(objectId);
    return 0;
}

// Speech track most recently asked for by start_speech. Voice files are not
// played yet, so scripts fall back to their text version (usecode 0x614 reads
// this with get_speech_track to pick which lines to show).
static int g_speechTrack = -1;

// 0x0069 | get_speech_track
static int LuaGetSpeechTrack(lua_State *L)
{
    lua_pushinteger(L, g_speechTrack);
    return 1;
}

// 0x0074 | start_speech(track) — remembers the track; returns false because no
// voice is played, which sends the original scripts to their text fallback.
static int LuaStartSpeech(lua_State *L)
{
    g_speechTrack = (int)luaL_checkinteger(L, 1);
    lua_pushboolean(L, 0);
    return 1;
}

// 0x0053 | sprite_effect — Exult: (id, frame, dx, dy, world_z, world_x, sprite_num)
// world_z/world_x are horizontal tile axes; height comes from the tile surface in original U7.
static int LuaSpriteEffect(lua_State *L)
{
    if (!g_SpriteEffectSystem)
    {
        return 0;
    }

    int spriteNum = (int)luaL_checkinteger(L, 7);
    float worldZ = (float)luaL_checknumber(L, 5);
    float worldX = (float)luaL_checknumber(L, 6);
    float worldY = 0.0f;
    if (lua_gettop(L) >= 8 && lua_isnumber(L, 8))
    {
        worldY = (float)lua_tonumber(L, 8);
    }

    g_SpriteEffectSystem->Spawn(spriteNum, Vector3{ worldX, worldY, worldZ });
    return 0;
}

// 0x007B | obj_sprite_effect — (object_id, sprite_num[, height_above_top])
static int LuaObjSpriteEffect(lua_State *L)
{
    if (!g_SpriteEffectSystem)
    {
        return 0;
    }

    int objectId = (int)luaL_checkinteger(L, 1);
    int spriteNum = (int)luaL_checkinteger(L, 2);
    // Exult obj_sprite_effect anchors at the object tile; optional lift above top.
    float heightAboveTop = 0.0f;
    if (lua_gettop(L) >= 3 && lua_isnumber(L, 3))
    {
        heightAboveTop = (float)lua_tonumber(L, 3);
    }

    g_SpriteEffectSystem->SpawnOnObject(objectId, spriteNum, heightAboveTop);
    return 0;
}

// 0x008C | fade_palette
static int LuaFadePalette(lua_State *L)
{
    // int cycles = (int)lua_tointeger(L, 1);
    // int in_or_out = (int)lua_tointeger(L, 2);
    // int unknown = (int)lua_tointeger(L, 3);

    // Screen fading not yet implemented
    // Would fade screen to/from black
    return 0;
}

// 0x0092 | set_camera
static int LuaSetCameraTarget(lua_State *L)
{
    int object_id = (int)lua_tointeger(L, 1);

    // In full implementation, would center camera on object
    // For now, just validate object exists
    if (g_objectList.find(object_id) != g_objectList.end())
    {
        // Could set g_CameraTarget or similar
    }

    return 0;
}

// 0x0091 | reset_conv_face
// reset_conv_face: show the face of the NPC the conversation is with again,
// after a companion has spoken (shops: "I will carry some.").
static int LuaResetConvFace(lua_State *L)
{
    if (g_ConversationState)
        g_ConversationState->ResetToMainSpeaker();
    return 0;
}

// 0x0085 | is_blocked
// Args are world x, elevation y, world z. Callers often pass tile centers
// (e.g. 970.5) — must use tonumber+floor; lua_tointeger rejects non-integrals
// in Lua 5.3+ and returns 0, which marked every stand tile blocked and skipped
// path_run_usecode entirely (levers/wells flash-fail with no walk).
static int LuaIsBlocked(lua_State *L)
{
	const int x = (int)floor(luaL_optnumber(L, 1, 0));
	const float elev = (float)luaL_optnumber(L, 2, 0);  // elevation / feet Y
	const int z = (int)floor(luaL_optnumber(L, 3, 0));

	if (!g_pathfindingSystem)
	{
		lua_pushboolean(L, 1);
		return 1;
	}

	const bool walkable = g_pathfindingSystem->IsPositionWalkable(x, z, elev);
	lua_pushboolean(L, !walkable); // Return true if blocked
	return 1;
}

// 0x0072 | is_readied
static int LuaIsReadied(lua_State *L)
{
    // int object_id = (int)lua_tointeger(L, 1);
    // int equipment_slot = (int)lua_tointeger(L, 2);
    // int npc_id = (int)lua_tointeger(L, 3);

    // Equipment system not yet fully implemented
    // Would check if item is in NPC's equipment slot
    lua_pushboolean(L, 0);
    return 1;
}

// 0x0010 | die_roll
static int LuaDieRoll(lua_State *L)
{
    int num_dice = (int)lua_tointeger(L, 1);
    int num_sides = (int)lua_tointeger(L, 2);

    // Roll num_dice dice with num_sides each, return sum
    int total = 0;
    for (int i = 0; i < num_dice; i++)
    {
        total += g_NonVitalRNG->RandomRange(1, num_sides);
    }

    lua_pushinteger(L, total);
    return 1;
}

// 0x004A | roll_to_win
static int LuaRollToWin(lua_State *L)
{
    int odds = (int)lua_tointeger(L, 1);

    // Roll 1-100, success if <= odds
    int roll = g_NonVitalRNG->RandomRange(1, 100);
    bool success = (roll <= odds);

    lua_pushboolean(L, success);
    return 1;
}

// ============================================================================
// EXULT INTRINSICS - LOW PRIORITY
// ============================================================================

// 0x007E | close_gumps
static int LuaCloseGumps(lua_State *L)
{
    // Gump UI system not yet implemented
    // Would close all open UI windows
    return 0;
}

// 0x0080 | close_gump
static int LuaCloseGump(lua_State *L)
{
    // Gump UI system not yet implemented
    // Would close current/top UI window
    return 0;
}

// 0x0081 | in_gump_mode
static int LuaInGumpMode(lua_State *L)
{
    // Gump UI system not yet implemented
    // Would check if any UI window is open
    lua_pushboolean(L, 0);
    return 1;
}

// 0x0055 | book_mode
static int LuaBookMode(lua_State *L)
{
    // Book reading UI not yet implemented
    // Would enter book reading mode
    return 0;
}

// 0x0033 | click_on_item — Exult: enter use-cursor mode and return the chosen object.
// Same behavior as object_select_modal (green usepointer); optional arg ignored.
// Combat queued casts set a forced target so the script does not yield for a click.
static int LuaClickOnItem(lua_State *L)
{
    if (g_StateMachine && g_StateMachine->GetCurrentState() == STATE_MAINSTATE)
    {
        auto* main = dynamic_cast<MainState*>(g_StateMachine->GetState(STATE_MAINSTATE));
        if (main)
        {
            const int forced = main->TakeForcedSpellTarget();
            if (forced > 0)
            {
                if (g_LuaDebug)
                    NPCDebugPrint("LUA: click_on_item → forced target " + std::to_string(forced));
                lua_pushinteger(L, forced);
                return 1;
            }
            if (g_LuaDebug) NPCDebugPrint("LUA: click_on_item → object selection mode");
            main->StartObjectSelectionMode();
            main->SetLuaFunction(g_ScriptingSystem->m_currentScript);
        }
    }
    return lua_yield(L, 0);
}

// Ground-target picker. Does not change click_on_item's integer return.
// Returns objId, tileX, tileZ, lift. Cancel (Esc) resumes with a single 0,
// so tileX is nil. A forced combat tile returns immediately.
// Optional arg is the caster, used to pick the walkable surface near their feet.
static int LuaClickOnTile(lua_State *L)
{
    if (g_StateMachine && g_StateMachine->GetCurrentState() == STATE_MAINSTATE)
    {
        auto* main = dynamic_cast<MainState*>(g_StateMachine->GetState(STATE_MAINSTATE));
        if (main)
        {
            int objId = 0;
            int tileX = 0;
            int tileZ = 0;
            float tileY = 0.0f;
            if (main->TakeForcedSpellTile(objId, tileX, tileZ, tileY))
            {
                lua_pushinteger(L, objId);
                lua_pushinteger(L, tileX);
                lua_pushinteger(L, tileZ);
                lua_pushnumber(L, tileY);
                return 4;
            }

            float preferredY = 0.0f;
            if (lua_gettop(L) >= 1 && lua_isnumber(L, 1))
            {
                U7Object* caster = GetObjectFromID((int)lua_tointeger(L, 1));
                if (caster)
                    preferredY = caster->m_Pos.y;
            }
            else if (g_Player && g_Player->GetAvatarObject())
            {
                preferredY = g_Player->GetAvatarObject()->m_Pos.y;
            }

            if (g_LuaDebug) NPCDebugPrint("LUA: click_on_tile → tile selection mode");
            main->StartTileSelectionMode(preferredY);
            main->SetLuaFunction(g_ScriptingSystem->m_currentScript);
        }
    }
    return lua_yield(L, 0);
}

// Spell fire field: quality 100 and a real 20s removal. Shape 895 burns either way.
static int LuaArmFireField(lua_State *L)
{
    int object_id = (int)luaL_checkinteger(L, 1);
    U7Object* obj = GetObjectFromID(object_id);
    if (!obj)
        return 0;

    const int shape = obj->m_shapeData ? obj->m_shapeData->m_shape : obj->m_ObjectType;
    if (shape != kFireFieldShape)
        return 0;

    obj->ArmFireField(kFireFieldLifetimeSec);
    return 0;
}

// Por Xen event 2. The caster is the object the gesture script calls back.
static int LuaCauseDancing(lua_State *L)
{
    U7Object* caster = GetObjectFromID((int)luaL_checkinteger(L, 1));
    if (caster)
        caster->CauseDancing();
    return 0;
}

// Quas Wis event 2.
static int LuaCauseFear(lua_State *L)
{
    U7Object* caster = GetObjectFromID((int)luaL_checkinteger(L, 1));
    if (caster)
        caster->CauseFear();
    return 0;
}

// In Quas Xen. The copy appears 4 usecode ticks later.
static int LuaScheduleClone(lua_State *L)
{
    ScheduleClone((int)luaL_checkinteger(L, 1));
    return 0;
}

// Kal Flam Grav. Twelve fire fields around the chosen tile.
static int LuaPlaceFireRing(lua_State *L)
{
    const int tileX = (int)luaL_checkinteger(L, 1);
    const int tileZ = (int)luaL_checkinteger(L, 2);
    const float lift = (float)luaL_checknumber(L, 3);
    PlaceFireRing(tileX, tileZ, lift);
    return 0;
}

// Vas In Flam Grav.
static int LuaFlameStrike(lua_State *L)
{
    U7Object* caster = GetObjectFromID((int)luaL_checkinteger(L, 1));
    if (caster)
        CastFlameStrike(caster);
    return 0;
}

// Vas Oort Hur.
static int LuaStartMagicStorm(lua_State *L)
{
    U7Object* caster = GetObjectFromID((int)luaL_checkinteger(L, 1));
    if (caster)
        StartMagicStorm(caster);
    return 0;
}

// In Nox Grav. The field stays until it poisons someone.
static int LuaArmPoisonField(lua_State *L)
{
    U7Object* obj = GetObjectFromID((int)luaL_checkinteger(L, 1));
    if (obj)
        obj->ArmPoisonField();
    return 0;
}

// In Zu Grav. The field stays until it puts someone to sleep.
static int LuaArmSleepField(lua_State *L)
{
    U7Object* obj = GetObjectFromID((int)luaL_checkinteger(L, 1));
    if (obj)
        obj->ArmSleepField();
    return 0;
}

// Vas Por Ylem event 2.
static int LuaCauseTremor(lua_State *L)
{
    U7Object* caster = GetObjectFromID((int)luaL_checkinteger(L, 1));
    if (caster)
        CastTremor(caster);
    return 0;
}

// Rel Ylem. The lead becomes a gold nugget one second later.
static int LuaScheduleCreateGold(lua_State *L)
{
    ScheduleCreateGold((int)luaL_checkinteger(L, 1));
    return 0;
}

// In Sanct Grav. True when a walkable surface is within 2 of the chosen lift.
static int LuaEnergyFieldTileOpen(lua_State *L)
{
    const int tileX = (int)luaL_checkinteger(L, 1);
    const int tileZ = (int)luaL_checkinteger(L, 2);
    const float lift = (float)luaL_checknumber(L, 3);
    lua_pushboolean(L, SpellSurfaceOpen(tileX, tileZ, lift) ? 1 : 0);
    return 1;
}

// In Sanct Grav. Shape 768, impassable, removed after 40 seconds. No damage.
static int LuaPlaceEnergyField(lua_State *L)
{
    const int tileX = (int)luaL_checkinteger(L, 1);
    const int tileZ = (int)luaL_checkinteger(L, 2);
    const float lift = (float)luaL_checknumber(L, 3);
    lua_pushinteger(L, PlaceEnergyField(tileX, tileZ, lift));
    return 1;
}

// Tym Vas Flam. The marker is attacked after 2.4s and removed after 2.8s.
static int LuaScheduleDelayedBlast(lua_State *L)
{
    ScheduleDelayedBlast((int)luaL_checkinteger(L, 1), (int)luaL_checkinteger(L, 2));
    return 0;
}

// Vas An Xen Ex.
static int LuaMassCharm(lua_State *L)
{
    U7Object* caster = GetObjectFromID((int)luaL_checkinteger(L, 1));
    if (caster)
        CastMassCharm(caster);
    return 0;
}

// In Vas Por.
static int LuaMassMight(lua_State *L)
{
    U7Object* caster = GetObjectFromID((int)luaL_checkinteger(L, 1));
    if (caster)
        CastMassMight(caster);
    return 0;
}

// Vas Mani. Heals the party and clears poison and paralysis.
static int LuaCastRestoration(lua_State *L)
{
    U7Object* caster = GetObjectFromID((int)luaL_checkinteger(L, 1));
    CastRestoration(caster);
    return 0;
}

// 0x000C | input_numeric_value
// input_numeric_value(min, max, step, default): the number slider, as in the
// original (shops: "How many?"). Same conversation step as ask_number, no prompt.
static int LuaInputNumericValue(lua_State *L)
{
    const int minValue = (int)luaL_optinteger(L, 1, 0);
    const int maxValue = (int)luaL_optinteger(L, 2, minValue);
    const int defaultValue = (int)luaL_optinteger(L, 4, minValue);

    if (!g_ConversationState || maxValue <= minValue)
    {
        lua_pushinteger(L, std::max(minValue, std::min(defaultValue, maxValue)));
        return 1;
    }

    ConversationState::ConversationStep step;
    step.type = ConversationState::ConversationStepType::STEP_GET_AMOUNT_FROM_NUMBER_BAR;
    step.dialog = "";
    step.data.clear();
    step.data.push_back(minValue);
    step.data.push_back(maxValue);
    step.data.push_back(std::max(minValue, std::min(defaultValue, maxValue)));
    step.npcId = 0;
    step.frame = 0;
    g_ConversationState->AddStep(step);

    return lua_yield(L, 0);
}

// 0x0009 | clear_answers
static int LuaClearAnswersExult(lua_State *L)
{
    // Conversation system exists separately
    // This would clear answer options in conversation UI
    // Note: Different from existing LuaClearAnswers which is our custom implementation
    return 0;
}

// 0x0059 | earthquake
static int LuaEarthquake(lua_State *L)
{
    int count = 1;
    if (lua_gettop(L) >= 1 && lua_isnumber(L, 1))
        count = (int)lua_tointeger(L, 1);
    StartEarthquake(count);
    return 0;
}

// Vas Kal An Mani. Sprite, rain, then the kill after the gesture.
static int LuaCastArmageddon(lua_State *L)
{
    U7Object* caster = GetObjectFromID((int)luaL_checkinteger(L, 1));
    if (caster)
        CastArmageddon(caster);
    return 0;
}

// 0x005B | armageddon
static int LuaArmageddon(lua_State *L)
{
    U7Object* caster = nullptr;
    if (lua_gettop(L) >= 1 && lua_isnumber(L, 1))
        caster = GetObjectFromID((int)lua_tointeger(L, 1));
    if (!caster && g_Player)
        caster = g_Player->GetAvatarObject();
    if (caster)
        CastArmageddon(caster);
    return 0;
}

// Vas Corp.
static int LuaMassDeath(lua_State *L)
{
    U7Object* caster = GetObjectFromID((int)luaL_checkinteger(L, 1));
    if (caster)
        CastMassDeath(caster);
    return 0;
}

// In Mani Corp. True when a dead NPC stands back up.
static int LuaCastResurrect(lua_State *L)
{
    U7Object* target = GetObjectFromID((int)luaL_checkinteger(L, 1));
    lua_pushboolean(L, CastResurrect(target) ? 1 : 0);
    return 1;
}

// 0x0050 | wizard_eye(ticks [, unused]) — temporary freecam (Exult ShowWizardEye).
static int LuaWizardEye(lua_State *L)
{
    const int ticks = (int)luaL_optinteger(L, 1, 45);
    (void)luaL_optinteger(L, 2, 200);
    StartWizardEye(ticks);
    return 0;
}

// Exult stores a usecode fun# for the next remote use; we keep the value for
// parity but spells call use_object() directly.
static int g_telekenesisFun = -1;

// 0x0095 | telekenesis(fun#)
static int LuaTelekenesis(lua_State *L)
{
    g_telekenesisFun = (int)luaL_checkinteger(L, 1);
    return 0;
}

// use_object(object_id) — remote double-click / Telekinesis use.
// Levers/winches (787,788,949,950) use Interact(2); other scripts Interact(1);
// unlocked containers OpenGump. Returns true on success.
static int LuaUseObject(lua_State *L)
{
    const int object_id = (int)luaL_checkinteger(L, 1);
    U7Object* obj = GetObjectFromID(object_id);
    if (!obj || obj->GetIsDead())
    {
        lua_pushboolean(L, 0);
        return 1;
    }

    if (obj->m_UnitType == U7Object::UnitTypes::UNIT_TYPE_NPC)
    {
        lua_pushboolean(L, 0);
        return 1;
    }

    const int shape = obj->m_ObjectType;
    // Oracle Telekinesis lever/winch shapes — event 2 toggles without walk-to.
    if (shape == 787 || shape == 788 || shape == 949 || shape == 950)
    {
        obj->Interact(2);
        lua_pushboolean(L, 1);
        return 1;
    }

    const bool hasScript = obj->m_shapeData &&
        !obj->m_shapeData->m_luaScript.empty() &&
        obj->m_shapeData->m_luaScript != "default";
    const bool isDoor = obj->m_objectData && obj->m_objectData->m_isDoor;

    if (isDoor || obj->m_hasConversationTree || hasScript)
    {
        obj->Interact(1);
        lua_pushboolean(L, 1);
        return 1;
    }

    if (obj->m_isContainer)
    {
        if (obj->IsLocked())
        {
            if (g_mainState)
                g_mainState->Bark(obj, "Locked");
            lua_pushboolean(L, 0);
            return 1;
        }
        if (g_mainState)
        {
            g_mainState->OpenGump(object_id);
            lua_pushboolean(L, 1);
            return 1;
        }
    }

    lua_pushboolean(L, 0);
    return 1;
}

// 0x0057 | cause_light — Exult add_special_light(units): += units/20 game minutes.
static int LuaCauseLight(lua_State *L)
{
    const int light_level = static_cast<int>(lua_tointeger(L, 1));
    // In Lor 500 → 25 min; Great Light 5000 → 250; potion/fountain 100 → 5.
    g_spellLightRemaining += static_cast<float>(light_level) / 20.f;
    if (g_Terrain)
    {
        g_Terrain->MarkDirty();
    }
    return 0;
}

// 0x0048 | display_map — Peer (Vas Wis) opens the minimap gump.
static int LuaDisplayMap(lua_State *L)
{
	(void)L;
	if (g_mainState)
		g_mainState->OpenMinimapGump(0);
	return 0;
}

// 0x004F | display_area
static int LuaDisplayArea(lua_State *L)
{
    // int object_id = (int)lua_tointeger(L, 1);

    // Debug UI not implemented - would show region around object
    return 0;
}

// 0x0094 | view_tile
static int LuaViewTile(lua_State *L)
{
    // Debug UI not implemented - would show tile data
    return 0;
}

// 0x006A | flash_mouse
static int LuaFlashMouse(lua_State *L)
{
    // int flash_type = (int)lua_tointeger(L, 1);

    // Mouse cursor effects not implemented
    return 0;
}

// 0x0056 | stop_time. Exult multiplies the argument by 250 ms. 100 is 25 seconds.
static int LuaStopTime(lua_State *L)
{
    int length = 100;
    if (lua_gettop(L) >= 1 && lua_isnumber(L, 1))
        length = (int)lua_tointeger(L, 1);
    StartTimeStop(length);
    return 0;
}

// 0x0073 | restart_game
static int LuaRestartGame(lua_State *L)
{
    // Back to the title screen, with the world as a new game starts it.
    if (g_mainState)
        g_mainState->m_restartRequested = true;
    return 0;
}

// 0x005D | lightning() — one screen flash. The wand also plays sfx 62 itself.
static int LuaLightning(lua_State *L)
{
    (void)L;
    if (g_WeatherSystem)
    {
        g_WeatherSystem->StartUsecodeLightning();
    }
    return 0;
}

// 0x0075 | run_endgame
static int LuaRunEndgame(lua_State *L)
{
    // int ending_number = (int)lua_tointeger(L, 1);

    // Endgame sequence not implemented - would play finale
    return 0;
}

// 0x006B | get_item_frame_rot
static int LuaGetItemFrameRot(lua_State *L)
{
    int object_id = (int)lua_tointeger(L, 1);

    // Frame rotation for rotatable objects (chairs, etc.)
    // Return 0 for default orientation
    lua_pushinteger(L, 0);
    return 1;
}

// 0x006C | set_item_frame_rot
static int LuaSetItemFrameRot(lua_State *L)
{
    int object_id = (int)lua_tointeger(L, 1);
    int rotation_frame = (int)lua_tointeger(L, 2);

    // Frame rotation - would set orientation of object
    return 0;
}

// 0x0058 | get_barge
static int LuaGetBarge(lua_State *L)
{
    // int object_id = (int)lua_tointeger(L, 1);

    // Vehicle system not implemented - would return ship/barge ID
    lua_pushnil(L);
    return 1;
}

// 0x0065 | get_timer(timer): how many hours ago the timer was set. One that was
// never set counts from the start of the game.
static int LuaGetTimer(lua_State *L)
{
    const int timer = (int)lua_tointeger(L, 1);
    int64_t hours = 0;
    if (timer >= 0 && timer < kUsecodeTimerCount)
        hours = GameAbsoluteMinute() / 60 - g_usecodeTimers[timer];
    lua_pushinteger(L, hours);
    return 1;
}

// 0x0066 | set_timer(timer): start counting the hours from now.
static int LuaSetTimer(lua_State *L)
{
    const int timer = (int)lua_tointeger(L, 1);
    if (timer >= 0 && timer < kUsecodeTimerCount)
        g_usecodeTimers[timer] = GameAbsoluteMinute() / 60;
    return 0;
}

// 0x0062 | is_pc_inside
static int LuaIsPCInside(lua_State *L)
{
    // Indoor/outdoor detection not implemented
    // Would check if player in building/dungeon
    lua_pushboolean(L, 0);
    return 1;
}

// 0x0063 | set_orrery
// Usecode (utility_event_0481): set_orrery(state, pos) — state is count of SET plot flags (0..9; B0).
// Exult intrinsic is (pos, state); decompiled Lua passes state first. We take arg1 as state.
static int LuaSetOrrery(lua_State *L)
{
    const int state = static_cast<int>(luaL_checkinteger(L, 1));
    if (g_WeatherSystem)
    {
        g_WeatherSystem->SetOrreryState(state);
    }
    return 0;
}

// 0x005E | get_array_size
static int LuaGetArraySize(lua_State *L)
{
    // Get size of Lua table
    size_t size = lua_rawlen(L, 1);
    lua_pushinteger(L, size);
    return 1;
}

// Shape 330. The mark lives on the stone, so each of the eight stones is its own place.
static constexpr int kVirtueStoneShape = 330;
// Usecode gflags[0x39]. Set while the Codex attunes the party. Recall clears it.
static constexpr int kAttunedSpiritualityFlag = 0x39;

static U7Object* VirtueStoneFromLua(lua_State* L)
{
    if (lua_gettop(L) < 1 || !lua_isnumber(L, 1))
        return nullptr;
    U7Object* stone = GetObjectFromID((int)lua_tointeger(L, 1));
    if (!stone || stone->m_ObjectType != kVirtueStoneShape)
        return nullptr;
    return stone;
}

// 0x005F | mark_virtue_stone(stone) — store the Avatar's current position on that stone.
static int LuaMarkVirtueStone(lua_State *L)
{
    U7Object* stone = VirtueStoneFromLua(L);
    if (!stone || !g_Player)
        return 0;
    if (g_ScriptingSystem && g_ScriptingSystem->GetFlag(kAttunedSpiritualityFlag))
        return 0;

    U7Object* avatar = g_Player->GetAvatarObject();
    if (!avatar)
        return 0;

    stone->m_virtueMarked = true;
    stone->m_virtueX = avatar->m_Pos.x;
    stone->m_virtueY = avatar->m_Pos.y;
    stone->m_virtueZ = avatar->m_Pos.z;

    const int tileX = (int)floorf(avatar->m_Pos.x);
    const int tileZ = (int)floorf(avatar->m_Pos.z);
    AddConsoleString(
        "Marked virtue stone at (" + std::to_string(tileX) + ", " +
        std::to_string(tileZ) + ").", SKYBLUE);
    return 0;
}

// 0x0060 | recall_virtue_stone(stone) — party teleports to the position stored on that stone.
static int LuaRecallVirtueStone(lua_State *L)
{
    U7Object* stone = VirtueStoneFromLua(L);
    if (!stone)
        return 0;

    if (g_ScriptingSystem)
        g_ScriptingSystem->SetFlag(kAttunedSpiritualityFlag, false);

    if (!stone->m_virtueMarked)
    {
        AddConsoleString("The virtue stone has no marked location.", YELLOW);
        return 0;
    }

    TeleportPartyToPosition(stone->m_virtueX, stone->m_virtueY, stone->m_virtueZ);
    return 0;
}

// teleport_party(x, lift, z) - the whole party to a tile, as usecode's
// move_object(-357, pos) does (Orb of the Moons gates). x/z are tile coords.
static int LuaTeleportParty(lua_State *L)
{
    const float x = static_cast<float>(luaL_checknumber(L, 1));
    const float lift = static_cast<float>(luaL_checknumber(L, 2));
    const float z = static_cast<float>(luaL_checknumber(L, 3));
    TeleportPartyToPosition(floorf(x) + 0.5f, lift, floorf(z) + 0.5f);
    return 0;
}

// place_npc(npc_id, x, lift, z, direction): stand an NPC on a tile at once,
// stopping whatever walk, script or schedule activity they were busy with.
// The camera goes with the Avatar.
static int LuaPlaceNpc(lua_State *L)
{
    const int npc_id = ResolveNpcNumber((int)luaL_checkinteger(L, 1));
    const float x = floorf((float)luaL_checknumber(L, 2)) + 0.5f;
    const float lift = (float)luaL_checknumber(L, 3);
    const float z = floorf((float)luaL_checknumber(L, 4)) + 0.5f;
    const int direction = (int)luaL_optinteger(L, 5, 4);

    auto it = g_NPCData.find(npc_id);
    U7Object* npc = (it != g_NPCData.end() && it->second) ? GetObjectFromID(it->second->m_objectID) : nullptr;
    if (!npc)
        return 0;

    if (it->second->m_lastActivity >= 0)
    {
        g_ScriptingSystem->CleanupCoroutine(
            GetActivityScriptName(it->second->m_lastActivity) + "_" + std::to_string(npc_id));
        it->second->m_lastActivity = -1;
    }
    npc->ClearPendingUsecode();
    npc->HaltUsecodeScript(true);
    npc->ClearOverrideFrame();
    npc->ReleaseFurnitureClaim();
    npc->m_furnitureObjectId = -1;
    npc->m_pathWaypoints.clear();
    npc->m_currentWaypointIndex = 0;
    npc->m_pathfindingPending = false;
    npc->m_isSchedulePath = false;
    npc->m_isMoving = false;
    npc->SetPos({ x, lift, z });
    npc->SetDest({ x, lift, z });

    // North is -Z, east is +X (as in set_npc_facing).
    const float radians = (float)direction * 45.0f * DEG2RAD;
    const float dx = sinf(radians);
    const float dz = -cosf(radians);
    npc->m_Direction = Vector3{ dx, 0.0f, dz };
    float degrees = atan2f(dz, dx) * RAD2DEG - 90.0f;
    if (degrees < 0)
        degrees += 360.0f;
    npc->m_Angle = degrees;

    if (npc_id == 0)
    {
        LockCameraToAvatar();
        CameraUpdate(true);
    }
    return 0;
}

static int LuaIsSandboxMode(lua_State *L)
{
    lua_pushboolean(L, g_mainState && g_mainState->m_gameMode == MainStateModes::MAIN_STATE_MODE_SANDBOX);
    return 1;
}

// 0x0083 | UNKNOWN (set_time_palette)
static int LuaSetTimePalette(lua_State *L)
{
    // Time-based palette not implemented - would adjust colors for time of day
    return 0;
}

// ============================================================================
// NPC Activity System Helper Functions
// ============================================================================

// distance_to(npc_id, object_id) -> number
static int LuaDistanceTo(lua_State *L)
{
    int npc_id = luaL_checkinteger(L, 1);
    int object_id = luaL_checkinteger(L, 2);
    if (npc_id == 356 || npc_id == -356) npc_id = 0;
    if (npc_id < 0 && npc_id > -256) npc_id = -npc_id;

    U7Object* npc = ResolveScheduleActor(npc_id);
    U7Object* target = GetObjectFromID(object_id);

    if (!npc || !target)
    {
        // Sit/sleep pass world ids. luaL_error would abort the activity coroutine.
        lua_pushnumber(L, 999999.0);
        return 1;
    }

    Vector3 npcPos = npc->GetPos();
    Vector3 targetPos = target->GetPos();
    float distance = Vector3Distance(npcPos, targetPos);

    lua_pushnumber(L, distance);
    return 1;
}

// is_near_object(npc_id, object_id, distance) -> boolean
static int LuaIsNearObject(lua_State *L)
{
    int npc_id = luaL_checkinteger(L, 1);
    int object_id = luaL_checkinteger(L, 2);
    float max_distance = (float)luaL_checknumber(L, 3);

    if (g_NPCData.find(npc_id) == g_NPCData.end())
    {
        lua_pushboolean(L, 0);
        return 1;
    }

    U7Object* npc = g_objectList[g_NPCData[npc_id]->m_objectID].get();
    U7Object* target = GetObjectFromID(object_id);

    if (!npc || !target)
    {
        lua_pushboolean(L, 0);
        return 1;
    }

    Vector3 npcPos = npc->GetPos();
    Vector3 targetPos = target->GetPos();
    float distance = Vector3Distance(npcPos, targetPos);

    lua_pushboolean(L, distance <= max_distance);
    return 1;
}

// get_npc_position(npc_id) -> x, y, z
static int LuaGetNPCPosition(lua_State *L)
{
    int npc_id = luaL_checkinteger(L, 1);

    U7Object* npc = ResolveScheduleActor(npc_id);
    if (!npc)
    {
        return luaL_error(L, "Invalid NPC ID: %d", npc_id);
    }

    Vector3 pos = npc->GetPos();
    lua_pushnumber(L, pos.x);
    lua_pushnumber(L, pos.y);
    lua_pushnumber(L, pos.z);
    return 3;
}

// find_nearest_object_of_shape(npc_id, shape_id) -> object_id or nil
static int LuaFindNearestObjectOfShape(lua_State *L)
{
    int npc_id = luaL_checkinteger(L, 1);
    int shape_id = luaL_checkinteger(L, 2);

    if (g_NPCData.find(npc_id) == g_NPCData.end())
    {
        lua_pushnil(L);
        return 1;
    }

    U7Object* npc = g_objectList[g_NPCData[npc_id]->m_objectID].get();
    if (!npc)
    {
        lua_pushnil(L);
        return 1;
    }

    Vector3 npcPos = npc->GetPos();
    float minDistance = 999999.0f;
    int nearestObjectId = -1;
    // Workplace props (anvil, bed, counter). Farther than this is another town.
    constexpr int kNearestObjectTiles = 64;

    ForObjectsNear(npcPos.x, npcPos.z, kNearestObjectTiles, [&](U7Object* obj)
    {
        if (obj->m_ObjectType != shape_id)
            return;
        Vector3 objPos = obj->GetPos();
        float distance = Vector3Distance(npcPos, objPos);
        if (distance < minDistance && distance <= (float)kNearestObjectTiles)
        {
            minDistance = distance;
            nearestObjectId = obj->m_ID;
        }
    });

    if (nearestObjectId >= 0)
    {
        lua_pushinteger(L, nearestObjectId);
    }
    else
    {
        lua_pushnil(L);
    }
    return 1;
}

// Build the set of furniture object IDs currently reserved/occupied by other NPCs.
// One pass over ~256 NPCs — never scan the full world object list per candidate.
static std::unordered_set<int> CollectClaimedFurnitureIds(int selfObjectId)
{
    std::unordered_set<int> claimed;
    for (const auto& pair : g_NPCData)
    {
        if (!pair.second)
            continue;
        auto it = g_objectList.find(pair.second->m_objectID);
        if (it == g_objectList.end() || !it->second)
            continue;
        U7Object* other = it->second.get();
        if (other->m_ID == selfObjectId)
            continue;
        if (other->m_furnitureObjectId >= 0)
            claimed.insert(other->m_furnitureObjectId);
        if (other->m_claimedFurnitureId >= 0)
            claimed.insert(other->m_claimedFurnitureId);
    }
    return claimed;
}

// find_nearest_bed(npc_id) -> object_id or nil
// Beds are shapes 696, 1011 in Ultima 7
static int LuaFindNearestBed(lua_State *L)
{
    int npc_id = luaL_checkinteger(L, 1);
    if (npc_id == 356 || npc_id == -356) npc_id = 0;
    if (npc_id < 0 && npc_id > -256) npc_id = -npc_id;

    U7Object* npc = ResolveScheduleActor(npc_id);
    if (!npc)
    {
        lua_pushnil(L);
        return 1;
    }

    // Beds and, in BG, gargoyle futons (Exult Sleep_schedule).
    const int bedShapes[] = {696, 1011, 363, 312};
    // Original sleep schedule searches 25 tiles from the NPC's spot (scheslep.c).
    constexpr float kMaxBedSearchTiles = 25.0f;
    constexpr float kMaxBedSearchTilesSq = kMaxBedSearchTiles * kMaxBedSearchTiles;

    auto isBedShape = [&](int shape) {
        for (int bedShape : bedShapes)
            if (shape == bedShape) return true;
        return false;
    };

    // Already occupying a bed — keep that claim instead of grabbing a second one.
    if (npc->GetFurnitureObjectId() >= 0)
    {
        auto it = g_objectList.find(npc->GetFurnitureObjectId());
        if (it != g_objectList.end() && it->second && isBedShape(it->second->m_ObjectType))
        {
            npc->ClaimFurniture(it->second->m_ID);
            lua_pushinteger(L, it->second->m_ID);
            return 1;
        }
    }

    const std::unordered_set<int> claimed = CollectClaimedFurnitureIds(npc->m_ID);
    Vector3 npcPos = npc->GetPos();
    float minDistanceSq = 1e30f;
    int nearestObjectId = -1;

    // A bed in the NPC's own building beats a nearer one next door. Indoors
    // that is the roof group the NPC stands under; outdoors any bed will do.
    const int npcGroup = g_pathfindingSystem
        ? g_pathfindingSystem->GetRoofGroupAt((int)floorf(npcPos.x), (int)floorf(npcPos.z))
        : -1;
    bool bestInBuilding = false;

    ForObjectsNear(npcPos.x, npcPos.z, (int)kMaxBedSearchTiles, [&](U7Object* obj)
    {
        if (!isBedShape(obj->m_ObjectType))
            return;
        // Covers are bed shapes too (696/1011 frames 3-16); the bed is the one under them.
        if (U7Object::IsBedCover(obj))
            return;
        if (claimed.count(obj->m_ID))
            return;
        Vector3 objPos = obj->GetPos();
        const float dx = objPos.x - npcPos.x;
        const float dz = objPos.z - npcPos.z;
        const float distSq = dx * dx + dz * dz;
        if (distSq > kMaxBedSearchTilesSq)
            return;
        const bool inBuilding = npcGroup >= 0 && g_pathfindingSystem &&
            g_pathfindingSystem->GetRoofGroupAt((int)floorf(objPos.x), (int)floorf(objPos.z)) == npcGroup;
        if (bestInBuilding && !inBuilding)
            return;
        if (inBuilding == bestInBuilding && distSq >= minDistanceSq)
            return;
        bestInBuilding = inBuilding;
        minDistanceSq = distSq;
        nearestObjectId = obj->m_ID;
    });

    if (nearestObjectId >= 0)
    {
        // Soft-claim immediately so a second NPC's find_nearest won't pick the same bed.
        npc->ClaimFurniture(nearestObjectId);
        lua_pushinteger(L, nearestObjectId);
    }
    else
    {
        lua_pushnil(L);
    }
    return 1;
}

// find_nearest_chair(npc_id) -> object_id or nil
// Chairs are shape 873 in Ultima 7
static int LuaFindNearestChair(lua_State *L)
{
    int npc_id = luaL_checkinteger(L, 1);
    if (npc_id == 356 || npc_id == -356) npc_id = 0;
    if (npc_id < 0 && npc_id > -256) npc_id = -npc_id;

    U7Object* npc = ResolveScheduleActor(npc_id);
    if (!npc)
    {
        lua_pushnil(L);
        return 1;
    }

    // Exult Sit / Eat_at_inn: 873 and 292. Keep 897 as an extra BG chair variant.
    const int chairShapes[] = {873, 292, 897};
    // Must be near the NPC (inn/workplace). Without this, Spark's
    // eat_at_inn grabbed a chair in his house (often west of him).
    constexpr float kMaxChairSearchTiles = 40.0f;
    constexpr float kMaxChairSearchTilesSq = kMaxChairSearchTiles * kMaxChairSearchTiles;

    auto isChairShape = [&](int shape) {
        for (int chairShape : chairShapes)
            if (shape == chairShape) return true;
        return false;
    };

    // Already occupying a chair — keep that claim instead of grabbing a second one.
    if (npc->GetFurnitureObjectId() >= 0)
    {
        auto it = g_objectList.find(npc->GetFurnitureObjectId());
        if (it != g_objectList.end() && it->second && isChairShape(it->second->m_ObjectType))
        {
            npc->ClaimFurniture(it->second->m_ID);
            lua_pushinteger(L, it->second->m_ID);
            return 1;
        }
    }

    // One cheap NPC pass, then O(1) claim checks while scanning chairs.
    const std::unordered_set<int> claimed = CollectClaimedFurnitureIds(npc->m_ID);
    Vector3 npcPos = npc->GetPos();
    float minDistanceSq = 1e30f;
    int nearestObjectId = -1;

    ForObjectsNear(npcPos.x, npcPos.z, (int)kMaxChairSearchTiles, [&](U7Object* obj)
    {
        if (!isChairShape(obj->m_ObjectType))
            return;
        if (claimed.count(obj->m_ID))
            return;
        Vector3 objPos = obj->GetPos();
        const float dx = objPos.x - npcPos.x;
        const float dz = objPos.z - npcPos.z;
        const float distSq = dx * dx + dz * dz;
        if (distSq > kMaxChairSearchTilesSq || distSq >= minDistanceSq)
            return;
        minDistanceSq = distSq;
        nearestObjectId = obj->m_ID;
    });

    if (nearestObjectId >= 0)
    {
        // Soft-claim immediately so a second NPC's find_nearest won't pick the same chair.
        npc->ClaimFurniture(nearestObjectId);
        lua_pushinteger(L, nearestObjectId);
    }
    else
    {
        lua_pushnil(L);
    }
    return 1;
}

// find_nearest_shape(npc_id, shape_table) -> object_id or nil
// Generic function to find nearest object matching any shape ID in the table
// shape_table is a Lua table of shape IDs: {696, 1011, ...}
static int LuaFindNearestShape(lua_State *L)
{
    int npc_id = luaL_checkinteger(L, 1);

    // Second argument must be a table
    if (!lua_istable(L, 2))
    {
        luaL_error(L, "find_nearest_shape: second argument must be a table of shape IDs");
        return 0;
    }

    if (g_NPCData.find(npc_id) == g_NPCData.end())
    {
        lua_pushnil(L);
        return 1;
    }

    U7Object* npc = g_objectList[g_NPCData[npc_id]->m_objectID].get();
    if (!npc)
    {
        lua_pushnil(L);
        return 1;
    }

    // Read shape IDs from Lua table into a vector
    std::vector<int> shapeIds;
    lua_pushnil(L);  // First key
    while (lua_next(L, 2) != 0)
    {
        // Key is at -2, value is at -1
        if (lua_isnumber(L, -1))
        {
            shapeIds.push_back(lua_tointeger(L, -1));
        }
        lua_pop(L, 1);  // Remove value, keep key for next iteration
    }

    if (shapeIds.empty())
    {
        lua_pushnil(L);
        return 1;
    }

    Vector3 npcPos = npc->GetPos();
    float minDistance = 999999.0f;
    int nearestObjectId = -1;
    constexpr int kNearestShapeTiles = 64;

    ForObjectsNear(npcPos.x, npcPos.z, kNearestShapeTiles, [&](U7Object* obj)
    {
        bool matchesShape = false;
        for (int shapeId : shapeIds)
        {
            if (obj->m_ObjectType == shapeId)
            {
                matchesShape = true;
                break;
            }
        }

        if (matchesShape)
        {
            Vector3 objPos = obj->GetPos();
            float distance = Vector3Distance(npcPos, objPos);
            if (distance < minDistance && distance <= (float)kNearestShapeTiles)
            {
                minDistance = distance;
                nearestObjectId = obj->m_ID;
            }
        }
    });

    if (nearestObjectId >= 0)
    {
        lua_pushinteger(L, nearestObjectId);
    }
    else
    {
        lua_pushnil(L);
    }
    return 1;
}

// find_random_walkable(npc_id, radius) -> x, y, z or nil
// Exult-style: pick a random offset, then find_spot a free standable tile near it
// (Map_chunk::find_spot radius 4). No A* here — callers pathfind afterward.
static int LuaFindRandomWalkable(lua_State *L)
{
    int npc_id = luaL_checkinteger(L, 1);
    float radius = (float)luaL_checknumber(L, 2);
    if (radius < 1.0f)
        radius = 1.0f;

    U7Object* npc = ResolveScheduleActor(npc_id);
    if (!npc || !g_pathfindingSystem)
    {
        lua_pushnil(L);
        return 1;
    }

    const Vector3 npcPos = npc->GetPos();
    const int curX = (int)floorf(npcPos.x);
    const int curZ = (int)floorf(npcPos.z);
    // Exult Wander uses find_spot(..., 4, ...). Keep a small local search.
    constexpr int kSpotSearchRadius = 3;
    constexpr int kMaxAttempts = 12;
    const float maxDist = radius + (float)kSpotSearchRadius + 0.75f;
    const float maxDistSq = maxDist * maxDist;

    for (int attempt = 0; attempt < kMaxAttempts; ++attempt)
    {
        // Uniform-ish sample in a square of side 2*radius (matches Exult loiter/wander).
        const float offsetX = ((float)rand() / (float)RAND_MAX * 2.0f - 1.0f) * radius;
        const float offsetZ = ((float)rand() / (float)RAND_MAX * 2.0f - 1.0f) * radius;
        const int targetX = (int)floorf(npcPos.x + offsetX);
        const int targetZ = (int)floorf(npcPos.z + offsetZ);

        Vector3 nearPos{ targetX + 0.5f, npcPos.y, targetZ + 0.5f };
        Vector3 stand{};
        if (!g_pathfindingSystem->FindNearestWalkableStand(
                nearPos, npcPos.y, npc, stand, kSpotSearchRadius))
            continue;

        const int sx = (int)floorf(stand.x);
        const int sz = (int)floorf(stand.z);
        // Don't return the tile we're already on.
        if (sx == curX && sz == curZ)
            continue;

        const float dx = stand.x - npcPos.x;
        const float dz = stand.z - npcPos.z;
        if (dx * dx + dz * dz > maxDistSq)
            continue;

        // Double-check with the agent so we don't hand scripts a solid/furniture tile.
        if (!g_pathfindingSystem->IsPositionWalkable(sx, sz, stand.y, npc))
            continue;

        if (g_LuaDebug)
        {
            NPCDebugPrint("find_random_walkable: npc=" + std::to_string(npc_id) +
                " from=(" + std::to_string(curX) + "," + std::to_string(curZ) + ")" +
                " to=(" + std::to_string(sx) + "," + std::to_string(sz) + ")" +
                " radius=" + std::to_string(radius));
        }

        lua_pushnumber(L, stand.x);
        lua_pushnumber(L, stand.y);
        lua_pushnumber(L, stand.z);
        return 3;
    }

    lua_pushnil(L);
    return 1;
}

// get_current_animation(npc_id) -> frameX, frameY
static int LuaGetCurrentAnimation(lua_State *L)
{
    int npc_id = luaL_checkinteger(L, 1);

    if (g_NPCData.find(npc_id) == g_NPCData.end())
    {
        lua_pushinteger(L, 0);
        lua_pushinteger(L, 0);
        return 2;
    }

    U7Object* npc = g_objectList[g_NPCData[npc_id]->m_objectID].get();
    if (!npc)
    {
        lua_pushinteger(L, 0);
        lua_pushinteger(L, 0);
        return 2;
    }

    lua_pushinteger(L, npc->m_currentFrameX);
    lua_pushinteger(L, npc->m_currentFrameY);
    return 2;
}


// is_sleeping(npc_id) -> boolean — Exult sleep frames 13 / 29
static int LuaIsSleeping(lua_State *L)
{
    int npc_id = luaL_checkinteger(L, 1);
    if (npc_id == 356 || npc_id == -356) npc_id = 0;
    if (npc_id < 0 && npc_id > -256) npc_id = -npc_id;

    U7Object* npc = ResolveScheduleActor(npc_id);
    lua_pushboolean(L, npc && npc->IsSleepingPose());
    return 1;
}

// is_sitting(npc_id) -> boolean — Exult sit frames 10 / 26
static int LuaIsSitting(lua_State *L)
{
    int npc_id = luaL_checkinteger(L, 1);
    if (npc_id == 356 || npc_id == -356) npc_id = 0;
    if (npc_id < 0 && npc_id > -256) npc_id = -npc_id;

    U7Object* npc = ResolveScheduleActor(npc_id);
    lua_pushboolean(L, npc && npc->IsSittingPose());
    return 1;
}

// find_nearby_npcs(npc_id, distance [, activity]) -> {npc_id, ...}
// Exult Waiter_schedule::find_customer style: NPCs within Chebyshev dist on same floor.
// If activity is provided (>= 0), only include NPCs whose current schedule activity matches.
static int LuaFindNearbyNpcs(lua_State *L)
{
    int npc_id = luaL_checkinteger(L, 1);
    int distance = (int)luaL_checkinteger(L, 2);
    const bool filterActivity = (lua_gettop(L) >= 3 && lua_isnumber(L, 3));
    const int activity = filterActivity ? (int)lua_tointeger(L, 3) : -1;

    lua_newtable(L);
    int tableIndex = 1;

    if (g_NPCData.find(npc_id) == g_NPCData.end() || !g_NPCData[npc_id])
        return 1;

    U7Object* refNpc = GetObjectFromID(g_NPCData[npc_id]->m_objectID);
    if (!refNpc)
        return 1;

    const Vector3 refPos = refNpc->GetPos();
    const int refFloor = (int)refPos.y / 5;

    for (const auto& pair : g_NPCData)
    {
        const int otherId = pair.first;
        NPCData* data = pair.second.get();
        if (!data || otherId == npc_id)
            continue;
        if (filterActivity && data->m_currentActivity != activity)
            continue;

        U7Object* other = GetObjectFromID(data->m_objectID);
        if (!other || other->m_isContained)
            continue;

        const Vector3 otherPos = other->GetPos();
        if ((int)otherPos.y / 5 != refFloor)
            continue;

        const int dx = (int)std::abs(otherPos.x - refPos.x);
        const int dz = (int)std::abs(otherPos.z - refPos.z);
        const int dist = (dx > dz) ? dx : dz;
        if (dist > distance)
            continue;

        lua_pushinteger(L, otherId);
        lua_rawseti(L, -2, tableIndex++);
    }

    return 1;
}

// get_object_dimensions(object_id) -> width, height, depth (world units) or nil
static int LuaGetObjectDimensions(lua_State *L)
{
    int object_id = (int)luaL_checkinteger(L, 1);
    U7Object* obj = GetObjectFromID(object_id);
    if (!obj || !obj->m_objectData)
    {
        lua_pushnil(L);
        return 1;
    }

    lua_pushnumber(L, obj->m_objectData->m_width);
    lua_pushnumber(L, obj->m_objectData->m_height);
    lua_pushnumber(L, obj->m_objectData->m_depth);
    return 3;
}


// find_approach_spot(npc_id, object_id [, ring]) -> x, y, z or nil
// Walkable stand tile just OUTSIDE the object's footprint so workers don't
// path onto flour bags, customers, tables, etc. ring = max chebyshev distance
// outside the footprint to search (default 2).
static int LuaFindApproachSpot(lua_State *L)
{
	int npc_id = (int)luaL_checkinteger(L, 1);
	int object_id = (int)luaL_checkinteger(L, 2);
	int ring = (int)luaL_optinteger(L, 3, 2);
	if (ring < 1)
		ring = 1;
	if (ring > 4)
		ring = 4;

	U7Object* npc = ResolveScheduleActor(npc_id);
	if (!npc || !g_pathfindingSystem)
	{
		lua_pushnil(L);
		return 1;
	}

	U7Object* target = GetObjectFromID(object_id);
	if (!npc || !target || !target->m_objectData)
	{
		lua_pushnil(L);
		return 1;
	}

	const float w = std::max(1.0f, target->m_objectData->m_width);
	const float d = std::max(1.0f, target->m_objectData->m_depth);
	// U7 SE-origin footprint: [pos.x-(w-1), pos.x] × [pos.z-(d-1), pos.z]
	const int minX = (int)floorf(target->m_Pos.x - (w - 1.0f));
	const int maxX = (int)floorf(target->m_Pos.x);
	const int minZ = (int)floorf(target->m_Pos.z - (d - 1.0f));
	const int maxZ = (int)floorf(target->m_Pos.z);

	auto distToFootprint = [&](int tx, int tz) -> int {
		int dx = 0;
		if (tx < minX)
			dx = minX - tx;
		else if (tx > maxX)
			dx = tx - maxX;
		int dz = 0;
		if (tz < minZ)
			dz = minZ - tz;
		else if (tz > maxZ)
			dz = tz - maxZ;
		return std::max(dx, dz);
	};

	const Vector3 npcPos = npc->GetPos();
	const float preferY = npcPos.y;
	bool found = false;
	Vector3 bestStand{};

	auto standAtTile = [&](int tx, int tz, Vector3& outStand) -> bool {
		if (!g_pathfindingSystem->IsPositionWalkable(tx, tz, preferY, npc))
			return false;
		float y = preferY;
		auto heights = g_pathfindingSystem->GetWalkableSurfaceHeights(tx, tz);
		if (!heights.empty())
		{
			y = heights[0];
			float bestD = fabsf(y - preferY);
			for (float h : heights)
			{
				const float dd = fabsf(h - preferY);
				if (dd < bestD)
				{
					bestD = dd;
					y = h;
				}
			}
		}
		outStand = Vector3{tx + 0.5f, y, tz + 0.5f};
		return true;
	};

	// Stand on the object's side of any wall: tiles in the object's building
	// (or outdoors, for an outdoor object) beat closer tiles across a wall.
	const int targetGroup = g_pathfindingSystem->GetRoofGroupAt(maxX, maxZ);

	// Prefer the innermost ring outside the footprint; within a ring, the
	// object's building, then closest to NPC.
	for (int r = 1; r <= ring; ++r)
	{
		bool ringFound = false;
		bool ringBestSameGroup = false;
		Vector3 ringBest{};
		float ringBestDistSq = 1e30f;
		for (int tz = minZ - r; tz <= maxZ + r; ++tz)
		{
			for (int tx = minX - r; tx <= maxX + r; ++tx)
			{
				if (distToFootprint(tx, tz) != r)
					continue;
				Vector3 stand{};
				if (!standAtTile(tx, tz, stand))
					continue;
				const float dx = stand.x - npcPos.x;
				const float dz = stand.z - npcPos.z;
				const float distSq = dx * dx + dz * dz;
				const bool sameGroup = (g_pathfindingSystem->GetRoofGroupAt(tx, tz) == targetGroup);
				if (ringFound && ringBestSameGroup && !sameGroup)
					continue;
				if (!ringFound || (sameGroup && !ringBestSameGroup) || distSq < ringBestDistSq)
				{
					ringFound = true;
					ringBestSameGroup = sameGroup;
					ringBest = stand;
					ringBestDistSq = distSq;
				}
			}
		}
		if (ringFound)
		{
			found = true;
			bestStand = ringBest;
			break;
		}
	}

	if (!found)
	{
		lua_pushnil(L);
		return 1;
	}

	if (g_LuaDebug)
	{
		NPCDebugPrint("find_approach_spot: npc=" + std::to_string(npc_id) +
			" obj=" + std::to_string(object_id) +
			" stand=(" + std::to_string(bestStand.x) + "," +
			std::to_string(bestStand.y) + "," + std::to_string(bestStand.z) + ")");
	}

	lua_pushnumber(L, bestStand.x);
	lua_pushnumber(L, bestStand.y);
	lua_pushnumber(L, bestStand.z);
	return 3;
}

// request_pathfind(npc_id, x, y, z) -> request_id
// Step 1: Submit pathfinding request, returns ID for tracking
static int LuaRequestPathfind(lua_State *L)
{
    int npc_id = luaL_checkinteger(L, 1);
    float x = (float)luaL_checknumber(L, 2);
    float y = (float)luaL_checknumber(L, 3);
    float z = (float)luaL_checknumber(L, 4);

    U7Object* npc = ResolveScheduleActor(npc_id);
    if (!npc)
    {
        lua_pushinteger(L, 0);  // Return 0 if NPC doesn't exist
        return 1;
    }

    // NPCs: queue the walk; it is planned on the main thread within a per-frame
    // budget and is_path_ready(request_id) turns true when it has been applied.
    if (npc->UsesNpcPathMovement() && g_mainState)
    {
        const int requestId = g_mainState->EnqueueNpcPathRequest(npc, Vector3{ x, y, z },
            /*activity=*/true, /*continuation=*/false);
        lua_pushinteger(L, requestId);
        return 1;
    }

    // Avatar / party in scripted scenes: plan now (flat tile A*).
    npc->m_isMoving = false;
    npc->PathfindToDest({x, y, z}, /*allowHierarchical=*/false);
    lua_pushinteger(L, 0);
    return 1;
}

// is_path_ready(request_id) -> bool
// Step 2: Check if async pathfinding request is complete (consumes the result)
static int LuaIsPathReady(lua_State *L)
{
    const int requestId = (int)luaL_optinteger(L, 1, 0);
    const bool ready = (requestId == 0) || !g_mainState ||
        g_mainState->IsNpcPathRequestDone(requestId);
    lua_pushboolean(L, ready);
    return 1;
}

// start_following_path(npc_id, request_id)
// Step 3: Start following the computed path (path must be ready first)
static int LuaStartFollowingPath(lua_State *L)
{
    int npc_id = luaL_checkinteger(L, 1);
    int request_id = luaL_optinteger(L, 2, 0);  // Optional request ID for logging

    U7Object* npc = ResolveScheduleActor(npc_id);
    if (!npc)
    {
        return 0;
    }

    if (!npc->m_pathWaypoints.empty())
    {
        // Ensure the current waypoint index is valid. PathfindToDest normally sets
        // m_currentWaypointIndex (1 if there is an initial current-tile entry).
        int idx = npc->m_currentWaypointIndex;
        if (idx < 0 || idx >= static_cast<int>(npc->m_pathWaypoints.size()))
        {
            // Recover to a safe default (prefer 1 if path length > 1, else 0).
            idx = (npc->m_pathWaypoints.size() > 1) ? 1 : 0;
            npc->m_currentWaypointIndex = idx;
        }

        // Use the validated index (not hardcoded 0)
        npc->SetDest(npc->m_pathWaypoints[idx]);
        npc->m_isMoving = true;
    }
    else
    {
        NPCDebugPrint("Lua: NPC " + std::to_string(npc_id) + " (request " + std::to_string(request_id) +
            ") has NO waypoints to follow! m_pathfindingPending=" +
            std::to_string(npc->m_pathfindingPending));
    }

    return 0;
}

// is_npc_moving(npc_id) -> bool
static int LuaIsNPCMoving(lua_State *L)
{
    int npc_id = luaL_checkinteger(L, 1);

    U7Object* npc = ResolveScheduleActor(npc_id);
    if (!npc)
    {
        lua_pushboolean(L, false);
        return 1;
    }

    lua_pushboolean(L, npc->m_isMoving);
    return 1;
}

// 0x0086 | is_path_complete
// Returns true if NPC has completed its path (no more waypoints)
static int LuaWaitMoveEnd(lua_State *L)
{
    int npc_id = luaL_checkinteger(L, 1);

    U7Object* npc = ResolveScheduleActor(npc_id);
    if (!npc)
    {
        lua_pushboolean(L, true);  // NPC doesn't exist, consider path complete
        return 1;
    }

    // Path is complete when no waypoints are left and no leg is being planned
    // (long walks pause briefly between legs with no waypoints).
    bool path_complete = npc->m_pathWaypoints.empty() && !npc->m_pathfindingPending;
    lua_pushboolean(L, path_complete);
    return 1;
}

// get_current_hour() -> hour (0-23)
static int LuaGetCurrentHour(lua_State *L)
{
    lua_pushinteger(L, g_hour);
    return 1;
}

// get_current_minute() -> minute (0-59)
static int LuaGetCurrentMinute(lua_State *L)
{
    lua_pushinteger(L, g_minute);
    return 1;
}

static int LuaSetNPCOverrideFrame(lua_State *L)
{
    int npc_id = luaL_checkinteger(L, 1);
    int npc_frame = luaL_checkinteger(L, 2);
    if (npc_id == 356 || npc_id == -356) npc_id = 0;
    if (npc_id < 0 && npc_id > -256) npc_id = -npc_id;

    if (g_NPCData.find(npc_id) == g_NPCData.end() || !g_NPCData[npc_id])
        return 0;

    U7Object* npc = g_objectList[g_NPCData[npc_id]->m_objectID].get();
    if (!npc)
        return 0;

    // Map semantic sit/sleep requests to a facing-appropriate Exult frame
    // if the caller passed the "other facing" number (scripts often hardcode 26/29).
    if (npc_frame == 10 || npc_frame == 26)
        npc_frame = npc->GetSitFrameForFacing();
    else if (npc_frame == 13 || npc_frame == 29)
        npc_frame = npc->GetSleepFrameForFacing();

    // Prefer a frame that actually has art; fall back within the pose pair.
    if (npc->m_ObjectType >= 0 && npc->m_ObjectType < 1024)
    {
        if (g_shapeTable[npc->m_ObjectType][npc_frame].m_texture == nullptr)
        {
            if (npc_frame == 26) npc_frame = 10;
            else if (npc_frame == 10) npc_frame = 26;
            else if (npc_frame == 29) npc_frame = 13;
            else if (npc_frame == 13) npc_frame = 29;
        }
    }

    npc->SetOverrideFrame(npc_frame);
    return 0;
}

static int LuaClearNPCOverrideFrame(lua_State *L)
{
    int npc_id = luaL_checkinteger(L, 1);

    U7Object* npc = g_objectList[g_NPCData[npc_id]->m_objectID].get();
    if (!npc)
    {
        return 1;
    }

    npc->ClearOverrideFrame();

    return 1;
}

static const MonsterData* MonsterDataForShape(int shape)
{
    for (const MonsterData& md : g_monsterData)
    {
        if (static_cast<int>(md.m_shape) == shape)
            return &md;
    }
    return nullptr;
}

// Exult Actor::is_sentient: monster intelligence >= 6.
// Shapes with no MONSTERS.DAT row use the default intelligence of 10.
static int LuaIsSentient(lua_State* L)
{
    const int id = static_cast<int>(luaL_checkinteger(L, 1));
    U7Object* actor = ResolveScheduleActor(id);
    if (!actor)
    {
        lua_pushboolean(L, 0);
        return 1;
    }

    const MonsterData* md = MonsterDataForShape(actor->m_ObjectType);
    const int intel = md ? static_cast<int>(md->m_intelligence) : 10;
    lua_pushboolean(L, intel >= 6 ? 1 : 0);
    return 1;
}

// Exult Actor::can_speak: no monster row, or the row does not set cant_yell.
static int LuaCanSpeak(lua_State* L)
{
    const int id = static_cast<int>(luaL_checkinteger(L, 1));
    U7Object* actor = ResolveScheduleActor(id);
    if (!actor)
    {
        lua_pushboolean(L, 0);
        return 1;
    }

    const MonsterData* md = MonsterDataForShape(actor->m_ObjectType);
    lua_pushboolean(L, (!md || !md->m_cantYell) ? 1 : 0);
    return 1;
}

// Exult street maintenance: NPC must be on the enlarged screen before pathing.
static int LuaActorOnEnlargedScreen(lua_State* L)
{
    const int id = static_cast<int>(luaL_checkinteger(L, 1));
    U7Object* actor = ResolveScheduleActor(id);
    if (!actor)
    {
        lua_pushboolean(L, 0);
        return 1;
    }

    lua_pushboolean(L, IsWorldPointOnEnlargedScreen(actor->m_Pos.x, actor->m_Pos.z) ? 1 : 0);
    return 1;
}

// Wall-clock seconds (raylib GetTime). Schedule cooldowns use this, not the game hour.
static int LuaGetTicks(lua_State* L)
{
    lua_pushnumber(L, GetTime());
    return 1;
}

// same_building(x1, z1, x2, z2) -> bool
// True when both tiles are under the same roof group (one building), or both
// are under open sky. Activities use it to keep wandering NPCs out of other
// people's houses.
static int LuaSameBuilding(lua_State* L)
{
    const int x1 = (int)floor(luaL_checknumber(L, 1));
    const int z1 = (int)floor(luaL_checknumber(L, 2));
    const int x2 = (int)floor(luaL_checknumber(L, 3));
    const int z2 = (int)floor(luaL_checknumber(L, 4));
    const bool same = !g_pathfindingSystem || g_pathfindingSystem->SameBuilding(x1, z1, x2, z2);
    lua_pushboolean(L, same ? 1 : 0);
    return 1;
}

// Schedule-budget path test. Does not move the actor or clear a sit pose.
// True when already beside the spot, or FindFastPath reaches it.
static int LuaCanReach(lua_State* L)
{
    const int id = static_cast<int>(luaL_checkinteger(L, 1));
    const float x = static_cast<float>(luaL_checknumber(L, 2));
    const float y = static_cast<float>(luaL_checknumber(L, 3));
    const float z = static_cast<float>(luaL_checknumber(L, 4));

    U7Object* npc = ResolveScheduleActor(id);
    if (!npc || !g_pathfindingSystem)
    {
        lua_pushboolean(L, 0);
        return 1;
    }

    const float dx = npc->m_Pos.x - x;
    const float dz = npc->m_Pos.z - z;
    if (dx * dx + dz * dz <= 1.5f * 1.5f)
    {
        lua_pushboolean(L, 1);
        return 1;
    }

    // Same planner the walk would use. A walk that needs more than one leg
    // counts as reachable only if it got all the way there.
    bool partial = false;
    const std::vector<Vector3> path = g_pathfindingSystem->FindNpcPath(
        npc->GetPos(), Vector3{ x, y, z }, npc, partial);
    lua_pushboolean(L, (path.empty() || partial) ? 0 : 1);
    return 1;
}

void RegisterAllLuaFunctions()
{
    cout << "Registering Lua functions\n";

    // Clear NPC debug log file at startup
    {
        std::ofstream debugLog("npcdebug.log", std::ios::trunc);
        if (debugLog.is_open())
        {
            debugLog << "=== New Session Started ===" << std::endl;
            debugLog.close();
        }
    }

    // Wait/timing functions
    g_ScriptingSystem->RegisterScriptFunction("wait", LuaWait);
    g_ScriptingSystem->RegisterScriptFunction("npc_wait", LuaNPCWait);

    // These functions handle the conversation system.
    g_ScriptingSystem->RegisterScriptFunction("switch_talk_to", LuaSwitchTalkTo);
    g_ScriptingSystem->RegisterScriptFunction("second_speaker", LuaSecondSpeaker);
    g_ScriptingSystem->RegisterScriptFunction("hide_npc", LuaHideNPC);
    g_ScriptingSystem->RegisterScriptFunction("add_dialogue", LuaAddDialogue);
    g_ScriptingSystem->RegisterScriptFunction("add_answer", LuaAddAnswers);
    g_ScriptingSystem->RegisterScriptFunction("start_conversation", LuaStartConversation);
    g_ScriptingSystem->RegisterScriptFunction("end_conversation", LuaEndConversation);
    g_ScriptingSystem->RegisterScriptFunction("abort", LuaAbort);

    g_ScriptingSystem->RegisterScriptFunction("remove_answer", LuaRemoveAnswers);
    g_ScriptingSystem->RegisterScriptFunction("save_answers", LuaSaveAnswers);
    g_ScriptingSystem->RegisterScriptFunction("restore_answers", LuaRestoreAnswers);
    g_ScriptingSystem->RegisterScriptFunction("get_answer", LuaGetAnswer);
    g_ScriptingSystem->RegisterScriptFunction("cmps", LuaCmps);
    g_ScriptingSystem->RegisterScriptFunction("clear_answers", LuaClearAnswers);
    g_ScriptingSystem->RegisterScriptFunction("get_purchase_option", LuaGetPurchaseOption);
    g_ScriptingSystem->RegisterScriptFunction("purchase_object", LuaPurchaseObject);
    g_ScriptingSystem->RegisterScriptFunction("is_conversation_running", LuaIsConversationRunning);

    // These are general utility functions.
    g_ScriptingSystem->RegisterScriptFunction("ask_yes_no", LuaAskYesNo);
    g_ScriptingSystem->RegisterScriptFunction("select_option", LuaAskYesNo); // Alias for ask_yes_no() with no parameter
    g_ScriptingSystem->RegisterScriptFunction("ask_answer", LuaAskAnswer);
    g_ScriptingSystem->RegisterScriptFunction("ask_multiple_choice", LuaAskMultipleChoice);
    g_ScriptingSystem->RegisterScriptFunction("ask_number", LuaAskNumber);
    g_ScriptingSystem->RegisterScriptFunction("object_select_modal", LuaObjectSelectModal);
    g_ScriptingSystem->RegisterScriptFunction("random", LuaRandom);
    g_ScriptingSystem->RegisterScriptFunction("random2", LuaRandom); // Alias for random()
    g_ScriptingSystem->RegisterScriptFunction("find_nearby", LuaFindNearby);
    g_ScriptingSystem->RegisterScriptFunction("is_object_in_npc_inventory", LuaIsObjectInNPCInventory);
    g_ScriptingSystem->RegisterScriptFunction("is_object_in_party_inventory", LuaIsObjectInPartyInventory);
    g_ScriptingSystem->RegisterScriptFunction("is_object_in_container", LuaIsObjectInContainer);
    g_ScriptingSystem->RegisterScriptFunction("has_object_of_type", LuaHasObjectOfType);
    g_ScriptingSystem->RegisterScriptFunction("add_object_to_container", LuaAddObjectToContainer);
    g_ScriptingSystem->RegisterScriptFunction("add_object_to_npc_inventory", LuaAddObjectToNPCInventory);

    // These functions are used to manipulate the game world.
    g_ScriptingSystem->RegisterScriptFunction("get_object_shape", LuaGetObjectShape);
    g_ScriptingSystem->RegisterScriptFunction("set_object_shape", LuaSetObjectShape);
    g_ScriptingSystem->RegisterScriptFunction("get_object_frame", LuaGetObjectFrame);
    g_ScriptingSystem->RegisterScriptFunction("set_object_frame", LuaSetObjectFrame);
    g_ScriptingSystem->RegisterScriptFunction("get_object_quality", LuaGetObjectQuality);
    g_ScriptingSystem->RegisterScriptFunction("set_object_quality", LuaSetObjectQuality);
    g_ScriptingSystem->RegisterScriptFunction("get_object_position", LuaGetObjectPosition);
    g_ScriptingSystem->RegisterScriptFunction("set_object_position", LuaSetObjectPosition);
    g_ScriptingSystem->RegisterScriptFunction("teleport_party", LuaTeleportParty);
    // NOTE: find_nearby_objects removed - not needed for single door implementation
    g_ScriptingSystem->RegisterScriptFunction("get_npc_property", LuaGetNPCProperty);
    g_ScriptingSystem->RegisterScriptFunction("set_npc_property", LuaSetNPCProperty);
    g_ScriptingSystem->RegisterScriptFunction("add_npc_experience", LuaAddNPCExperience);

    // These functions are used to manipulate the party.
    g_ScriptingSystem->RegisterScriptFunction("get_party_member", LuaGetPartyMember);
    g_ScriptingSystem->RegisterScriptFunction("get_party_members", LuaGetPartyMemberNames);
    g_ScriptingSystem->RegisterScriptFunction("npc_id_in_party", LuaNPCIDInParty);
    g_ScriptingSystem->RegisterScriptFunction("npc_name_in_party", LuaNPCNameInParty);
    g_ScriptingSystem->RegisterScriptFunction("add_to_party", LuaAddToParty);
    g_ScriptingSystem->RegisterScriptFunction("remove_from_party", LuaRemoveFromParty);
    g_ScriptingSystem->RegisterScriptFunction("get_npc_name", LuaGetNPCNameFromId);
    g_ScriptingSystem->RegisterScriptFunction("get_npc_id_from_name", LuaGetNPCIdFromName);
    g_ScriptingSystem->RegisterScriptFunction("select_party_member_by_name", LuaSelectPartyMemberByName); //  Used in dialogue, presents a list of party members and allows user to click on one to select it
    g_ScriptingSystem->RegisterScriptFunction("get_party_gold", LuaGetPartyGold);
    g_ScriptingSystem->RegisterScriptFunction("remove_party_gold", LuaRemovePartyGold);
    g_ScriptingSystem->RegisterScriptFunction("get_npc_training_points", LuaGetNPCTrainingPoints);
    g_ScriptingSystem->RegisterScriptFunction("get_training_level", LuaGetNPCTrainingLevel);
    g_ScriptingSystem->RegisterScriptFunction("set_training_level", LuaSetTrainingLevel);
    g_ScriptingSystem->RegisterScriptFunction("increase_npc_combat_level", LuaIncreaseNPCCombatLevel);

    // These functions are used to get information about the Avatar/player.
    g_ScriptingSystem->RegisterScriptFunction("get_player_name", LuaGetPlayerName);
    g_ScriptingSystem->RegisterScriptFunction("is_player_female", LuaIsAvatarFemale);
    g_ScriptingSystem->RegisterScriptFunction("get_lord_or_lady", LuaGetLordOrLady);
    g_ScriptingSystem->RegisterScriptFunction("get_him_or_her", LuaGetHimOrHer);

    // These functions are used to get information about the world and objects.
    g_ScriptingSystem->RegisterScriptFunction("get_time_hour", LuaGetTimeHour);
    g_ScriptingSystem->RegisterScriptFunction("get_time_minute", LuaGetTimeMinute);
    g_ScriptingSystem->RegisterScriptFunction("get_schedule_time", LuaGetScheduleTime);
    g_ScriptingSystem->RegisterScriptFunction("open_book", LuaOpenBook);
    g_ScriptingSystem->RegisterScriptFunction("display_sign", LuaDisplaySign);
    g_ScriptingSystem->RegisterScriptFunction("bark", LuaBark);
    g_ScriptingSystem->RegisterScriptFunction("play_music", LuaPlayMusic);

    // These functions manipulate NPCs.
    g_ScriptingSystem->RegisterScriptFunction("set_npc_pos", LuaSetNPCPos);
    g_ScriptingSystem->RegisterScriptFunction("set_npc_dest", LuaSetNPCDest);



    // These are new functions designed to be called by Lua scripts.
    g_ScriptingSystem->RegisterScriptFunction("get_flag", LuaGetFlag);
    g_ScriptingSystem->RegisterScriptFunction("set_flag", LuaSetFlag);
    g_ScriptingSystem->RegisterScriptFunction("arm_seance", LuaArmSeance);
    g_ScriptingSystem->RegisterScriptFunction("end_seance", LuaEndSeance);
    g_ScriptingSystem->RegisterScriptFunction("is_int_in_array", LuaIsIntInArray);
    g_ScriptingSystem->RegisterScriptFunction("is_string_in_array", LuaIsStringInArray);

    g_ScriptingSystem->RegisterScriptFunction("get_schedule", LuaGetSchedule);
    g_ScriptingSystem->RegisterScriptFunction("get_schedule_type", LuaGetScheduleType);

    g_ScriptingSystem->RegisterScriptFunction("debug_print", LuaDebugPrint);
    g_ScriptingSystem->RegisterScriptFunction("console_log", LuaConsoleLog);

    g_ScriptingSystem->RegisterScriptFunction("is_player_wearing_fellowship_medallion", LuaIsPlayerWearingMedallion);

    //g_ScriptingSystem->RegisterScriptFunction( "wait", LuaWait);

    g_ScriptingSystem->RegisterScriptFunction( "bark_npc", LuaBarkNPC);

    g_ScriptingSystem->RegisterScriptFunction( "block_input", LuaBlockInput);
    g_ScriptingSystem->RegisterScriptFunction( "resume_input", LuaResumeInput);
    g_ScriptingSystem->RegisterScriptFunction( "start_cutscene", LuaStartCutscene);
    g_ScriptingSystem->RegisterScriptFunction( "auto_eat_on_rest", LuaAutoEatOnRest);
    g_ScriptingSystem->RegisterScriptFunction( "advance_time", LuaAdvanceTime);

    g_ScriptingSystem->RegisterScriptFunction( "set_pause", LuaSetPause);

    g_ScriptingSystem->RegisterScriptFunction( "fade_out", LuaFadeOut);
    g_ScriptingSystem->RegisterScriptFunction( "fade_in", LuaFadeIn);

    g_ScriptingSystem->RegisterScriptFunction( "spawn_object", LuaSpawnObject);
    g_ScriptingSystem->RegisterScriptFunction( "destroy_object", LuaDestroyObject);
    g_ScriptingSystem->RegisterScriptFunction( "destroy_object_silent", LuaDestroyObjectSilent);
    g_ScriptingSystem->RegisterScriptFunction( "consume_object", LuaConsumeObject);

    g_ScriptingSystem->RegisterScriptFunction( "set_camera_destination_angle", LuaSetCameraDestinationAngle);
    g_ScriptingSystem->RegisterScriptFunction( "jump_camera_angle", LuaJumpCameraAngle);
    g_ScriptingSystem->RegisterScriptFunction( "camera_fly_to", LuaCameraFlyTo);
    g_ScriptingSystem->RegisterScriptFunction( "camera_orbit", LuaCameraOrbit);
    g_ScriptingSystem->RegisterScriptFunction( "camera_follow_npc", LuaCameraFollowNpc);
    g_ScriptingSystem->RegisterScriptFunction( "set_time_of_day", LuaSetTimeOfDay);
    g_ScriptingSystem->RegisterScriptFunction( "set_off_firework", LuaSetOffFirework);
    g_ScriptingSystem->RegisterScriptFunction( "tour_spawn_monster", LuaTourSpawnMonster);
    g_ScriptingSystem->RegisterScriptFunction( "tour_fight", LuaTourFight);
    g_ScriptingSystem->RegisterScriptFunction( "tour_light_all", LuaTourLightAll);
    g_ScriptingSystem->RegisterScriptFunction( "tour_fight_original", LuaTourFightOriginal);
    g_ScriptingSystem->RegisterScriptFunction( "tour_stop_fight", LuaTourStopFight);
    g_ScriptingSystem->RegisterScriptFunction( "tour_first_person", LuaTourFirstPerson);
    g_ScriptingSystem->RegisterScriptFunction( "tour_first_person_look", LuaTourFirstPersonLook);
    g_ScriptingSystem->RegisterScriptFunction( "tour_shooting_star", LuaTourShootingStar);
    g_ScriptingSystem->RegisterScriptFunction( "tour_enemies_left", LuaTourEnemiesLeft);
    g_ScriptingSystem->RegisterScriptFunction( "tour_spells_left", LuaTourSpellsLeft);
    g_ScriptingSystem->RegisterScriptFunction( "tour_load_voice", LuaTourLoadVoice);
    g_ScriptingSystem->RegisterScriptFunction( "tour_play_voice", LuaTourPlayVoice);
    g_ScriptingSystem->RegisterScriptFunction( "tour_music", LuaTourMusic);
    g_ScriptingSystem->RegisterScriptFunction( "tour_cast", LuaTourCast);
    g_ScriptingSystem->RegisterScriptFunction( "tour_pointer", LuaTourPointer);
    g_ScriptingSystem->RegisterScriptFunction( "tour_point_at", LuaTourPointAt);
    g_ScriptingSystem->RegisterScriptFunction( "tour_click", LuaTourClick);
    g_ScriptingSystem->RegisterScriptFunction( "tour_end_talk", LuaTourEndTalk);
    g_ScriptingSystem->RegisterScriptFunction( "tour_set_flag", LuaTourSetFlag);
    g_ScriptingSystem->RegisterScriptFunction( "tour_open_pack", LuaTourOpenPack);
    g_ScriptingSystem->RegisterScriptFunction( "tour_close_pack", LuaTourClosePack);
    g_ScriptingSystem->RegisterScriptFunction( "tour_load_title", LuaTourLoadTitle);
    g_ScriptingSystem->RegisterScriptFunction( "tour_show_title", LuaTourShowTitle);
    g_ScriptingSystem->RegisterScriptFunction( "tour_hide_title", LuaTourHideTitle);
    g_ScriptingSystem->RegisterScriptFunction( "open_roof", LuaOpenRoof);
    g_ScriptingSystem->RegisterScriptFunction( "close_roof", LuaCloseRoof);
    g_ScriptingSystem->RegisterScriptFunction( "close_all_roofs", LuaCloseAllRoofs);
    g_ScriptingSystem->RegisterScriptFunction( "camera_fly_path", LuaCameraFlyPath);
    g_ScriptingSystem->RegisterScriptFunction( "open_all_roofs", LuaOpenAllRoofs);
    g_ScriptingSystem->RegisterScriptFunction( "clear_barks", LuaClearBarks);
    g_ScriptingSystem->RegisterScriptFunction( "show_ui_elements", LuaShowUIElements);
    g_ScriptingSystem->RegisterScriptFunction( "hide_ui_elements", LuaHideUIElements);

    g_ScriptingSystem->RegisterScriptFunction( "start_npc_schedule", LuaStartNPCSchedule);
    g_ScriptingSystem->RegisterScriptFunction( "stop_npc_schedule", LuaStopNPCSchedule);

    g_ScriptingSystem->RegisterScriptFunction( "npc_frame", LuaSetNPCFrame);
    g_ScriptingSystem->RegisterScriptFunction( "set_model_animation_frame", LuaSetModelAnimationFrame);
    g_ScriptingSystem->RegisterScriptFunction( "play_model_animation", LuaPlayModelAnimation);
    g_ScriptingSystem->RegisterScriptFunction( "release_model_animation", LuaReleaseModelAnimation);
    g_ScriptingSystem->RegisterScriptFunction( "is_model_animation_playing", LuaIsModelAnimationPlaying);
    g_ScriptingSystem->RegisterScriptFunction( "animate_object", LuaAnimateObject);

    g_ScriptingSystem->RegisterScriptFunction( "set_object_visibility", LuaSetObjectVisibility);
    g_ScriptingSystem->RegisterScriptFunction( "set_npc_visibility", LuaSetNPCVisibility);

    // Exult Intrinsics - HIGH PRIORITY
    g_ScriptingSystem->RegisterScriptFunction( "find_nearest", LuaFindNearest);
    g_ScriptingSystem->RegisterScriptFunction( "find_object", LuaFindObject);
    g_ScriptingSystem->RegisterScriptFunction( "add_spell", LuaAddSpell);
    g_ScriptingSystem->RegisterScriptFunction( "get_container_objects", LuaGetContainerObjects);
    g_ScriptingSystem->RegisterScriptFunction( "get_cont_items", LuaGetContainerObjects); // Exult name
    g_ScriptingSystem->RegisterScriptFunction( "get_distance", LuaGetDistanceBetween);
    g_ScriptingSystem->RegisterScriptFunction( "find_direction", LuaFindDirectionBetween);
    g_ScriptingSystem->RegisterScriptFunction( "find_screen_direction", LuaFindScreenDirection);
    g_ScriptingSystem->RegisterScriptFunction( "direction_from", LuaDirectionFrom);
    g_ScriptingSystem->RegisterScriptFunction( "count_objects", LuaCountObjects);
    g_ScriptingSystem->RegisterScriptFunction( "find_nearby_avatar", LuaFindNearbyAvatar);
    g_ScriptingSystem->RegisterScriptFunction( "get_item_quantity", LuaGetItemQuantity);
    g_ScriptingSystem->RegisterScriptFunction( "set_item_quantity", LuaSetItemQuantity);
    g_ScriptingSystem->RegisterScriptFunction( "remove_party_items", LuaRemovePartyItems);
    g_ScriptingSystem->RegisterScriptFunction( "add_party_items", LuaAddPartyItems);
    g_ScriptingSystem->RegisterScriptFunction( "create_new_object", LuaCreateNewObject);
    g_ScriptingSystem->RegisterScriptFunction( "create_object", LuaCreateNewObject); // compat alias
    g_ScriptingSystem->RegisterScriptFunction( "set_last_created", LuaSetLastCreated);
    g_ScriptingSystem->RegisterScriptFunction( "update_last_created", LuaUpdateLastCreated);
    g_ScriptingSystem->RegisterScriptFunction( "give_last_created", LuaGiveLastCreated);
    g_ScriptingSystem->RegisterScriptFunction( "move_object_to_container", LuaMoveObjectToContainer);
    g_ScriptingSystem->RegisterScriptFunction( "give_to_avatar", LuaMoveObjectToContainer); // (obj, 0/-356)
    g_ScriptingSystem->RegisterScriptFunction( "remove_item", LuaRemoveItem);
    g_ScriptingSystem->RegisterScriptFunction( "get_container", LuaGetContainerOf);
    g_ScriptingSystem->RegisterScriptFunction( "set_to_attack", LuaSetToAttack);
    g_ScriptingSystem->RegisterScriptFunction( "begin_casting_mode", LuaBeginCastingMode);
    g_ScriptingSystem->RegisterScriptFunction( "check_spell_requirements", LuaCheckSpellRequirements);
    g_ScriptingSystem->RegisterScriptFunction( "set_attack_mode", LuaSetAttackMode);
    g_ScriptingSystem->RegisterScriptFunction( "set_oppressor", LuaSetOppressor);
    g_ScriptingSystem->RegisterScriptFunction( "attack_object", LuaAttackObject);
    g_ScriptingSystem->RegisterScriptFunction( "fire_projectile", LuaFireProjectile);
    g_ScriptingSystem->RegisterScriptFunction( "call_guards", LuaCallGuards);
    g_ScriptingSystem->RegisterScriptFunction( "in_combat", LuaInCombat);
    g_ScriptingSystem->RegisterScriptFunction( "apply_damage", LuaApplyDamage);
    g_ScriptingSystem->RegisterScriptFunction( "reduce_health", LuaReduceHealth);
    g_ScriptingSystem->RegisterScriptFunction( "spawn_floating_combat_text", LuaSpawnFloatingCombatText);
    g_ScriptingSystem->RegisterScriptFunction( "get_item_flag", LuaGetItemFlag);
    g_ScriptingSystem->RegisterScriptFunction( "set_item_flag", LuaSetItemFlag);
    g_ScriptingSystem->RegisterScriptFunction( "clear_item_flag", LuaClearItemFlag);
    g_ScriptingSystem->RegisterScriptFunction( "get_lift", LuaGetLift);
    g_ScriptingSystem->RegisterScriptFunction( "set_lift", LuaSetLift);

    // Exult Intrinsics - MEDIUM PRIORITY
    g_ScriptingSystem->RegisterScriptFunction( "is_npc", LuaIsNPC);
    g_ScriptingSystem->RegisterScriptFunction( "is_creature", LuaIsCreature);
    g_ScriptingSystem->RegisterScriptFunction( "get_team", LuaGetTeam);
    g_ScriptingSystem->RegisterScriptFunction( "is_dead", LuaIsDead);
    g_ScriptingSystem->RegisterScriptFunction( "get_npc_number", LuaGetNPCNumber);
    g_ScriptingSystem->RegisterScriptFunction( "get_alignment", LuaGetAlignment);
    g_ScriptingSystem->RegisterScriptFunction( "set_alignment", LuaSetAlignment);
    g_ScriptingSystem->RegisterScriptFunction( "kill_npc", LuaKillNPC);
    g_ScriptingSystem->RegisterScriptFunction( "resurrect", LuaResurrect);
    g_ScriptingSystem->RegisterScriptFunction( "summon", LuaSummon);
    g_ScriptingSystem->RegisterScriptFunction( "sit_down", LuaSitDown);
    g_ScriptingSystem->RegisterScriptFunction( "lie_down", LuaLieDown);
    g_ScriptingSystem->RegisterScriptFunction( "set_schedule_type", LuaSetScheduleType);
    g_ScriptingSystem->RegisterScriptFunction( "npc_interact", LuaNpcInteract);
    g_ScriptingSystem->RegisterScriptFunction( "npc_proximity_usecode", LuaNpcProximityUsecode);
    g_ScriptingSystem->RegisterScriptFunction( "face_npc", LuaFaceNpc);
    g_ScriptingSystem->RegisterScriptFunction( "set_npc_facing", LuaSetNpcFacing);
    g_ScriptingSystem->RegisterScriptFunction( "get_npc_object_id", LuaGetNpcObjectId);
    g_ScriptingSystem->RegisterScriptFunction( "get_avatar_ref", LuaGetAvatarRef);
    g_ScriptingSystem->RegisterScriptFunction( "get_party_list2", LuaGetPartyList2);
    g_ScriptingSystem->RegisterScriptFunction( "get_dead_party", LuaGetDeadParty);
    g_ScriptingSystem->RegisterScriptFunction( "execute_usecode_array", LuaExecuteUsecodeArray);
    g_ScriptingSystem->RegisterScriptFunction( "delayed_execute_usecode_array", LuaDelayedExecuteUsecodeArray);
    g_ScriptingSystem->RegisterScriptFunction( "in_usecode", LuaInUsecode);
    g_ScriptingSystem->RegisterScriptFunction( "path_run_usecode", LuaPathRunUsecode);
    g_ScriptingSystem->RegisterScriptFunction( "halt_scheduled", LuaHaltScheduled);
    g_ScriptingSystem->RegisterScriptFunction( "set_path_failure", LuaSetPathFailure);
    g_ScriptingSystem->RegisterScriptFunction( "get_weather", LuaGetWeather);
    g_ScriptingSystem->RegisterScriptFunction( "get_weather_intensity", LuaGetWeatherIntensity);
    g_ScriptingSystem->RegisterScriptFunction( "set_weather", LuaSetWeather);
    g_ScriptingSystem->RegisterScriptFunction( "get_weather_wind", LuaGetWeatherWind);
    g_ScriptingSystem->RegisterScriptFunction( "set_weather_wind", LuaSetWeatherWind);
    g_ScriptingSystem->RegisterScriptFunction( "is_water", LuaIsWater);
    g_ScriptingSystem->RegisterScriptFunction( "play_sound_effect", LuaPlaySoundEffect);
    g_ScriptingSystem->RegisterScriptFunction( "play_instrument", LuaPlayInstrument);
    g_ScriptingSystem->RegisterScriptFunction( "stop_instrument", LuaStopInstrument);
    g_ScriptingSystem->RegisterScriptFunction( "play_looping_sound_effect", LuaPlayLoopingSoundEffect);
    g_ScriptingSystem->RegisterScriptFunction( "stop_looping_sound_effect", LuaStopLoopingSoundEffect);
    g_ScriptingSystem->RegisterScriptFunction( "get_speech_track", LuaGetSpeechTrack);
    g_ScriptingSystem->RegisterScriptFunction( "start_speech", LuaStartSpeech);
    g_ScriptingSystem->RegisterScriptFunction( "start_blocking_speech", LuaStartSpeech);
    g_ScriptingSystem->RegisterScriptFunction( "sprite_effect", LuaSpriteEffect);
    g_ScriptingSystem->RegisterScriptFunction( "obj_sprite_effect", LuaObjSpriteEffect);
    g_ScriptingSystem->RegisterScriptFunction( "fade_palette", LuaFadePalette);
    g_ScriptingSystem->RegisterScriptFunction( "set_camera", LuaSetCameraTarget);
    g_ScriptingSystem->RegisterScriptFunction( "reset_conv_face", LuaResetConvFace);
    g_ScriptingSystem->RegisterScriptFunction( "is_blocked", LuaIsBlocked);
    g_ScriptingSystem->RegisterScriptFunction( "is_readied", LuaIsReadied);
    g_ScriptingSystem->RegisterScriptFunction( "die_roll", LuaDieRoll);
    g_ScriptingSystem->RegisterScriptFunction( "roll_to_win", LuaRollToWin);

    // Exult Intrinsics - LOW PRIORITY
    g_ScriptingSystem->RegisterScriptFunction( "close_gumps", LuaCloseGumps);
    g_ScriptingSystem->RegisterScriptFunction( "close_gump", LuaCloseGump);
    g_ScriptingSystem->RegisterScriptFunction( "in_gump_mode", LuaInGumpMode);
    g_ScriptingSystem->RegisterScriptFunction( "book_mode", LuaBookMode);
    g_ScriptingSystem->RegisterScriptFunction( "click_on_item", LuaClickOnItem);
    g_ScriptingSystem->RegisterScriptFunction( "click_on_tile", LuaClickOnTile);
    g_ScriptingSystem->RegisterScriptFunction( "arm_fire_field", LuaArmFireField);
    g_ScriptingSystem->RegisterScriptFunction( "cause_dancing", LuaCauseDancing);
    g_ScriptingSystem->RegisterScriptFunction( "cause_fear", LuaCauseFear);
    g_ScriptingSystem->RegisterScriptFunction( "schedule_clone", LuaScheduleClone);
    g_ScriptingSystem->RegisterScriptFunction( "place_fire_ring", LuaPlaceFireRing);
    g_ScriptingSystem->RegisterScriptFunction( "flame_strike", LuaFlameStrike);
    g_ScriptingSystem->RegisterScriptFunction( "start_magic_storm", LuaStartMagicStorm);
    g_ScriptingSystem->RegisterScriptFunction( "arm_poison_field", LuaArmPoisonField);
    g_ScriptingSystem->RegisterScriptFunction( "arm_sleep_field", LuaArmSleepField);
    g_ScriptingSystem->RegisterScriptFunction( "cause_tremor", LuaCauseTremor);
    g_ScriptingSystem->RegisterScriptFunction( "schedule_create_gold", LuaScheduleCreateGold);
    g_ScriptingSystem->RegisterScriptFunction( "energy_field_tile_open", LuaEnergyFieldTileOpen);
    g_ScriptingSystem->RegisterScriptFunction( "place_energy_field", LuaPlaceEnergyField);
    g_ScriptingSystem->RegisterScriptFunction( "schedule_delayed_blast", LuaScheduleDelayedBlast);
    g_ScriptingSystem->RegisterScriptFunction( "mass_charm", LuaMassCharm);
    g_ScriptingSystem->RegisterScriptFunction( "mass_might", LuaMassMight);
    g_ScriptingSystem->RegisterScriptFunction( "cast_restoration", LuaCastRestoration);
    g_ScriptingSystem->RegisterScriptFunction( "mass_death", LuaMassDeath);
    g_ScriptingSystem->RegisterScriptFunction( "cast_armageddon", LuaCastArmageddon);
    g_ScriptingSystem->RegisterScriptFunction( "cast_resurrect", LuaCastResurrect);
    g_ScriptingSystem->RegisterScriptFunction( "input_numeric_value", LuaInputNumericValue);
    // Note: clear_answers registered as LuaClearAnswersExult to avoid conflict with existing LuaClearAnswers
    g_ScriptingSystem->RegisterScriptFunction( "earthquake", LuaEarthquake);
    g_ScriptingSystem->RegisterScriptFunction( "armageddon", LuaArmageddon);
    g_ScriptingSystem->RegisterScriptFunction( "wizard_eye", LuaWizardEye);
    g_ScriptingSystem->RegisterScriptFunction( "telekenesis", LuaTelekenesis);
    g_ScriptingSystem->RegisterScriptFunction( "use_object", LuaUseObject);
    g_ScriptingSystem->RegisterScriptFunction( "cause_light", LuaCauseLight);
    g_ScriptingSystem->RegisterScriptFunction( "display_map", LuaDisplayMap);
    g_ScriptingSystem->RegisterScriptFunction( "display_area", LuaDisplayArea);
    g_ScriptingSystem->RegisterScriptFunction( "view_tile", LuaViewTile);
    g_ScriptingSystem->RegisterScriptFunction( "flash_mouse", LuaFlashMouse);
    g_ScriptingSystem->RegisterScriptFunction( "stop_time", LuaStopTime);
    g_ScriptingSystem->RegisterScriptFunction( "restart_game", LuaRestartGame);
    g_ScriptingSystem->RegisterScriptFunction( "is_sandbox_mode", LuaIsSandboxMode);
    g_ScriptingSystem->RegisterScriptFunction( "place_npc", LuaPlaceNpc);
    g_ScriptingSystem->RegisterScriptFunction( "lightning", LuaLightning);
    g_ScriptingSystem->RegisterScriptFunction( "run_endgame", LuaRunEndgame);
    g_ScriptingSystem->RegisterScriptFunction( "get_item_frame_rot", LuaGetItemFrameRot);
    g_ScriptingSystem->RegisterScriptFunction( "set_item_frame_rot", LuaSetItemFrameRot);
    g_ScriptingSystem->RegisterScriptFunction( "get_barge", LuaGetBarge);
    g_ScriptingSystem->RegisterScriptFunction( "get_timer", LuaGetTimer);
    g_ScriptingSystem->RegisterScriptFunction( "set_timer", LuaSetTimer);
    g_ScriptingSystem->RegisterScriptFunction( "is_pc_inside", LuaIsPCInside);
    g_ScriptingSystem->RegisterScriptFunction( "set_orrery", LuaSetOrrery);
    g_ScriptingSystem->RegisterScriptFunction( "get_array_size", LuaGetArraySize);
    g_ScriptingSystem->RegisterScriptFunction( "mark_virtue_stone", LuaMarkVirtueStone);
    g_ScriptingSystem->RegisterScriptFunction( "recall_virtue_stone", LuaRecallVirtueStone);
    g_ScriptingSystem->RegisterScriptFunction( "set_time_palette", LuaSetTimePalette);

    // NPC Activity System functions
    g_ScriptingSystem->RegisterScriptFunction( "distance_to", LuaDistanceTo);
    g_ScriptingSystem->RegisterScriptFunction( "is_near_object", LuaIsNearObject);
    g_ScriptingSystem->RegisterScriptFunction( "get_npc_position", LuaGetNPCPosition);
    g_ScriptingSystem->RegisterScriptFunction( "find_nearest_object_of_shape", LuaFindNearestObjectOfShape);
    g_ScriptingSystem->RegisterScriptFunction( "find_nearest_bed", LuaFindNearestBed);
    g_ScriptingSystem->RegisterScriptFunction( "find_nearest_chair", LuaFindNearestChair);
    g_ScriptingSystem->RegisterScriptFunction( "find_nearest_shape", LuaFindNearestShape);
    g_ScriptingSystem->RegisterScriptFunction( "find_nearby_npcs", LuaFindNearbyNpcs);
    g_ScriptingSystem->RegisterScriptFunction( "get_object_dimensions", LuaGetObjectDimensions);
    g_ScriptingSystem->RegisterScriptFunction( "find_random_walkable", LuaFindRandomWalkable);
    g_ScriptingSystem->RegisterScriptFunction( "find_approach_spot", LuaFindApproachSpot);
    g_ScriptingSystem->RegisterScriptFunction( "same_building", LuaSameBuilding);
    g_ScriptingSystem->RegisterScriptFunction( "is_sentient", LuaIsSentient);
    g_ScriptingSystem->RegisterScriptFunction( "can_speak", LuaCanSpeak);
    g_ScriptingSystem->RegisterScriptFunction( "actor_on_enlarged_screen", LuaActorOnEnlargedScreen);
    g_ScriptingSystem->RegisterScriptFunction( "get_ticks", LuaGetTicks);
    g_ScriptingSystem->RegisterScriptFunction( "can_reach", LuaCanReach);
    g_ScriptingSystem->RegisterScriptFunction( "get_current_animation", LuaGetCurrentAnimation);
    g_ScriptingSystem->RegisterScriptFunction( "is_sleeping", LuaIsSleeping);
    g_ScriptingSystem->RegisterScriptFunction( "is_sitting", LuaIsSitting);
    g_ScriptingSystem->RegisterScriptFunction( "request_pathfind", LuaRequestPathfind);
    g_ScriptingSystem->RegisterScriptFunction( "is_path_ready", LuaIsPathReady);
    g_ScriptingSystem->RegisterScriptFunction( "start_following_path", LuaStartFollowingPath);
    g_ScriptingSystem->RegisterScriptFunction( "is_npc_moving", LuaIsNPCMoving);
    g_ScriptingSystem->RegisterScriptFunction( "wait_move_end", LuaWaitMoveEnd);
    g_ScriptingSystem->RegisterScriptFunction( "get_current_hour", LuaGetCurrentHour);
    g_ScriptingSystem->RegisterScriptFunction( "get_current_minute", LuaGetCurrentMinute);

    g_ScriptingSystem->RegisterScriptFunction( "set_npc_override_frame", LuaSetNPCOverrideFrame);
    g_ScriptingSystem->RegisterScriptFunction( "clear_npc_override_frame", LuaClearNPCOverrideFrame);

    g_ScriptingSystem->RegisterScriptFunction( "find_object_type_near_npc",LuaFindObjectTypeNearNPC);

    // -------------------------------------------------------------------------
    // Compatibility aliases for decompiled script names.
    // Prefer these for exact same-signature renames; arg-order wrappers live in
    // Redist/Data/Scripts/compat_aliases.lua (loaded after this registration).
    // -------------------------------------------------------------------------
    g_ScriptingSystem->RegisterScriptFunction("get_dialogue_choice", LuaGetAnswer);
    g_ScriptingSystem->RegisterScriptFunction("unknown_XXXXH", LuaGetAnswer);
    g_ScriptingSystem->RegisterScriptFunction("npc_in_party", LuaNPCIDInParty);
    g_ScriptingSystem->RegisterScriptFunction("start_endgame", LuaRunEndgame);
    g_ScriptingSystem->RegisterScriptFunction("get_object_container", LuaGetContainerOf);
    g_ScriptingSystem->RegisterScriptFunction("get_position_data", LuaGetObjectPosition);
    g_ScriptingSystem->RegisterScriptFunction("get_player_name_context", LuaGetPlayerName);
    g_ScriptingSystem->RegisterScriptFunction("get_player_id", LuaGetAvatarRef);
    g_ScriptingSystem->RegisterScriptFunction("game_hour", LuaGetTimeHour);
    g_ScriptingSystem->RegisterScriptFunction("set_object_flag", LuaSetItemFlag);
    g_ScriptingSystem->RegisterScriptFunction("check_object_flag", LuaGetItemFlag);
    g_ScriptingSystem->RegisterScriptFunction("clear_object_flag", LuaClearItemFlag);
    g_ScriptingSystem->RegisterScriptFunction("_hide_npc", LuaHideNPC);
    g_ScriptingSystem->RegisterScriptFunction("select_object", LuaObjectSelectModal);
    g_ScriptingSystem->RegisterScriptFunction("spend_gold", LuaRemovePartyGold);
    g_ScriptingSystem->RegisterScriptFunction("remove_object", LuaRemoveItem);
    g_ScriptingSystem->RegisterScriptFunction("damage_npc", LuaReduceHealth);
    g_ScriptingSystem->RegisterScriptFunction("resurrect_character", LuaResurrect);
    g_ScriptingSystem->RegisterScriptFunction("remove_npc", LuaRemoveNPC);
    g_ScriptingSystem->RegisterScriptFunction("add_containerobject_s", LuaExecuteUsecodeArray);
    g_ScriptingSystem->RegisterScriptFunction("add_containerobject_s_at", LuaExecuteUsecodeArray);
    g_ScriptingSystem->RegisterScriptFunction("apply_sprite_effect", LuaSpriteEffect);
    g_ScriptingSystem->RegisterScriptFunction("create_explosion", LuaSpriteEffect);

    cout << "Registered all Lua functions\n";
}
