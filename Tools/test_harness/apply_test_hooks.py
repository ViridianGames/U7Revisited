#!/usr/bin/env python3
"""Add the test hooks to a COPY of Source/ (build_test_game.sh makes the copy).

    apply_test_hooks.py <copied Source dir>

Never point this at the real Source/ folder. Each hook is inserted at an anchor
line in the engine's code; when an anchor has moved or changed, the script stops
and names it, and the anchor here needs updating to match the code.

Hooks (all inactive unless the harness or an environment variable uses them):
- Engine: game time follows raylib's GetTime, which the harness replaces with a
  fixed 60 fps clock (otherwise script waits run on real time).
- MainState: calls T_Tick (harness.cpp) every frame, so the scene starts by
  itself; logs a TSTATE line every 2 s; T_MAKESAVE=1 saves to slot 0 after 10 s.
- TitleState: goes straight into sandbox mode at frame 5 (T_NORMAL_FIRST=1: a
  normal new game instead); a later return to the title starts a normal new
  game; T_LOADTEST=1 walks the Load Game screen.
- OptionsState / U7LuaFuncs: Lua t_main_menu() opens Options, flips its tabs and
  presses Back to Main Menu, to test that path. Lua t_advance_hours(n) moves the
  game clock on, day included.
- ConversationState: T_CLICK=n reads each line of a conversation for n frames.
"""
import re
import sys
from pathlib import Path

if len(sys.argv) != 2:
    sys.exit(__doc__)
SRC = Path(sys.argv[1])
if (SRC / ".." / ".git").exists():
    sys.exit("This looks like the real repository's Source folder; give the copy.")


def read_source(path):
    # Keeps the file's line endings. Path.read_text only takes newline= from
    # Python 3.13 on; open() takes it in every version.
    with open(path, encoding="utf-8", newline="") as f:
        return f.read()


def patch(name, anchor, replacement):
    path = SRC / name
    text = read_source(path)
    if replacement in text:
        return
    count = text.count(anchor)
    if count != 1:
        sys.exit(f"{name}: anchor found {count} times, expected once:\n{anchor[:120]}")
    # Match the file's line endings.
    if "\r\n" in text:
        replacement = replacement.replace("\r\n", "\n").replace("\n", "\r\n")
        anchor_crlf = anchor.replace("\r\n", "\n").replace("\n", "\r\n")
        if anchor_crlf in text:
            anchor = anchor_crlf
    path.write_text(text.replace(anchor, replacement, 1), encoding="utf-8", newline="")


def prepend(name, line):
    path = SRC / name
    text = read_source(path)
    if line in text:
        return
    eol = "\r\n" if "\r\n" in text else "\n"
    k = text.index("#include")
    path.write_text(text[:k] + line + eol + text[k:], encoding="utf-8", newline="")


# --- Engine: game time from raylib's (wrapped) clock ------------------------
# GameTimeInMS drives script waits and frame times. It reads steady_clock, which
# the link's --wrap can't reach; this makes it follow the fixed 60 fps clock.
patch("Geist/Engine.cpp",
      """\treturn duration_cast<milliseconds>(steady_clock::now() - m_startTime).count();""",
      """\treturn (int64_t)(GetTime() * 1000.0);""")

# --- MainState: start the scene, log state ---------------------------------
prepend("MainState.cpp", "void T_Tick(bool running, void(*start)());")
prepend("MainState.cpp", "extern bool g_tWantMenu; extern int g_tOptionsFrames;")

ms = read_source(SRC / "MainState.cpp")
if "T_Tick(g_releaseTourRunning" not in ms:
    # The definition, not the forward declaration ("...();").
    m = re.search(r"\tvoid UpdateReleaseTour\(\)[ \t]*\r?\n[ \t]*\{", ms)
    if not m:
        sys.exit("MainState.cpp: definition of UpdateReleaseTour() not found")
    j = m.end()
    eol = "\r\n" if "\r\n" in ms else "\n"
    ms = ms[:j] + eol + "\t\tT_Tick(g_releaseTourRunning, StartReleaseTour);" + ms[j:]
    (SRC / "MainState.cpp").write_text(ms, encoding="utf-8", newline="")

