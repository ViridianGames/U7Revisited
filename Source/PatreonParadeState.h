#ifndef _PatreonParadeState_H_
#define _PatreonParadeState_H_

#include "Geist/State.h"
#include "Geist/Gui.h"
#include "Geist/GuiManager.h"
#include "U7Object.h"
#include <set>
#include <string>
#include <vector>
#include <math.h>

class GuiManager;

// Non-playable showcase: NPCs, each named after a patron, march two abreast
// through Britain. The camera centers on one row at a time and both marchers
// in it bark their names, then it moves on to the next row.
//
// Lord British claps for them on the castle's north-west tower as they pass.
//
// The route ends inside the Royal Theater. There everyone takes a seat around
// the stage, where a band sits at its instruments with the Avatar to conduct.
// The camera zooms in on them, the screen goes dark, and it comes back at night
// in first person for a show modelled on the old Origin Systems intro: the
// orchestra tunes up, the conductor taps the baton four times, the music plays,
// the view tilts up, fireworks go off one by one and then all together, and the
// patrons' names fill the screen. Then it fades out and returns to the title.
// Esc does that at any point. (kSilhouettes in the .cpp: the theater by
// lamplight, or only the orchestra's silhouettes as in that intro.)
//
// The marchers, the band and Lord British are the world's own NPCs, so each one is recorded
// before the parade changes it and put back on exit, along with the theater
// itself (added furniture, doors, roof). A game started, loaded or entered in
// sandbox mode afterward finds the world as it was.
//
// Data files (in Redist/Data):
//   patrons.txt       one patron per line: "Name" or "Name, npcId"
//                     npcId picks which NPC's sprite the patron uses. Without
//                     one, the patron isn't in the parade.
//                     Lines starting with # are comments.
//   patrons_thanks.txt  the names on the final screen, one per line. Without it,
//                     the marchers' names.
//   parade_route.txt  one waypoint per line: "x z" (world tiles). The parade
//                     marches in straight lines from point to point and
//                     rounds the corners. The first point is where the
//                     lead row starts; everyone else lines up behind it
//                     along the first leg.
//                     Without the file, a built-in route is used.
//                     Its last point should be just inside the Royal
//                     Theater's east doors: the walk to the seats starts there.
//
// The finale's music is Audio/Music/patron_finale.ogg (or .mp3 or .wav), in
// Redist. The show is timed to it: see the cue times in the .cpp. Without the
// file, the original end credits music plays.
class PatreonParadeState : public State
{
public:
   PatreonParadeState() { m_DrawCursor = false; }
   ~PatreonParadeState();

   virtual void Init(const std::string& configfile);
   virtual void Shutdown();
   virtual void Update();
   virtual void Draw();

   virtual void OnEnter();
   virtual void OnExit();

   void FadeOut(float fadeTime);
   void FadeIn(float fadeTime);

   enum class FadeState
   {
      FADE_NONE = 0,
      FADE_OUT,
      FADE_IN
   };

   FadeState m_fadeState = FadeState::FADE_NONE;
   float m_fadeDuration = 0;
   float m_fadeTime = 0;
   unsigned char m_currentFadeAlpha = 255;

private:
   struct Patron
   {
      std::string name;
      int spriteNpc = -1; // -1: none chosen, so not in the parade
   };

   struct Marcher
   {
      U7Object* object = nullptr;
      std::string name;
      int row = 0;
      float lateral = 0.0f; // tiles right of the route line (negative = left)
      float height = 4.0f;  // of its picture, in tiles: its name goes above
      int seat = -1;                  // index in m_seats; -1: stands
      std::vector<Vector3> seatPath;  // from the end of the route to the seat
      bool seated = false;
   };

   // A chair in the theater.
   struct Seat
   {
      int objectId = -1;
      Vector3 pos = { 0, 0, 0 };
   };

   // An object the finale changed (a door), as it was before.
   struct SavedObject
   {
      int objectId = -1;
      int shape = 0;
      int frame = 0;
      Vector3 pos = { 0, 0, 0 };
   };

   enum class Finale
   {
      NOT_YET = 0, // marching, or walking to the seats
      ZOOM,        // everyone is seated: close in on the band, then go dark
      SHOW         // first person: the orchestra, fireworks, names
   };

   // Everything the parade changes on an NPC, as it was before.
   struct SavedNpc
   {
      int npcId = -1;

