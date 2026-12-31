cmake_minimum_required(VERSION 3.15)

# Use dynamic runtime library (/MD for Release, /MDd for Debug) to match raylib
# MUST be set before project() to apply as default policy
if(MSVC OR MSVC_IDE)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
endif()

project("Ultima 7 Revisited" VERSION 1.0.0 LANGUAGES C CXX)

# Set C++ standard
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Default build type to Release
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

# Optimization and build settings
set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)  # Enable LTO for Release builds only

# Compiler-specific flags
if(MSVC)
    # Suppress float-to-int warnings (C4244)
    add_compile_options(/wd4244)
    # Suppress truncation from 'double' to 'float' warnings (C4305)
    add_compile_options(/wd4305)
    # Suppress CRT security warnings for standard C functions
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
    # Declare C++17 for CPP source files
    add_compile_options(/std:c++17)
    # Warning level 3
    add_compile_options(/W3)
    # Enable Hot Reload / Edit and Continue for Debug builds
    add_compile_options($<$<CONFIG:Debug>:/ZI>)  # Edit and Continue debug info
    add_link_options($<$<CONFIG:Debug>:/INCREMENTAL>)  # Incremental linking
    add_link_options($<$<CONFIG:Debug>:/DEBUG:FASTLINK>)  # Faster linking for Debug builds
    # Release optimizations (match meson: -O3, LTO, strip)
    add_compile_options($<$<CONFIG:Release>:/Ox>)  # Maximum optimization
    add_compile_options($<$<CONFIG:Release>:/GL>)  # Whole Program Optimization (required for LTCG)
    add_link_options($<$<CONFIG:Release>:/LTCG>)   # Link Time Code Generation (LTO)
    add_link_options($<$<CONFIG:Release>:/OPT:REF>)  # Remove unreferenced functions/data
    add_link_options($<$<CONFIG:Release>:/OPT:ICF>)  # Identical COMDAT folding
    add_compile_definitions($<$<CONFIG:Release>:NDEBUG>)  # Define NDEBUG
    # RelWithDebInfo configuration for profiling
    set(CMAKE_CXX_FLAGS_RELWITHDEBINFO "/MD /Zi /O2 /Ob2 /GL /DNDEBUG /Oy-" CACHE STRING "" FORCE)
    set(CMAKE_C_FLAGS_RELWITHDEBINFO "/MD /Zi /O2 /Ob2 /GL /DNDEBUG /Oy-" CACHE STRING "" FORCE)
    add_link_options($<$<CONFIG:RelWithDebInfo>:/DEBUG>)   # Generate debug info
    add_link_options($<$<CONFIG:RelWithDebInfo>:/INCREMENTAL:NO>) # Disable incremental linking (incompatible with OPT)
    add_link_options($<$<CONFIG:RelWithDebInfo>:/LTCG>)    # Link time code generation
    add_link_options($<$<CONFIG:RelWithDebInfo>:/OPT:REF>) # Remove unreferenced functions/data
    add_link_options($<$<CONFIG:RelWithDebInfo>:/OPT:ICF>) # Identical COMDAT folding
    add_compile_definitions($<$<CONFIG:RelWithDebInfo>:RELEASE_MODE>)  # Define RELEASE_MODE
