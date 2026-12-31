///////////////////////////////////////////////////////////////////////////
//
// Name:     MAIN.CPP
// Author:   Anthony Salter
// Date:     2/03/05
// Purpose:  Contains the entry point for the program.
//
///////////////////////////////////////////////////////////////////////////

#include "Geist/Globals.h"
#include "Geist/Engine.h"
#include "Geist/ResourceManager.h"
#include "Geist/StateMachine.h"
#include "Geist/Primitives.h"
#include "Geist/GuiManager.h"
#include "Geist/ScriptingSystem.h"
#include "Geist/SoundSystem.h"
#include "Geist/Logging.h"
#include "raylib.h"
#include "U7Globals.h"
#include "U7LuaFuncs.h"
#include "U7Localization.h"
#include "MainState.h"
#include "TitleState.h"
#include "OptionsState.h"
#include "LoadingState.h"
#include "ShapeEditorState.h"
#include "ConversationState.h"
#include "CombatState.h"
#include "ScriptRenameState.h"
#include "LoadSaveState.h"
#include "AskState.h"
#include "PatreonVillageState.h"
#include "PatreonParadeState.h"
#include "ObjectFinderState.h"
#include "ObjectEditorState.h"
#include "InitialSetupState.h"
#include "ShapeData.h"
#include "GumpManager.h"
#include "U7SpriteEffects.h"
#include "VRSystem.h"
#include <string>
#include <sstream>
#include <memory>
#include <filesystem>

#include "rlgl.h"

#define RLGL_IMPLEMENTATION
#define RLGL_SOFT_RENDER

#ifdef _WIN32
// Forward declare Windows types and functions we need
typedef void* HWND;
typedef void* HICON;
typedef void* HMODULE;
typedef void* HINSTANCE;
#ifdef _WIN64
typedef long long LONG_PTR;
#else
typedef long LONG_PTR;
#endif
typedef LONG_PTR LRESULT;
typedef LONG_PTR LPARAM;
typedef unsigned int UINT;

#define MAKEINTRESOURCE(i) ((char*)((unsigned long long)((unsigned short)(i))))
#define WM_SETICON 0x0080
#define ICON_SMALL 0
#define ICON_BIG 1
#define IMAGE_ICON 1
#define LR_DEFAULTSIZE 0x0040
#define LR_SHARED 0x8000

extern "C" {
	__declspec(dllimport) HWND __stdcall GetActiveWindow(void);
	__declspec(dllimport) HICON __stdcall LoadIconA(HINSTANCE hInstance, const char* lpIconName);
	__declspec(dllimport) HMODULE __stdcall GetModuleHandleA(const char* lpModuleName);
	__declspec(dllimport) LRESULT __stdcall SendMessageA(HWND hWnd, UINT Msg, LPARAM wParam, LPARAM lParam);
}

#define LoadIcon LoadIconA
#define GetModuleHandle GetModuleHandleA
#define SendMessage SendMessageA
#endif

using namespace std;
using namespace std::filesystem;

// Geist's sound and scripting systems don't know about U7 objects or the
// camera; give them what they need from the game world.
static void InstallEngineHooks()
{
   SoundSystemHooks soundHooks;
   soundHooks.getListenerCamera = []() { return g_camera; };
   soundHooks.getListenerYaw = []() { return g_cameraRotation; };
   soundHooks.getObjectPosition = [](int objectId, Vector3& outPos)
   {
      U7Object* obj = GetObjectFromID(objectId);
      if (!obj)
         return false;
      outPos = obj->m_Pos;
      return true;
   };
   soundHooks.isObjectDead = [](int objectId)
   {
      U7Object* obj = GetObjectFromID(objectId);
      return obj && obj->GetIsDead();
   };
   soundHooks.isObjectOnScreen = [](int objectId)
   {
      for (U7Object* obj : g_sortedVisibleObjects)
      {
         if (obj && obj->m_ID == objectId)
            return true;
      }
      return false;
   };
   soundHooks.onInstrumentStarted = [](int objectId)
   {
      if (g_SpriteEffectSystem)
         g_SpriteEffectSystem->StartInstrumentNotesOnObject(objectId);
   };
   soundHooks.onInstrumentStopped = [](int objectId)
   {
      if (g_SpriteEffectSystem)
         g_SpriteEffectSystem->StopInstrumentNotesOnObject(objectId);
   };
   g_SoundSystem->SetHooks(std::move(soundHooks));

   // Don't resume activity scripts for NPCs far from the camera (in tiles).
   g_ScriptingSystem->m_shouldDeferNpcResume = [](int npcId)
   {
      const float RESUME_DISTANCE_THRESHOLD = 50.0f;
      auto itNpc = g_NPCData.find(npcId);
      if (itNpc == g_NPCData.end() || !itNpc->second)
         return false;
      auto itObj = g_objectList.find(itNpc->second->m_objectID);
      if (itObj == g_objectList.end() || !itObj->second)
         return false;
      const U7Object* obj = itObj->second.get();
      float dist = Vector2Distance({ obj->m_Pos.x, obj->m_Pos.z }, { g_camera.target.x, g_camera.target.z });
      return dist > RESUME_DISTANCE_THRESHOLD;
   };
}