patch("MainState.cpp", """\t\tT_Tick(g_releaseTourRunning, StartReleaseTour);""",
"""\t\tT_Tick(g_releaseTourRunning, StartReleaseTour);
\t\t{
\t\t\tif (g_tWantMenu) { g_tWantMenu = false; g_tOptionsFrames = 0; g_StateMachine->PushState(STATE_OPTIONSSTATE); }
\t\t\tstatic int k = 0;
\t\t\tif (getenv("T_MAKESAVE") && k == 600) fprintf(stderr, "TSTATE save: %d %s\\n", (int)GameSerializer::SaveGame(0, "T test"), GameSerializer::GetLastError().c_str());
\t\t\tif (++k % 120 == 0 && g_Player)
\t\t\t{
\t\t\t\tstd::string party; for (int id : g_Player->GetPartyMemberIds()) party += std::to_string(id) + " ";
\t\t\t\tU7Object* av = g_Player->GetAvatarObject();
\t\t\t\tint objs = 0;
\t\t\t\tfor (auto& [id, o] : g_objectList) { if (o) ++objs; }
\t\t\t\tfprintf(stderr, "TSTATE mode %d party [%s] male %d name %s hour %d:%02d objects %d intro %d input %d tour %d combat %d\\n",
\t\t\t\t\t(int)g_mainState->m_gameMode, party.c_str(), (int)g_Player->GetIsMale(), g_Player->GetPlayerName().c_str(),
\t\t\t\t\tg_hour, g_minute, objs, (int)g_mainState->m_ranIntroScript, (int)g_allowInput, (int)g_releaseTourRunning, (int)g_isCombatMode);
\t\t\t}
\t\t}""")

# --- TitleState: skip the menu ----------------------------------------------
patch("TitleState.cpp", """void TitleState::OnEnter()
{""", """int g_tTitleEntries = 0;
void TitleState::OnEnter()
{
\t++g_tTitleEntries; fprintf(stderr, "TSTATE title entry %d\\n", g_tTitleEntries);""")

patch("TitleState.cpp", """\tif (m_TitleGui->m_ActiveElement == GUI_TITLE_BUTTON_SINGLE_PLAYER)""",
"""\tstatic int titleFrames = 0; ++titleFrames;
\tstatic int entries = 0; static int seenEntry = -1;
\t{ extern int g_tTitleEntries; if (seenEntry != g_tTitleEntries) { seenEntry = g_tTitleEntries; titleFrames = 1; } entries = g_tTitleEntries; }
\tif (getenv("T_LOADTEST") && entries == 1 && (titleFrames == 30 || titleFrames == 200))
\t{
\t\tfprintf(stderr, "TSTATE title: Load Game (frame %d)\\n", titleFrames);
\t\tm_TitleGui->m_ActiveElement = GUI_TITLE_BUTTON_LOAD_TRINSIC_DEMO;
\t}
\telse if (titleFrames == 5 && entries == 1 && !getenv("T_NORMAL_FIRST") && !getenv("T_LOADTEST"))
\t{
\t\tdynamic_cast<MainState*>(g_StateMachine->GetState(STATE_MAINSTATE))->m_gameMode = MainStateModes::MAIN_STATE_MODE_SANDBOX;
\t\tg_StateMachine->MakeStateTransition(STATE_MAINSTATE);
\t}
\telse if ((titleFrames == 120 && entries >= 2) || (titleFrames == 5 && entries == 1 && getenv("T_NORMAL_FIRST")))
\t{
\t\tfprintf(stderr, "TSTATE title -> normal new game (entry %d)\\n", entries);
\t\tm_fadingOut = true; FadeOut(0.3f);
\t\tMainState* mainState = dynamic_cast<MainState*>(g_StateMachine->GetState(STATE_MAINSTATE));
\t\tmainState->m_gameMode = MainStateModes::MAIN_STATE_MODE_TRINSIC_DEMO;
\t\tmainState->m_loadOnEntry = false;
\t\tm_TitleGui->m_AcceptingInput = false;
\t\tm_targetState = STATE_MAINSTATE;
\t}
\tif (m_TitleGui->m_ActiveElement == GUI_TITLE_BUTTON_SINGLE_PLAYER)""")