elseif(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    # Maximum warning level
    add_compile_options(-Wall -Wextra -Wpedantic)
    # For C4244 equivalent (float-to-int, general conversion issues)
    add_compile_options(-Wno-conversion)
    # Release optimizations (match meson: -O3, LTO, strip)
    add_compile_options($<$<CONFIG:Release>:-O3>)
    add_compile_options($<$<CONFIG:Release>:-flto>)  # Link Time Optimization
    add_link_options($<$<CONFIG:Release>:-flto>)     # LTO for linking
    add_link_options($<$<CONFIG:Release>:-s>)        # Strip symbols
    add_compile_definitions($<$<CONFIG:Release>:NDEBUG>)  # Define NDEBUG
endif()

# ============================================================================
# Raylib Dependency
# ============================================================================
set(RAYLIB_INCLUDE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/raylib/include)
set(RAYLIB_EXTERNAL_INCLUDE ${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/raylib/external/include)

# Build raylib for the Mac's native architecture instead of using the bundled
# Windows/Linux binaries. FetchContent uses CMake's downloader and archive tools.
if(APPLE)
    include(FetchContent)
    if(POLICY CMP0135)
        cmake_policy(SET CMP0135 NEW)
    endif()
    # raylib 5.0 and its GLFW copy predate CMake 4's policy minimum.
    if(NOT DEFINED CMAKE_POLICY_VERSION_MINIMUM)
        set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
    endif()
    set(BUILD_EXAMPLES OFF CACHE BOOL "Build raylib examples")
    FetchContent_Declare(raylib
        URL https://github.com/raysan5/raylib/archive/refs/tags/5.0.tar.gz
        URL_HASH SHA256=98f049b9ea2a9c40a14e4e543eeea1a7ec3090ebdcd329c4ca2cf98bc9793482
        TLS_VERIFY TRUE
    )
    FetchContent_MakeAvailable(raylib)
    set(RAYLIB_INCLUDE_DIR ${raylib_SOURCE_DIR}/src)

    # raylib embeds GLFW's object files, which do not propagate its framework
    # dependencies. Expose them to every executable that links raylib.
    target_link_libraries(raylib
        "-framework Cocoa"
        "-framework IOKit"
        "-framework CoreVideo"
        "-framework CoreFoundation"
        "-framework OpenGL"
    )
else()
    if(WIN32)
        set(RAYLIB_LIBRARY ${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/raylib/lib/raylib.lib)
    else()
        set(RAYLIB_LIBRARY ${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/raylib/lib/libraylib.a)
    endif()

    add_library(raylib STATIC IMPORTED)
    set_target_properties(raylib PROPERTIES
        IMPORTED_LOCATION ${RAYLIB_LIBRARY}
        INTERFACE_INCLUDE_DIRECTORIES "${RAYLIB_INCLUDE_DIR};${RAYLIB_EXTERNAL_INCLUDE}"
    )
endif()

# ============================================================================
# Lua Static Library
# ============================================================================
set(LUA_SOURCES
    ThirdParty/lua/src/lapi.c
    ThirdParty/lua/src/lcode.c
    ThirdParty/lua/src/lctype.c
    ThirdParty/lua/src/ldebug.c
    ThirdParty/lua/src/ldo.c
    ThirdParty/lua/src/ldump.c
    ThirdParty/lua/src/lfunc.c
    ThirdParty/lua/src/lgc.c
    ThirdParty/lua/src/llex.c
    ThirdParty/lua/src/lmem.c
    ThirdParty/lua/src/lobject.c
    ThirdParty/lua/src/lopcodes.c
    ThirdParty/lua/src/lparser.c
    ThirdParty/lua/src/lstate.c
    ThirdParty/lua/src/lstring.c
    ThirdParty/lua/src/ltable.c
    ThirdParty/lua/src/ltm.c
    ThirdParty/lua/src/lundump.c
    ThirdParty/lua/src/lvm.c
    ThirdParty/lua/src/lzio.c
    ThirdParty/lua/src/lauxlib.c
    ThirdParty/lua/src/lbaselib.c
    ThirdParty/lua/src/lcorolib.c
    ThirdParty/lua/src/ldblib.c
    ThirdParty/lua/src/liolib.c
    ThirdParty/lua/src/lmathlib.c
    ThirdParty/lua/src/loslib.c
    ThirdParty/lua/src/lstrlib.c
    ThirdParty/lua/src/ltablib.c
    ThirdParty/lua/src/linit.c
    ThirdParty/lua/src/loadlib.c
    ThirdParty/lua/src/lutf8lib.c
)

add_library(lua STATIC ${LUA_SOURCES})
target_include_directories(lua PUBLIC ThirdParty/lua/src)
target_compile_definitions(lua PRIVATE LUA_COMPAT_5_3)
if(WIN32)
    target_compile_definitions(lua PRIVATE LUA_BUILD_AS_DLL)
endif()

# Ensure lua uses the same runtime library as the main project
if(MSVC)
    set_property(TARGET lua PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
endif()

# ============================================================================
# Project Include Directories
# ============================================================================
include_directories(
    Source/Geist
    Source
    ThirdParty/nlohmann
)

# ============================================================================
# Source Files (Keep alphabetized)
# ============================================================================
set(SOURCES
    Source/Geist/BaseUnits.cpp
    Source/Geist/Config.cpp
    Source/Geist/Engine.cpp
    Source/Geist/Globals.cpp
    Source/Geist/Gui.cpp
    Source/Geist/GuiElements.cpp
    Source/Geist/GuiManager.cpp
    Source/Geist/InputSystem.cpp
    Source/Geist/IO.cpp
    Source/Geist/Logging.cpp
    Source/Geist/ParticleSystem.cpp
    Source/Geist/Primitives.cpp
    Source/Geist/RaylibModel.cpp
    Source/Geist/ResourceManager.cpp
    Source/Geist/RNG.cpp
    Source/Geist/ScriptingSystem.cpp
    Source/Geist/StateMachine.cpp
    Source/Geist/TooltipSystem.cpp
    Source/Geist/SoundSystem.h
    Source/Geist/SoundSystem.cpp

    Source/Ghost/GhostSerializer.cpp
    Source/Ghost/GhostWindow.cpp

    Source/AskState.cpp
    Source/InitialSetupState.cpp
    Source/CombatMode.cpp
    Source/CombatState.cpp
    Source/ConversationState.cpp
    Source/NpcAnimation.cpp
    Source/GameSerializer.cpp
    Source/GumpManager.cpp
    Source/LoadingState.cpp
    Source/Main.cpp
    Source/MainState.cpp
    Source/NpcListWindow.cpp
    Source/ObjectFinderState.cpp
    Source/ObjectEditorState.cpp
    Source/OptionsState.cpp
    Source/PartyFormation.cpp
    Source/RoofMeshes.cpp
    Source/PathfindingSystem.cpp
    Source/PerfTelemetry.cpp
    Source/PatreonVillageState.cpp
    Source/PatreonParadeState.cpp
    Source/ShapeData.cpp
    Source/ShapeEditorState.cpp
    Source/Terrain.cpp
    Source/TitleState.cpp
    Source/U7GumpNumberBar.cpp
    Source/U7GumpBook.cpp
    Source/U7VgaFont.cpp
    Source/LoadSaveState.cpp
    Source/U7GumpMinimap.cpp
    Source/U7GumpPaperdoll.cpp
    Source/U7GumpSpellbook.cpp
    Source/U7GumpStats.cpp
    Source/U7Globals.cpp
    Source/U7SpriteEffects.cpp
    Source/U7Gump.cpp
    Source/U7LuaFuncs.cpp
    Source/U7UsecodeArgs.cpp
    Source/U7Object.cpp
    Source/U7Player.cpp
    Source/U7ScriptUtils.cpp
    Source/U7Localization.cpp
    Source/ScriptRenameState.cpp
    Source/VRSystem.cpp
    Source/WeatherSystem.cpp
)

# Organize files into virtual folders in Visual Studio
source_group("Geist" REGULAR_EXPRESSION "Source/Geist/.*")
source_group("Ghost" REGULAR_EXPRESSION "Source/Ghost/.*")
source_group("Source Files" REGULAR_EXPRESSION "Source/[^/]+\\.cpp")

# ============================================================================
# Executable
# ============================================================================
add_executable(U7Revisited WIN32
    ${SOURCES}
    $<$<PLATFORM_ID:Windows>:Source/u7revisited.rc>
)

# Build configuration specific definitions
target_compile_definitions(U7Revisited PRIVATE
    $<$<CONFIG:Debug>:DEBUG_MODE>
    $<$<CONFIG:Release>:RELEASE_MODE>
)

# Link dependencies
target_link_libraries(U7Revisited PRIVATE
    raylib
    lua
)

# Additional include directories for dependencies
target_include_directories(U7Revisited PRIVATE
    ${RAYLIB_EXTERNAL_INCLUDE}
)

# Windows-specific dependencies
if(WIN32)
    target_link_libraries(U7Revisited PRIVATE winmm)
    # Use main() entry point instead of WinMain for GUI app
    set_target_properties(U7Revisited PROPERTIES
        LINK_FLAGS "/ENTRY:mainCRTStartup"
    )
endif()

# VR (--vr) needs the OpenXR headers to build, nothing extra to run: the loader is
# opened when asked for. Linux only so far. Without the headers it is left out.
option(U7_VR "Build VR support when the OpenXR headers are found" ON)
if(U7_VR AND UNIX AND NOT APPLE)
    find_path(OPENXR_INCLUDE_DIR openxr/openxr_platform.h)
    if(OPENXR_INCLUDE_DIR)
        message(STATUS "VR support: on")
        set_property(SOURCE Source/VRSystem.cpp APPEND PROPERTY COMPILE_DEFINITIONS U7_ENABLE_VR)
        set_property(SOURCE Source/VRSystem.cpp APPEND PROPERTY INCLUDE_DIRECTORIES ${OPENXR_INCLUDE_DIR})
        target_link_libraries(U7Revisited PRIVATE ${CMAKE_DL_LIBS})
    else()
        message(STATUS "VR support: off (OpenXR headers not found)")
    endif()
endif()

# Set working directory for running the executable
if(WIN32)
    # Keep the MSVC default output dir (build/<Config>/) and copy into Redist
    # after build — same pattern that worked for local VS Release builds.
    # Name is always U7Revisited.exe (not the project() display title).
    set_target_properties(U7Revisited PROPERTIES
        OUTPUT_NAME "U7Revisited"
        VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/Redist"
    )
    # Copy Release / RelWithDebInfo exe into Redist/U7Revisited.exe
    add_custom_command(TARGET U7Revisited POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_SOURCE_DIR}/Redist"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:U7Revisited>
            "${CMAKE_CURRENT_SOURCE_DIR}/Redist/U7Revisited.exe"
        COMMENT "Copying $<TARGET_FILE_NAME:U7Revisited> into Redist/"
    )
elseif(APPLE)
    # Mach-O binary as Redist/U7RevisitedMac (distinct from Linux u7revisited).
    set_target_properties(U7Revisited PROPERTIES
        OUTPUT_NAME "U7RevisitedMac"
    )
    add_custom_command(TARGET U7Revisited POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_SOURCE_DIR}/Redist"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:U7Revisited>
            "${CMAKE_CURRENT_SOURCE_DIR}/Redist/U7RevisitedMac"
        COMMENT "Copying U7RevisitedMac into Redist/"
    )
elseif(NOT APPLE)
    # On Linux/Unix, set runtime output directory to Redist
    set_target_properties(U7Revisited PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/Redist"
        RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_CURRENT_SOURCE_DIR}/Redist"
        RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_CURRENT_SOURCE_DIR}/Redist"
        OUTPUT_NAME_DEBUG "u7revisited_debug"
        OUTPUT_NAME_RELEASE "u7revisited"
    )
endif()

# Set as Visual Studio startup project
set_property(DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} PROPERTY VS_STARTUP_PROJECT U7Revisited)

