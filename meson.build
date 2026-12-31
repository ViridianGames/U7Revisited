project('Ultima 7 Revisited', ['c', 'cpp'],
        version: '1.0.0',
        default_options: [
            'warning_level=3',
            'buildtype=release',
            'optimization=3',
            'debug=false',
            'strip=true',
            'b_lto=true',
            'b_ndebug=if-release',
            'cpp_std=c++17'
        ])

cpp = meson.get_compiler('cpp')
# MSVC specific arguments
if cpp.get_id() == 'msvc'
  # Suppress float-to-int warnings (C4244)
   add_project_arguments('/wd4244', language: 'cpp')
  # Suppress truncation from 'double' to 'float' warnings (C4305)
  add_project_arguments('/wd4305', language: 'cpp')
  # Declare C++17 for CPP source files
  add_project_arguments('/std:c++17', language: 'cpp')
elif cpp.get_id() == 'gcc' or cpp.get_id() == 'clang'
  # For C4244 (float-to-int, general conversion issues)
  add_project_arguments('-Wno-conversion', language: 'cpp')
endif

cmake = import('cmake')

dependencies = []

raylib_options = cmake.subproject_options()
raylib_options.add_cmake_defines({
     'BUILD_EXAMPLES': 'OFF',
     'GLFW_LIBRARY_TYPE': 'OBJECT',
     'CMAKE_POLICY_VERSION_MINIMUM': '3.5',
     'PLATFORM': 'Desktop',
})

# setup raylib dependency
raylib_subproject = cmake.subproject('raylib', options: raylib_options)
dependencies += raylib_subproject.dependency('raylib')

raylib_external_include = include_directories('ThirdParty/raylib/external/include')
dependencies += declare_dependency(include_directories: raylib_external_include)

# declare the lua dependency referencing the bundled version
lua_sources = files(
    'ThirdParty/lua/src/lapi.c',
    'ThirdParty/lua/src/lcode.c',
    'ThirdParty/lua/src/lctype.c',
    'ThirdParty/lua/src/ldebug.c',
    'ThirdParty/lua/src/ldo.c',
    'ThirdParty/lua/src/ldump.c',
    'ThirdParty/lua/src/lfunc.c',
    'ThirdParty/lua/src/lgc.c',
    'ThirdParty/lua/src/llex.c',
    'ThirdParty/lua/src/lmem.c',
    'ThirdParty/lua/src/lobject.c',
    'ThirdParty/lua/src/lopcodes.c',
    'ThirdParty/lua/src/lparser.c',
    'ThirdParty/lua/src/lstate.c',
    'ThirdParty/lua/src/lstring.c',
    'ThirdParty/lua/src/ltable.c',
    'ThirdParty/lua/src/ltm.c',
    'ThirdParty/lua/src/lundump.c',
    'ThirdParty/lua/src/lvm.c',
    'ThirdParty/lua/src/lzio.c',
    'ThirdParty/lua/src/lauxlib.c',
    'ThirdParty/lua/src/lbaselib.c',
    'ThirdParty/lua/src/lcorolib.c',
    'ThirdParty/lua/src/ldblib.c',
    'ThirdParty/lua/src/liolib.c',
    'ThirdParty/lua/src/lmathlib.c',
    'ThirdParty/lua/src/loslib.c',
    'ThirdParty/lua/src/lstrlib.c',
    'ThirdParty/lua/src/ltablib.c',
    'ThirdParty/lua/src/linit.c',
    'ThirdParty/lua/src/loadlib.c',
    'ThirdParty/lua/src/lutf8lib.c',
)
lua_include = include_directories('ThirdParty/lua/src')
lua_c_args = ['-DLUA_COMPAT_5_3']
if host_machine.system() == 'windows'
  lua_c_args += '-DLUA_BUILD_AS_DLL'
endif
lua_lib = static_library(
    'lua',
    lua_sources,
    include_directories: lua_include,
    c_args: lua_c_args
)

dependencies += declare_dependency(
    include_directories: lua_include,
    link_with: lua_lib
)

# Windows build requires dependency of winmm
if host_machine.system() == 'windows'
  cc = meson.get_compiler('c')
  dependencies += [
    cc.find_library('winmm', required: false)
  ]
endif

# macOS build requires the system frameworks GLFW links against
if host_machine.system() == 'darwin'
  dependencies += dependency('appleframeworks',
    modules: ['Cocoa', 'IOKit', 'CoreVideo', 'CoreFoundation', 'OpenGL'])
endif

include_directories = include_directories(
  'Source/Geist',
  'Source',
  'ThirdParty/nlohmann'
)