# --- LoadSaveState: T_LOADTEST closes once, then loads slot 0 ---------------
patch("LoadSaveState.cpp", """void LoadSaveState::Update()
{
\tm_gui.Update();
""", """void LoadSaveState::Update()
{
\tm_gui.Update();
\tif (getenv("T_LOADTEST"))
\t{
\t\tstatic int opens = 0, f = 0;
\t\t++f;
\t\tif (f == 1) ++opens;
\t\tif (f == 60 && opens == 1) { fprintf(stderr, "TSTATE loadsave: close (check mark)\\n"); m_gui.m_isDone = true; f = 0; }
\t\telse if (f == 60 && opens == 2) { fprintf(stderr, "TSTATE loadsave: load slot 0\\n"); m_selectedSlot = 0; m_gui.m_ActiveElement = m_loadButtonId; f = 0; }
\t}
""")

# --- Options walk-through, started from Lua with t_main_menu() ---------------
patch("OptionsState.cpp", """\tconst int activeId = m_Gui->GetActiveElementID();""",
"""\tint activeId = m_Gui->GetActiveElementID();
\t{ extern int g_tOptionsFrames; if (g_tOptionsFrames >= 0) { ++g_tOptionsFrames; if (g_tOptionsFrames == 45) activeId = GUI_OPTIONS_TAB_GAMEPLAY; if (g_tOptionsFrames == 70) activeId = GUI_OPTIONS_TAB_SYSTEM; if (g_tOptionsFrames == 100) { g_tOptionsFrames = -2; activeId = GUI_OPTIONS_MAIN_MENU_BUTTON; fprintf(stderr, "TSTATE options: Back to Main Menu\\n"); } } }""")

patch("U7LuaFuncs.cpp", """// clear_barks() - takes every spoken line off the screen now.""",
"""bool g_tWantMenu = false; int g_tOptionsFrames = -1;
static int LuaTMainMenu(lua_State *L) { (void)L; g_tWantMenu = true; return 0; }
static int LuaTAdvanceHours(lua_State *L) { for (int i = (int)luaL_checkinteger(L, 1); i > 0; --i) AdvanceGameHour(); return 0; }
// clear_barks() - takes every spoken line off the screen now.""")

patch("U7LuaFuncs.cpp", """    g_ScriptingSystem->RegisterScriptFunction( "clear_barks", LuaClearBarks);""",
"""    g_ScriptingSystem->RegisterScriptFunction( "clear_barks", LuaClearBarks);
    g_ScriptingSystem->RegisterScriptFunction( "t_main_menu", LuaTMainMenu);
    g_ScriptingSystem->RegisterScriptFunction( "t_advance_hours", LuaTAdvanceHours);""")

# --- Conversations: T_CLICK=n reads on by itself, a line every n frames -------
patch("ConversationState.cpp", """void ConversationState::Update()
{""", """void ConversationState::Update()
{
\tif (const char* click = getenv("T_CLICK"))
\t{
\t\tstatic int f = 0;
\t\tif (++f % atoi(click) == 0 && !m_steps.empty() && m_steps[0].type == ConversationStepType::STEP_ADD_DIALOGUE)
\t\t{
\t\t\tfprintf(stderr, "TSTATE said by %d: %s\\n", m_npcId, m_steps[0].dialog.c_str());
\t\t\tEraseTopStep();
\t\t}
\t}""")

print("test hooks applied to", SRC)