# ============================================================================
# Script Test Executable
# ============================================================================
# Use all main sources except Main.cpp (which has the game's main() function)
set(TEST_SOURCES ${SOURCES})
list(REMOVE_ITEM TEST_SOURCES Source/Main.cpp)

add_executable(ScriptTests
    Tests/ScriptTests.cpp
    Tests/ScriptTestMocks.cpp
    Tests/TestDataLoader.cpp
    ${TEST_SOURCES}
)

# Lightweight contract-layer tests (no full game boot).
enable_testing()
add_executable(EngineHooksTests
    Tests/EngineHooksTests.cpp
    Source/Geist/Config.cpp
    Source/Geist/ScriptingSystem.cpp
    Source/Geist/SoundSystem.cpp
)
target_include_directories(EngineHooksTests PRIVATE
    ThirdParty/lua/src
    ${RAYLIB_INCLUDE_DIR}
)
target_link_libraries(EngineHooksTests PRIVATE lua)
if(UNIX AND NOT APPLE)
    target_link_libraries(EngineHooksTests PRIVATE m ${CMAKE_DL_LIBS})
endif()
add_test(NAME EngineHooksTests COMMAND EngineHooksTests)

add_executable(UsecodeArgsTests
    Tests/UsecodeArgsTests.cpp
    Source/U7UsecodeArgs.cpp
)
target_include_directories(UsecodeArgsTests PRIVATE
    Source
    ThirdParty/lua/src
)
target_link_libraries(UsecodeArgsTests PRIVATE lua)
if(UNIX AND NOT APPLE)
    target_link_libraries(UsecodeArgsTests PRIVATE m ${CMAKE_DL_LIBS})