      // On the NPC's object.
      std::string name;
      Vector3 pos = { 0, 0, 0 };
      Vector3 dest = { 0, 0, 0 };
      Vector3 direction = { 0, 0, 0 };
      std::vector<Vector3> pathWaypoints;
      int currentWaypointIndex = 0;
      bool pathfindingPending = false;
      bool followingSchedule = false;
      bool isMoving = false;
      bool visible = true;
      int contactFieldLastTx = 0;
      int contactFieldLastTz = 0;
      NpcAnimAction animAction = NpcAnimAction::Stand;
      int animPhase = 0;
      float animTimer = 0.0f;
      bool animLooping = true;
      bool animPlaying = false;
      int animHitPhase = -1;
      bool animHitFired = false;
      float angle = 0.0f;
      float drawHeightOffset = 0.0f;
      bool hideHeldWeapon = false;
      bool frameOverridden = false;
      int overrideFrame = 0;
      int furnitureObjectId = -1;
      int claimedFurnitureId = -1;

      // On the NPC's record: its look. Loading a save doesn't reset these.
      std::vector<std::vector<Texture*>> walkTextures;
      bool walkTexturesUpright = false;
      NpcActionTextures actionTextures;
      NpcActionTextures sheetActionTextures;
   };

   void SaveNpc(int npcId);
   void RestoreNpcs();
   void LoadPatrons();
   void LoadThanks();
   void LoadRoute();
   void BuildRoutePath();
   void SetupMarchers();
   // Pick a free NPC, record it and give it the look of spriteNpc (0 or less:
   // its own look). -1 when there is none left.
   int BorrowNpc(int spriteNpc);
   // Stop whatever the NPC was doing.
   void HaltNpc(U7Object* obj);

   // Lord British, on top of the castle.
   void SetupLordBritish();
   void UpdateLordBritish(float dt);

   // The theater.
   void SetupTheater();
   void RestoreTheater();
   U7Object* AddProp(int shape, int frame, float x, float y, float z);
   void SetupBand();
   void AssignSeats();
   std::vector<Vector3> PathToSeat(Vector3 from, Vector3 seat) const;
   void OpenDoors();
   void TakeRoofOff();
   void SitDown(U7Object* obj, int chairId);

   // The finale.
   bool EveryoneSeated() const;
   void UpdateFinale(float dt);
   void StartShow();
   void UpdateShow(float dt);
   void UpdateConductor();
   void MakePlayingPoses();
   void DropPlayingPoses();
   void UpdatePlayers();
   // From a hand in a figure's sheet cell to the world, and a thin stick held
   // in it. angle: degrees; 0 right, 90 up.
   Vector3 DrawStick(Vector3 feet, float handX, float handY, float cell, float angle, float length, Color color) const;
   void DrawMallets() const;
   void DrawBackdrop();
   void DrawOrchestraOverFireworks();
   void DrawThanks();
   void LoadThanksFont();
   void DrawThanksNames();
   // Position and facing at a distance along the route. Before the start it
   // extends the first leg backward (the line-up); past the end it clamps.
   Vector3 RoutePointAt(float distance, Vector3* outDirection) const;
   // Center of a row's marchers.
   bool RowCenter(int row, Vector3& outCenter) const;
   int RowCount() const;
   // How far apart the rows must be so that nobody hides anybody else.
   void SpaceRows();
   // Tiles right of the route line at a distance along it: a marcher's own
   // lane, closing up toward the theater's door.
   float LateralAt(const Marcher& m, float distance) const;
   void UpdateMarchers(float dt);
   void WalkToSeat(Marcher& m, float distance, float dt);
   void UpdateFocus(float dt);
   void UpdateCamera(float dt);
   void PlaceCamera(Vector3 target, float view);