# Only cpp files needed here. Keep alphabetized.
sources = files(
           'Source/Geist/BaseUnits.cpp',
           'Source/Geist/Config.cpp',
           'Source/Geist/Engine.cpp',
           'Source/Geist/Globals.cpp',
           'Source/Geist/Gui.cpp',
           'Source/Geist/GuiElements.cpp',
           'Source/Geist/GuiManager.cpp',
           'Source/Geist/InputSystem.cpp',
           'Source/Geist/IO.cpp',
           'Source/Geist/Logging.cpp',
           'Source/Geist/ParticleSystem.cpp',
           'Source/Geist/Primitives.cpp',
           'Source/Geist/RaylibModel.cpp',
           'Source/Geist/ResourceManager.cpp',
           'Source/Geist/RNG.cpp',
           'Source/Geist/ScriptingSystem.cpp',
           'Source/Geist/SoundSystem.cpp',
           'Source/Geist/StateMachine.cpp',
           'Source/Geist/TooltipSystem.cpp',

           'Source/Ghost/GhostSerializer.cpp',
           'Source/Ghost/GhostWindow.cpp',

           'Source/AskState.cpp',
           'Source/CombatMode.cpp',
           'Source/CombatState.cpp',
           'Source/ConversationState.cpp',
           'Source/GameSerializer.cpp',
           'Source/GumpManager.cpp',
           'Source/LoadingState.cpp',
           'Source/Main.cpp',
           'Source/MainState.cpp',
           'Source/NpcAnimation.cpp',
           'Source/NpcListWindow.cpp',
           'Source/ObjectFinderState.cpp',
           'Source/ObjectEditorState.cpp',
           'Source/OptionsState.cpp',
           'Source/PartyFormation.cpp',
           'Source/RoofMeshes.cpp',
           'Source/PathfindingSystem.cpp',
           'Source/PatreonVillageState.cpp',
           'Source/PerfTelemetry.cpp',
           'Source/ShapeData.cpp',
           'Source/ShapeEditorState.cpp',
           'Source/Terrain.cpp',
           'Source/TitleState.cpp',
           'Source/U7GumpNumberBar.cpp',
           'Source/U7GumpBook.cpp',
           'Source/LoadSaveState.cpp',
           'Source/U7GumpMinimap.cpp',
           'Source/U7GumpPaperdoll.cpp',
           'Source/U7GumpSpellbook.cpp',
           'Source/U7GumpStats.cpp',
           'Source/U7Globals.cpp',
           'Source/U7Gump.cpp',
           'Source/U7LuaFuncs.cpp',
           'Source/U7Object.cpp',
           'Source/U7Player.cpp',
           'Source/U7ScriptUtils.cpp',
           'Source/U7Localization.cpp',
           'Source/U7SpriteEffects.cpp',
           'Source/U7UsecodeArgs.cpp',
           'Source/VRSystem.cpp',
           'Source/WeatherSystem.cpp',
           'Source/ScriptRenameState.cpp',
)

executable('U7Revisited',
  sources,
  dependencies: dependencies,
  include_directories: include_directories,
)

# Ghost GUI Editor (Standalone Tool)
ghost_sources = files(
           'Source/Ghost/Main.cpp',
           'Source/Ghost/GhostState.cpp',
           'Source/Ghost/ColorPickerState.cpp',
           'Source/Ghost/SpritePickerState.cpp',
           'Source/Ghost/FileChooserState.cpp',
           'Source/Ghost/GhostSerializer.cpp',
           'Source/Ghost/GhostWindow.cpp',
)

ghost_geist_sources = files(
           'Source/Geist/Config.cpp',
           'Source/Geist/Engine.cpp',
           'Source/Geist/Globals.cpp',
           'Source/Geist/Gui.cpp',
           'Source/Geist/GuiElements.cpp',
           'Source/Geist/InputSystem.cpp',
           'Source/Geist/IO.cpp',
           'Source/Geist/Logging.cpp',
           'Source/Geist/Primitives.cpp',
           'Source/Geist/RaylibModel.cpp',
           'Source/Geist/ResourceManager.cpp',
           'Source/Geist/ScriptingSystem.cpp',
           'Source/Geist/SoundSystem.cpp',
           'Source/Geist/StateMachine.cpp',
)

executable('Ghost',
  ghost_sources + ghost_geist_sources,
  dependencies: dependencies,
  include_directories: include_directories,
)

# Contract tests use fake audio and host services, without a window or game data.
engine_hooks_test_dependencies = []
if host_machine.system() != 'windows'
  engine_hooks_test_dependencies += cpp.find_library('m')
endif

engine_hooks_tests = executable('EngineHooksTests',
  'Tests/EngineHooksTests.cpp',
  'Source/Geist/Config.cpp',
  'Source/Geist/ScriptingSystem.cpp',
  'Source/Geist/SoundSystem.cpp',
  link_with: lua_lib,
  dependencies: engine_hooks_test_dependencies,
  include_directories: [include_directories, lua_include,
                        'ThirdParty/raylib/include'],
)
test('EngineHooksTests', engine_hooks_tests)