endif()
if(NOT APPLE)
    set_target_properties(UsecodeArgsTests PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/Redist"
        RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_CURRENT_SOURCE_DIR}/Redist"
        RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_CURRENT_SOURCE_DIR}/Redist"
    )
endif()
add_test(NAME UsecodeArgsTests COMMAND UsecodeArgsTests)

# Build configuration specific definitions
target_compile_definitions(ScriptTests PRIVATE
    $<$<CONFIG:Debug>:DEBUG_MODE>
    $<$<CONFIG:Release>:RELEASE_MODE>
)

target_link_libraries(ScriptTests PRIVATE
    lua
    raylib
)

target_include_directories(ScriptTests PRIVATE
    Source
    Source/Geist
    ${RAYLIB_EXTERNAL_INCLUDE}
)

# Windows-specific dependencies
if(WIN32)
    target_link_libraries(ScriptTests PRIVATE winmm)
endif()

# Set working directory for running tests
if(WIN32)
    # Visual Studio debugger working directory and args
    set_target_properties(ScriptTests PROPERTIES
        VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/Redist"
        VS_DEBUGGER_COMMAND_ARGUMENTS "--execute"
    )
elseif(NOT APPLE)
    # On Linux/Unix, set runtime output directory to Redist
    set_target_properties(ScriptTests PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/Redist"
        RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_CURRENT_SOURCE_DIR}/Redist"
        RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_CURRENT_SOURCE_DIR}/Redist"
    )