   // Tunables.
   // The march speed, in tiles per second, is whatever brings the front row to
   // the theater just after the last name (see OnEnter), within these limits.
   static constexpr float kMinMarchSpeed = 3.0f;
   static constexpr float kMaxMarchSpeed = 5.0f;
   static constexpr float kFrontSeconds = 4.0f;    // from the last name to the theater
   static constexpr float kRowSpacing = 4.0f;      // tiles between rows, at least (see SpaceRows)
   static constexpr float kMaxRowSpacing = 10.0f;
   static constexpr float kAbreastOffset = 4.0f;   // each marcher's distance from the center line
   static constexpr float kDoorOffset = 1.0f;      // the same, going through the theater's door
   static constexpr float kCloseUpFrom = 18.0f;    // rows close up between these distances
   static constexpr float kCloseUpTo = 4.0f;       // from the end of the route
   static constexpr float kCornerRadius = 12.0f; // less where the legs are too short; wide, or the inside lane bunches up
   static constexpr float kFocusSeconds = 4.0f;    // time on each row (split between its two names)
   static constexpr float kCameraFollowRate = 2.5f; // higher = snappier follow
   static constexpr float kTheaterView = 34.0f;    // view height (tiles) while everyone sits down
   static constexpr float kSettleSeconds = 1.5f;   // after the last one sits, before the zoom
   static constexpr float kZoomSeconds = 4.5f;
   static constexpr float kZoomView = 9.0f;        // view height at the end of the zoom
   static constexpr float kDarkSeconds = 1.2f;     // fade to black at the end of the zoom
   static constexpr float kShowFadeSeconds = 1.5f; // fade in on the first-person view
   static constexpr float kEndFadeSeconds = 2.0f;
   static constexpr float kEscFadeSeconds = 1.0f;  // Esc: back to the title early

   std::vector<Patron> m_patrons;
   std::vector<std::string> m_thanks;     // names on the final screen
   Font m_thanksFont = {};                // at the size that fits them all
   int m_thanksRows = 1;
   std::vector<Vector3> m_routeAnchors;   // from parade_route.txt
   std::vector<Vector3> m_routePath;      // the route the parade walks, corners rounded
   std::vector<Vector3> m_routeHeading;   // direction of travel at each path point
   std::vector<float> m_routeCumulative;  // distance at each path point
   float m_routeLength = 0.0f;

   std::vector<Marcher> m_marchers;
   std::vector<float> m_rowOffset;        // tiles from the front row back to each row
   std::vector<int> m_npcPool;            // NPCs that may lend their bodies
   std::set<int> m_usedNpcs;
   std::vector<SavedNpc> m_savedNpcs;

   U7Object* m_lordBritish = nullptr;
   float m_clapTime = 0.0f;

   std::vector<Seat> m_seats;
   std::vector<int> m_props;              // objects added for the finale
   unsigned int m_firstPropId = 0;        // the id counter before they were added
   std::vector<SavedObject> m_savedDoors;
   std::vector<int> m_hiddenRoof;         // roof objects to show again
   bool m_doorsOpen = false;
   bool m_roofOff = false;

   Finale m_finale = Finale::NOT_YET;
   float m_finaleTime = 0.0f;             // seconds in the current part
   float m_settleTime = 0.0f;
   Vector3 m_zoomFrom = { 0, 0, 0 };
   float m_zoomFromView = 0.0f;
   int m_nextBurst = 0;                   // index in the .cpp's list of bursts
   bool m_volleyFired = false;
   int m_conductorPose = 0;
   U7Object* m_conductor = nullptr;
   std::vector<U7Object*> m_onStage;      // the band, its instruments and chairs
   struct Player
   {
      U7Object* object = nullptr;
      int instrument = 0;                 // shape
      int pose = -1;
      std::vector<Texture> poses;         // made by MakePlayingPoses; may be empty
   };
   std::vector<Player> m_players;
   std::string m_music;                   // what is playing now
   std::string m_finaleMusic;
   bool m_musicIsTimed = false;           // it is patron_finale, which the cues fit

   // Put back on exit.
   float m_savedCameraDistance = 0.0f;
   bool m_savedFirstPerson = false;
   float m_savedFirstPersonYaw = 0.0f;
   float m_savedFirstPersonPitch = 0.0f;
   float m_savedFirstPersonHeight = 0.0f;
   unsigned int m_savedHour = 0;
   unsigned int m_savedMinute = 0;
   unsigned int m_savedScheduleTime = 0;
   float m_savedLastTime = 0.0f;
   Color m_savedDayNightColor = { 255, 255, 255, 255 };
   bool m_savedIsDay = true;
   // The view before the parade. Sandbox mode starts from wherever it is.
   Camera3D m_savedCamera = {};
   float m_savedCameraRotation = 0.0f;
   float m_savedCameraRotateSpeed = 0.0f;
   bool m_savedCameraMoveToDestination = false;
   float m_leaderDistance = 0.0f;
   float m_marchSpeed = kMinMarchSpeed;
   int m_focusRow = 0;
   // Every row has had its names barked: the camera returns to the front row
   // and stays with it.
   bool m_allBarked = false;
   float m_focusTimer = 0.0f;
   bool m_ending = false;
};

#endif