// Every path in the game ("Data/...", "Images/...") is relative to the folder
// the game runs in. Some ways of starting it run it somewhere else: double-
// clicking it in the Mac's Finder runs it in the home folder. If the game's
// files aren't in the current folder but are next to the executable, move there.
// The current folder comes first so a build kept elsewhere can run from Redist.
static void EnterGameFolder()
{
   std::error_code error;
   if (exists("Data/engine.cfg", error))
      return;

   const path gameFolder = GetApplicationDirectory();
   if (exists(gameFolder / "Data/engine.cfg", error))
      current_path(gameFolder, error);
}

int main(int argv, char** argc)
{
   int exitCode = 0;
   try
   {
      EnterGameFolder();
      VR::ParseCommandLine(argv, argc);
      g_Engine = make_unique<Engine>();
      g_Engine->Init("Data/engine.cfg");
      InstallEngineHooks();

      // Set window icon - EXACT copy of Ghost's working code
      #ifdef _WIN32
      HWND hwnd = GetActiveWindow();
      if (hwnd)
      {
         // Load icon from exe resources (ID 1 is what we used in u7revisited.rc)
         HICON hIcon = LoadIcon(GetModuleHandle(NULL), MAKEINTRESOURCE(1));
         if (hIcon)
         {
            SendMessage(hwnd, WM_SETICON, ICON_BIG, (LPARAM)hIcon);
            SendMessage(hwnd, WM_SETICON, ICON_SMALL, (LPARAM)hIcon);
            Log("Window icon set successfully");
         }
         else
         {
            Log("ERROR: Failed to load icon from resources");
         }
      }
      else
      {
         Log("ERROR: Failed to get window handle for icon");
      }
      #else
      // On Linux, load icon from file using raylib
      Image icon = LoadImage("Redist/Images/u7_logo.png");
      if (icon.data != nullptr)
      {
         SetWindowIcon(icon);
         UnloadImage(icon);
         Log("Window icon set successfully");
      }
      else
      {
         Log("ERROR: Failed to load icon from file");
      }
      #endif

      g_alphaDiscard = LoadShader(NULL, "Data/Shaders/alphaDiscard.fs");
      g_alphaDiscardCutoffLoc = GetShaderLocation(g_alphaDiscard, "alphaCutoff");
      {
         float defaultCutoff = 0.5f;
         if (g_alphaDiscardCutoffLoc >= 0)
            SetShaderValue(g_alphaDiscard, g_alphaDiscardCutoffLoc, &defaultCutoff, SHADER_UNIFORM_FLOAT);
      }
      {
         // Resolve next to the executable so CLion/cwd quirks don't silently
         // leave g_u7GlassShader.id == 0 (which skips the glass pass entirely).
         const std::string glassPath =
            std::string(GetApplicationDirectory()) + "Data/Shaders/u7Glass.fs";
         // When the file is missing or doesn't compile, LoadShader returns raylib's
         // default shader, not id 0.
         auto glassLoadFailed = []()
         {
            return g_u7GlassShader.id == 0 || g_u7GlassShader.id == rlGetShaderIdDefault();
         };
         g_u7GlassShader = LoadShader(NULL, glassPath.c_str());
         if (glassLoadFailed())
            g_u7GlassShader = LoadShader(NULL, "Data/Shaders/u7Glass.fs");
         if (glassLoadFailed())
            g_u7GlassShader = Shader{};
         else
         {
            g_u7GlassSaturationLoc = GetShaderLocation(g_u7GlassShader, "glassSaturation");
            g_u7GlassCoverageLoc = GetShaderLocation(g_u7GlassShader, "glassCoverage");
            g_u7GlassBrightnessLoc = GetShaderLocation(g_u7GlassShader, "glassBrightness");
         }
         if (g_u7GlassShader.id == 0)
            Log("ERROR: Failed to load u7Glass.fs — translucent windows will skip gel pass");
         else
            Log("u7Glass shader loaded (id=" + std::to_string(g_u7GlassShader.id) + ")");
      }
      g_worldDefaultShader = LoadShader(NULL, "Data/Shaders/worldDefault.fs");
      if (g_worldDefaultShader.id == 0)
         Log("ERROR: Failed to load worldDefault.fs; cuboids and meshes get no Avatar cutaway");
      g_cuboidShader = LoadShader("Data/Shaders/cuboid.vs", "Data/Shaders/worldDefault.fs");
      // Keyhole transparency (Avatar cutaway): saved from the Options screen, default on.
      g_cutawayEnabled = !g_Engine->m_EngineConfig.HasNumber("keyhole_transparency")
         || g_Engine->m_EngineConfig.GetNumber("keyhole_transparency") != 0.0f;
      g_cuboidTexCoordsLoc = GetShaderLocation(g_cuboidShader, "cuboidTexCoords");
      g_cuboidFaceLightLoc = GetShaderLocation(g_cuboidShader, "cuboidFaceLight");
      g_paletteShader = LoadShader(NULL, "Data/Shaders/paletteLookup.fs");
      // texture1 is auto-bound as SHADER_LOC_MAP_SPECULAR by LoadShader; keep explicit loc for billboards
      g_paletteSamplerLoc = g_paletteShader.locs[SHADER_LOC_MAP_SPECULAR];
      if (g_paletteSamplerLoc < 0)
      {
         g_paletteSamplerLoc = GetShaderLocation(g_paletteShader, "texture1");
      }

      g_flatLitShader = LoadShader("Data/Shaders/flatLit.vs", "Data/Shaders/flatLit.fs");
      g_flatLitPaletteShader = LoadShader("Data/Shaders/flatLit.vs", "Data/Shaders/flatLitPalette.fs");
      if (g_flatLitShader.id == 0 || g_flatLitPaletteShader.id == 0)
         Log("ERROR: Failed to load flatLit shaders; ground flats fall back to one light level");

      g_meshIdShader = LoadShader(NULL, "Data/Shaders/meshId.fs");
      g_meshIdAlphaCutoffLoc = GetShaderLocation(g_meshIdShader, "alphaCutoff");
      {
         float defaultCutoff = 0.5f;
         if (g_meshIdAlphaCutoffLoc >= 0)
            SetShaderValue(g_meshIdShader, g_meshIdAlphaCutoffLoc, &defaultCutoff, SHADER_UNIFORM_FLOAT);
      }
      g_meshOutlineShader = LoadShader(NULL, "Data/Shaders/meshOutline.fs");
      // Same binding path as paletteLookup (texture1 → MAP_SPECULAR).
      g_meshOutlineIdSamplerLoc = g_meshOutlineShader.locs[SHADER_LOC_MAP_SPECULAR];
      if (g_meshOutlineIdSamplerLoc < 0)
         g_meshOutlineIdSamplerLoc = GetShaderLocation(g_meshOutlineShader, "texture1");
      g_meshOutlineResolutionLoc = GetShaderLocation(g_meshOutlineShader, "resolution");
      g_meshOutlineThicknessLoc = GetShaderLocation(g_meshOutlineShader, "outlineThickness");
      g_meshOutlineThickness = 0.85f;
      g_meshOutlineSystemReady = (g_meshIdShader.id > 0 && g_meshOutlineShader.id > 0);

      rlDisableBackfaceCulling();
      rlEnableDepthTest();

      g_cameraDistance = 26;
      g_cameraRotation = 0.0f;

      //  Pick a random initial location
      g_VitalRNG = make_unique<RNG>();
      int seed = (unsigned int)time(NULL);
      g_VitalRNG->SeedRNG(seed);
      int x = 0;

      switch (x)
      {
         case 0: //  Starting Location
			   g_camera.target = Vector3{ 1071.0f, 0.0f, 2209.0f };
			   break;

         case 1: //  Museum
            g_camera.target = Vector3{ 896.0f, 0.0f, 1328.0f };
            break;

         case 2: //  Moongate
            g_camera.target = Vector3{ 1025.0f, 0.0f, 2433.0f };
            break;

         case 3:
            g_camera.target = Vector3{ 294.0f, 0.0f, 1675.0f };
			   break;

         case 4:
            g_camera.target = Vector3{ 2192.0f, 0.0f, 1487.0f };
            break;

         case 5:
            g_camera.target = Vector3{ 1549.0f, 0.0f, 1287.0f };
            break;

         case 6:
            g_camera.target = Vector3{ 1064.0f, 0.0f, 2247.0f };
            break;

         case 7:
            g_camera.target = Vector3{ 965.0f, 0.0f, 2291.0f };
            break;

         case 8: // Greenhouse
            g_camera.target = Vector3{ 2272.0f, 0.0f, 2406.0f };
            break;

         case 9: // Throne room
            g_camera.target = Vector3{ 939.0f, 0.0f, 1147.0f };
            break;

         case 10: // Skara Brae Inn
            g_camera.target = Vector3{ 389.0f, 0.0f, 1646.0f };
            break;

         default:
            g_camera.target = Vector3{ 1071.0f, 0.0f, 2209.0f };
            break;
      }

      g_Player = make_unique<U7Player>();

      g_camera.position = Vector3Add(g_camera.target, Vector3{ g_cameraDistance, g_cameraDistance, g_cameraDistance });
      g_camera.up = Vector3 { 0.0f, 1.0f, 0.0f };
      g_camera.fovy = OverheadViewHeight();
      g_camera.projection = CAMERA_ORTHOGRAPHIC;

      //  Initialize globals
      g_defaultCursor = g_ResourceManager->GetTexture("Images/pointer.png");
      g_combatCursor = g_ResourceManager->GetTexture("Images/combatpointer.png");
      g_Cursor = g_defaultCursor;
      g_objectSelectCursor = g_ResourceManager->GetTexture("Images/usepointer.png");

      // Create empty 1x1 transparent texture for empty equipment slots
      Image emptyImg = GenImageColor(1, 1, Color{0, 0, 0, 0}); // Fully transparent
      g_EmptyTexture = new Texture(LoadTextureFromImage(emptyImg));
      UnloadImage(emptyImg);

      g_DrawScale = g_Engine->m_DrawScale;

      U7Localization::Init();
      g_ResourceManager->m_TexturePathResolver = U7Localization::LocalizedPath;
      const std::vector<int>& fontCodepoints = U7Localization::FontCodepoints();
      auto loadUiFont = [&fontCodepoints](const char* path, int size)
      {
         const std::string localized = U7Localization::LocalizedPath(path);
         return LoadFontEx(localized.c_str(), size, const_cast<int*>(fontCodepoints.data()), int(fontCodepoints.size()));
      };

      float baseFontSize = 9;
      const char* fontPath = "Data/Fonts/softsquare.ttf";
      const char* babyfontPath = "Data/Fonts/birdseed.ttf";

      g_fontSize = baseFontSize * int(g_DrawScale);
      Font font = loadUiFont(fontPath, g_fontSize);
      g_Font = make_shared<Font>(font);

      Font smallFont = loadUiFont(fontPath, baseFontSize);
      g_SmallFont = make_shared<Font>(smallFont);

      const char* conversationFontPath = "Data/Fonts/lantern.ttf"; float conversationFontSize = 18;
      //const char* conversationFontPath = "Data/Fonts/magicbook.ttf"; float conversationFontSize = 24;
      //const char* conversationFontPath = "Data/Fonts/curse.ttf"; float conversationFontSize = 28;
      //const char* conversationFontPath = "Data/Fonts/softsquare.ttf"; float conversationFontSize = 18;
      Font conversationFont = loadUiFont(conversationFontPath, conversationFontSize);
      g_ConversationFont = make_shared<Font>(conversationFont);
      Font conversationSmallFont = loadUiFont(babyfontPath, 22);
      g_ConversationSmallFont = make_shared<Font>(conversationSmallFont);

      const char* guiFontPath = "Data/Fonts/babyblocks.ttf"; float guiFontSize = 8;
      Font guiFont = loadUiFont(guiFontPath, guiFontSize);
      g_guiFont = make_shared<Font>(guiFont);


      // World renders at native window resolution for detail + thin screen-space outlines.
      // GUI stays at virtual renderres (640×360, wider or taller on other screen shapes).
      const int worldW = (int)roundf(g_Engine->m_ScreenWidth * g_Engine->m_WorldDetail);
      const int worldH = (int)roundf(g_Engine->m_ScreenHeight * g_Engine->m_WorldDetail);
      const int guiW = (int)g_Engine->m_RenderWidth;
      const int guiH = (int)g_Engine->m_RenderHeight;

      g_renderTarget = LoadRenderTexture(worldW, worldH);
      SetTextureFilter(g_renderTarget.texture, RL_TEXTURE_FILTER_ANISOTROPIC_4X);
      g_meshIdTarget = LoadRenderTexture(worldW, worldH);
      SetTextureFilter(g_meshIdTarget.texture, TEXTURE_FILTER_POINT);
      g_pixelRenderTarget = LoadRenderTexture(guiW, guiH);
      SetTextureFilter(g_pixelRenderTarget.texture, TEXTURE_FILTER_POINT);
      g_guiRenderTarget = LoadRenderTexture(guiW, guiH);
      SetTextureFilter(g_guiRenderTarget.texture, RL_TEXTURE_FILTER_ANISOTROPIC_4X);

      g_VitalRNG = make_unique<RNG>();
      g_VitalRNG->SeedRNG(7777);
      g_NonVitalRNG = make_unique<RNG>();
      // Wall-clock seed, never 0: GetTime() is milliseconds since the window
      // opened, which can still be 0 here, and a 0 seed leaves the generator
      // returning 0 forever (every egg roll passing, every pick the same).
      {
         unsigned int seed = (unsigned int)time(NULL) ^ (unsigned int)(GetTime() * 1000.0);
         g_NonVitalRNG->SeedRNG(seed != 0 ? seed : 1u);
      }

      Log("Creating terrain.");
      g_Terrain = make_unique<Terrain>();

      //  Create GUI elements
      g_Borders.push_back(make_unique<Sprite>(g_ResourceManager->GetTexture("Images/GUI/guielements.png", false), 0, 0, 2, 2));
      g_Borders.push_back(make_unique<Sprite>(g_ResourceManager->GetTexture("Images/GUI/guielements.png", false),  2, 0, 2, 2));
      g_Borders.push_back(make_unique<Sprite>(g_ResourceManager->GetTexture("Images/GUI/guielements.png", false), 4, 0, 2, 2));
      g_Borders.push_back(make_unique<Sprite>(g_ResourceManager->GetTexture("Images/GUI/guielements.png", false),  0, 2, 2, 2));
      g_Borders.push_back(make_unique<Sprite>(g_ResourceManager->GetTexture("Images/GUI/guielements.png", false),  2, 2, 2, 2));
      g_Borders.push_back(make_unique<Sprite>(g_ResourceManager->GetTexture("Images/GUI/guielements.png", false),  4, 2, 2, 2));
      g_Borders.push_back(make_unique<Sprite>(g_ResourceManager->GetTexture("Images/GUI/guielements.png", false), 0, 4, 2, 2));
      g_Borders.push_back(make_unique<Sprite>(g_ResourceManager->GetTexture("Images/GUI/guielements.png", false),  2, 4, 2, 2));
      g_Borders.push_back(make_unique<Sprite>(g_ResourceManager->GetTexture("Images/GUI/guielements.png", false), 4, 4, 2, 2));

      g_ConversationBorders.push_back(make_unique<Sprite>(g_ResourceManager->GetTexture("Images/GUI/guielements.png", false), 0, 28, 8, 8));
      g_ConversationBorders.push_back(make_unique<Sprite>(g_ResourceManager->GetTexture("Images/GUI/guielements.png", false), 8, 28, 8, 8));
      g_ConversationBorders.push_back(make_unique<Sprite>(g_ResourceManager->GetTexture("Images/GUI/guielements.png", false), 16, 28, 8, 8));
      g_ConversationBorders.push_back(make_unique<Sprite>(g_ResourceManager->GetTexture("Images/GUI/guielements.png", false), 0, 36, 8, 8));
      g_ConversationBorders.push_back(make_unique<Sprite>(g_ResourceManager->GetTexture("Images/GUI/guielements.png", false), 8, 36, 8, 8));
      g_ConversationBorders.push_back(make_unique<Sprite>(g_ResourceManager->GetTexture("Images/GUI/guielements.png", false), 16, 36, 8, 8));
      g_ConversationBorders.push_back(make_unique<Sprite>(g_ResourceManager->GetTexture("Images/GUI/guielements.png", false), 0, 42, 8, 8));
      g_ConversationBorders.push_back(make_unique<Sprite>(g_ResourceManager->GetTexture("Images/GUI/guielements.png", false), 8, 42, 8, 8));
      g_ConversationBorders.push_back(make_unique<Sprite>(g_ResourceManager->GetTexture("Images/GUI/guielements.png", false), 16, 42, 8, 8));

      g_InactiveButtonL = make_unique<Sprite>(g_ResourceManager->GetTexture("Images/GUI/guielements.png", false), 15, 0, 4, 12);
      g_InactiveButtonM = make_unique<Sprite>(g_ResourceManager->GetTexture("Images/GUI/guielements.png", false), 18, 0, 1, 12);
      g_InactiveButtonR = make_unique<Sprite>(g_ResourceManager->GetTexture("Images/GUI/guielements.png", false), 19, 0, 4, 12);
      g_ActiveButtonL = make_unique<Sprite>(g_ResourceManager->GetTexture("Images/GUI/guielements.png", false), 7, 0, 4, 12);
      g_ActiveButtonM = make_unique<Sprite>(g_ResourceManager->GetTexture("Images/GUI/guielements.png", false), 10, 0, 1, 12);
      g_ActiveButtonR = make_unique<Sprite>(g_ResourceManager->GetTexture("Images/GUI/guielements.png", false), 11, 0, 4, 12);

      g_ShapeButtonL = make_unique<Sprite>(g_ResourceManager->GetTexture("Images/GUI/guielements.png", false), 30, 0, 3, 12);
      g_ShapeButtonM = make_unique<Sprite>(g_ResourceManager->GetTexture("Images/GUI/guielements.png", false), 33, 0, 4, 12);
      g_ShapeButtonR = make_unique<Sprite>(g_ResourceManager->GetTexture("Images/GUI/guielements.png", false), 37, 0, 3, 12);

      g_LeftArrow = make_unique<Sprite>(g_ResourceManager->GetTexture("Images/GUI/guielements.png", false), 67, 0, 8, 9);
      g_RightArrow = make_unique<Sprite>(g_ResourceManager->GetTexture("Images/GUI/guielements.png", false), 76, 0, 8, 9);

      g_gumpBackground = make_unique<Sprite>(g_ResourceManager->GetTexture("Images/GUI/gumps.png", false), 166, 177, 145, 102);

      //g_gumpCheckmarkUp = make_unique<Sprite>(g_ResourceManager->GetTexture("Images/GUI/gumps.png", false), 334, 12, 21, 21);
      //g_gumpCheckmarkDown = make_unique<Sprite>(g_ResourceManager->GetTexture("Images/GUI/gumps.png", false), 334, 52, 21, 21);
      g_gumpCheckmarkUp = make_unique<Sprite>(g_ResourceManager->GetTexture("Images/GUI/biggumps.png", false), 501, 18, 32, 32);
      g_gumpCheckmarkDown = make_unique<Sprite>(g_ResourceManager->GetTexture("Images/GUI/biggumps.png", false), 501, 78, 32, 32);

      g_gumpNumberBarBackground = make_unique<Sprite>(g_ResourceManager->GetTexture("Images/GUI/gumps.png", false), 489, 176, 133, 21);
      g_gumpNumberBarMarker = make_unique<Sprite>(g_ResourceManager->GetTexture("Images/GUI/gumps.png", false), 625, 175, 10, 10);
      g_gumpNumberBarRightArrow = make_unique<Sprite>(g_ResourceManager->GetTexture("Images/GUI/gumps.png", false), 638, 175, 10, 10);
      g_gumpNumberBarLeftArrow = make_unique<Sprite>(g_ResourceManager->GetTexture("Images/GUI/gumps.png", false), 651, 175, 10, 10);

      g_XButton = make_unique<Sprite>(g_ResourceManager->GetTexture("Images/GUI/guielements.png", false), 128, 0, 20, 20);
      g_GitHubButton = make_unique<Sprite>(g_ResourceManager->GetTexture("Images/GUI/guielements.png", false), 148, 0, 16, 16);

      Image image = LoadImage("Images/GUI/gumps.png");
      // Stats panel frame with no text in it, so the labels can be drawn (and localized) in code.
      g_statsBackground = make_shared<Texture2D>(LoadTextureFromImage(ImageFromImage(image, {219, 758, 105, 136})));
      UnloadImage(image);

      // Stats-panel status icons (GUMPS.VGA shape 28 / Exult "gumps/statatts").
      g_statAttsIconsLoaded = true;
      for (int i = 0; i < kStatAttsIconCount; ++i)
      {
         const std::string path = "Images/GUI/statatts/" + std::to_string(i) + ".png";
         if (FileExists(path.c_str()))
         {
            g_statAttsIcons[i] = LoadTexture(path.c_str());
         }
         else
         {
            g_statAttsIconsLoaded = false;
            Log("Missing status icon: " + path);
         }
      }

      g_CuboidModel = nullptr;

      //  Initialize scripts

      string directoryPath("Data/Scripts");
      g_ScriptingSystem->LoadScript(U7Localization::LocalizedPath(directoryPath + "/global_flags_and_constants.lua"));
      g_ScriptingSystem->LoadScript(U7Localization::LocalizedPath(directoryPath + "/u7_engine_api.lua"));

      for (const auto& entry : directory_iterator(directoryPath))
      {
         if (entry.is_regular_file())
         {
            std::string ext = entry.path().extension().string();

            if (ext == ".lua")
            {
               std::string filepath = entry.path().string();
               std::string filename = entry.path().filename().string();

               // Skip files we already loaded explicitly (compat_aliases is
               // loaded after RegisterAllLuaFunctions so wrappers stick).
               if (filename == "global_flags_and_constants.lua" ||
                  filename == "u7_engine_api.lua" ||
                  filename == "compat_aliases.lua")
               {
                  continue;
               }

               g_ScriptingSystem->LoadScript(U7Localization::LocalizedPath(filepath));
            }
         }
      }

      g_ScriptingSystem->SortScripts();

      RegisterAllLuaFunctions();

      // Decompiled-script name/arity compatibility (must load after C++ registrations).
      g_ScriptingSystem->LoadScript(U7Localization::LocalizedPath(directoryPath + "/compat_aliases.lua"));

      //  Make walk frames
		//g_ResourceManager->GetTexture("Images/VillagerWalkFixed.png", false);

		Image frames = LoadImage("Images/VillagerWalkFixed.png");

      g_scheduleTime = 0;
      g_hour = 0;
      g_minute = 0;
		g_secsPerMinute = 1.0f;

      for(int i = 0; i < 8; i++)
      {
         std::vector<Texture> thisVector;
			thisVector.resize(8);
			g_walkFrames.push_back(thisVector);
		}

      for(int i = 0; i < 8; i++)
      {
         for(int j = 0; j < 8; j++)
         {
				Image img = ImageFromImage(frames, Rectangle{j * 128.0f, i * 128.0f, 128, 128});
            g_walkFrames[i][j] = LoadTextureFromImage(img);
				UnloadImage(img);
         }
		}

      g_gumpManager = make_unique<GumpManager>();

      //  Initialize states
      Log("Initializing states.");
      State* _titleState = new TitleState;
      _titleState->Init("engine.cfg");
      g_StateMachine->RegisterState(STATE_TITLESTATE, _titleState, "TITLE_STATE");

      State* _mainState = new MainState;
      g_mainState = dynamic_cast<MainState*>(_mainState);
      _mainState->Init("engine.cfg");
      g_StateMachine->RegisterState(STATE_MAINSTATE, _mainState, "MAIN_STATE");

      State* _optionsState = new OptionsState;
      _optionsState->Init("engine.cfg");
      g_StateMachine->RegisterState(STATE_OPTIONSSTATE, _optionsState, "OPTIONS_STATE");

      State* loadingState = new LoadingState;
      loadingState->Init("engine.cfg");
      g_StateMachine->RegisterState(STATE_LOADINGSTATE, loadingState, "LOADING_STATE");

      State* shapeEditorState = new ShapeEditorState;
      shapeEditorState->Init("engine.cfg");
      g_StateMachine->RegisterState(STATE_SHAPEEDITORSTATE, shapeEditorState, "SHAPE_EDITOR_STATE");

      ConversationState* conversationState = new ConversationState;
      g_ConversationState = conversationState;
      conversationState->Init("engine.cfg");
      g_StateMachine->RegisterState(STATE_CONVERSATIONSTATE, conversationState, "CONVERSATION_STATE");

      // Combat is a MainState mode (g_isCombatMode), not a pushed state.

      ScriptRenameState* scriptRenameState = new ScriptRenameState;
      scriptRenameState->Init("engine.cfg");
      g_StateMachine->RegisterState(STATE_SCRIPTRENAMESTATE, scriptRenameState, "SCRIPT_RENAME_STATE");

      LoadSaveState* loadSaveState = new LoadSaveState;
      loadSaveState->Init("engine.cfg");
      g_StateMachine->RegisterState(STATE_LOADSAVESTATE, loadSaveState, "LOAD_SAVE_STATE");

      AskState* askExitState = new AskState;
      askExitState->SetGhostFile("GUI/ask_exit.ghost");
      askExitState->SetYesCallback([]() { g_Engine->m_Done = true; });
      askExitState->Init("engine.cfg");
      g_StateMachine->RegisterState(STATE_ASKEXITSTATE, askExitState, "ASK_EXIT_STATE");

      AskState* askSaveState = new AskState;
      askSaveState->SetGhostFile("GUI/ask_save.ghost");
      // Callback will be set dynamically in LoadSaveState before pushing the state
      askSaveState->Init("engine.cfg");
      g_StateMachine->RegisterState(STATE_ASKSAVESTATE, askSaveState, "ASK_SAVE_STATE");

      PatreonVillageState* patreonVillageState = new PatreonVillageState;
      patreonVillageState->Init("engine.cfg");
      g_StateMachine->RegisterState(STATE_PATREONVILLAGESTATE, patreonVillageState, "PATREON_VILLAGE_STATE");

      PatreonParadeState* patreonParadeState = new PatreonParadeState;
      patreonParadeState->Init("engine.cfg");
      g_StateMachine->RegisterState(STATE_PATREONPARADESTATE, patreonParadeState, "PATREON_PARADE_STATE");

      ObjectFinderState* objectFinderState = new ObjectFinderState;
      objectFinderState->Init("engine.cfg");
      g_StateMachine->RegisterState(STATE_OBJECTFINDERSTATE, objectFinderState, "OBJECT_FINDER_STATE");

      ObjectEditorState* objectEditorState = new ObjectEditorState;
      objectEditorState->Init("engine.cfg");
      g_StateMachine->RegisterState(STATE_OBJECTEDITORSTATE, objectEditorState, "OBJECT_EDITOR_STATE");

      InitialSetupState* initialSetupState = new InitialSetupState;
      initialSetupState->Init("engine.cfg");
      g_StateMachine->RegisterState(STATE_INITIALSETUPSTATE, initialSetupState, "INITIAL_SETUP_STATE");

      // No original game files yet: find and copy them first.
      const std::string dataPath = g_Engine->m_EngineConfig.GetString("data_path");
      if (U7DataPresent(dataPath.empty() ? std::string("Data/U7") : dataPath))
         g_StateMachine->MakeStateTransition(STATE_LOADINGSTATE);
      else
         g_StateMachine->MakeStateTransition(STATE_INITIALSETUPSTATE);

      VR::Init();
      g_Engine->m_onDrawBegin = VR::BeginDraw;
      g_Engine->m_onDrawEnd = VR::EndDraw;

      Log("Starting main loop.");
      while (!g_Engine->m_Done)
      {
         VR::BeginFrame();
         g_Engine->Update();
         g_Engine->Draw();
         SettlePlasmaMoongate();
      }
   }

   catch (const string& error)
   {
      Log(error);
      exitCode = 1;
   }

   // Release aliases and notify game effects while hook targets and resources
   // are still alive, rather than relying on global destruction order.
   VR::Shutdown();
   if (g_SoundSystem)
      g_SoundSystem->Shutdown();
   ShutdownPlasmaMoongate();

   if (g_Engine)
   {
      g_Engine.reset();
   }

   return exitCode;
}