endif()

# NPC path planner tests on a synthetic town (no window, assets or game data).
add_executable(PathfindingTests
    Tests/PathfindingTests.cpp
    ${TEST_SOURCES}
)
target_link_libraries(PathfindingTests PRIVATE
    lua
    raylib
)
target_include_directories(PathfindingTests PRIVATE
    Source
    Source/Geist
    ${RAYLIB_EXTERNAL_INCLUDE}
)
if(WIN32)
    target_link_libraries(PathfindingTests PRIVATE winmm)
endif()
add_test(NAME PathfindingTests COMMAND PathfindingTests)

# Save/load tests on a synthetic world (no window, assets or game data).
add_executable(SaveTests
    Tests/SaveTests.cpp
    ${TEST_SOURCES}
)
target_link_libraries(SaveTests PRIVATE
    lua
    raylib
)
target_include_directories(SaveTests PRIVATE
    Source
    Source/Geist
    ${RAYLIB_EXTERNAL_INCLUDE}
)
if(WIN32)
    target_link_libraries(SaveTests PRIVATE winmm)
endif()
add_test(NAME SaveTests COMMAND SaveTests)

# ============================================================================
# Ghost GUI Editor (Standalone Tool)
# ============================================================================
set(GHOST_SOURCES
    Source/Ghost/Main.cpp
    Source/Ghost/GhostState.cpp
    Source/Ghost/ColorPickerState.cpp
    Source/Ghost/SpritePickerState.cpp
    Source/Ghost/FileChooserState.cpp
    Source/Ghost/GhostSerializer.cpp
    Source/Ghost/GhostWindow.cpp
)

set(GHOST_GEIST_SOURCES
    Source/Geist/Config.cpp
    Source/Geist/Engine.cpp
    Source/Geist/Globals.cpp
    Source/Geist/Gui.cpp
    Source/Geist/GuiElements.cpp
    Source/Geist/InputSystem.cpp
    Source/Geist/IO.cpp
    Source/Geist/Logging.cpp
    Source/Geist/Primitives.cpp
    Source/Geist/RaylibModel.cpp
    Source/Geist/ResourceManager.cpp
    Source/Geist/ScriptingSystem.cpp
    Source/Geist/SoundSystem.cpp
    Source/Geist/StateMachine.cpp
)

add_executable(Ghost WIN32
    ${GHOST_SOURCES}
    ${GHOST_GEIST_SOURCES}
    $<$<PLATFORM_ID:Windows>:Ghost/ghost.rc>
)

# Organize files into virtual folders in Visual Studio
source_group("Ghost" FILES ${GHOST_SOURCES})
source_group("Geist" FILES ${GHOST_GEIST_SOURCES})

# Build configuration specific definitions
target_compile_definitions(Ghost PRIVATE
    $<$<CONFIG:Debug>:DEBUG_MODE>
    $<$<CONFIG:Release>:RELEASE_MODE>
)

# Link dependencies
target_link_libraries(Ghost PRIVATE
    raylib
    lua
)

# Additional include directories
target_include_directories(Ghost PRIVATE
    Source
    Source/Geist
    ${RAYLIB_EXTERNAL_INCLUDE}
)

# Windows-specific dependencies
if(WIN32)
    target_link_libraries(Ghost PRIVATE winmm)
    # Use main() entry point instead of WinMain for GUI app
    set_target_properties(Ghost PROPERTIES
        LINK_FLAGS "/ENTRY:mainCRTStartup"
    )
endif()

# Set working directory for Ghost editor
if(WIN32)
    # Visual Studio debugger working directory - use Redist so Ghost can find its files
    set_target_properties(Ghost PROPERTIES
        VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/Redist"
    )
    # Copy executable to Redist folder
    add_custom_command(TARGET Ghost POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:Ghost> "${CMAKE_CURRENT_SOURCE_DIR}/Redist/"
        COMMENT "Copying Ghost executable to Redist folder"
    )
elseif(NOT APPLE)
    # On Linux/Unix, set runtime output directory to Redist so Ghost can find its files
    set_target_properties(Ghost PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/Redist"
        RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_CURRENT_SOURCE_DIR}/Redist"
        RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_CURRENT_SOURCE_DIR}/Redist"
    )
endif()

# Linux desktop integration
if(UNIX AND NOT APPLE)
    # Install desktop file
    install(FILES Ghost/ghost.desktop
            DESTINATION share/applications)

    # Install icon
    install(FILES Ghost/ghost.png
            DESTINATION share/icons/hicolor/256x256/apps)

    # Install executable
    install(TARGETS Ghost
            RUNTIME DESTINATION bin)
endif()
