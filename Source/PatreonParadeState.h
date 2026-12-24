#ifndef _PatreonParadeState_H_
#define _PatreonParadeState_H_

#include "Geist/State.h"
#include "Geist/Gui.h"
#include "Geist/GuiManager.h"
#include <string>
#include <vector>
#include <math.h>

class GuiManager;
class U7Object;

// Non-playable showcase: NPCs, each named after a patron, march two abreast
// through Britain. The camera centers on one row at a time and both marchers
// in it bark their names, then it moves on to the next row. When the last row
// reaches the end of the route the screen fades out and returns to the title.
//
// Data files (in Redist/Data):
//   patrons.txt       one patron per line: "Name" or "Name, npcId"
//                     npcId picks which NPC's sprite the patron uses.
//                     Lines starting with # are comments.
//   parade_route.txt  one waypoint per line: "x z" (world tiles). The parade
//                     marches in straight lines from point to point. The
//                     first point is where the lead row starts; everyone
//                     else lines up behind it along the first leg.
//                     Without the file, a built-in route is used.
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
      int spriteNpc = -1; // -1: pick automatically
   };

   struct Marcher
   {
      U7Object* object = nullptr;
      std::string name;
      int row = 0;
      float lateral = 0.0f; // tiles right of the route line (negative = left)
      bool finished = false;
   };

   void LoadPatrons();
   void LoadRoute();
   void BuildRoutePath();
   void SetupMarchers();
   // Position and facing at a distance along the route. Before the start it
   // extends the first leg backward (the line-up); past the end it clamps.
   Vector3 RoutePointAt(float distance, Vector3* outDirection) const;
   // Center of a row's marchers that are still on the route.
   bool RowCenter(int row, Vector3& outCenter) const;
   int RowCount() const;
   void UpdateMarchers(float dt);
   void UpdateFocus(float dt);
   void UpdateCamera(float dt);

   // Tunables.
   static constexpr float kMarchSpeed = 3.0f;      // tiles per second
   static constexpr float kRowSpacing = 4.0f;      // tiles between rows
   static constexpr float kAbreastOffset = 1.0f;   // each marcher's distance from the center line
   static constexpr float kFocusSeconds = 4.0f;    // time on each row (split between its two names)
   static constexpr float kCameraFollowRate = 2.5f; // higher = snappier follow
   static constexpr float kEndFadeSeconds = 2.0f;

   std::vector<Patron> m_patrons;
   std::vector<Vector3> m_routeAnchors;   // from parade_route.txt
   std::vector<Vector3> m_routePath;      // the route the parade walks
   std::vector<float> m_routeCumulative;  // distance at each path point
   float m_routeLength = 0.0f;

   std::vector<Marcher> m_marchers;
   float m_leaderDistance = 0.0f;
   int m_focusRow = 0;
   // Every row has had its names barked: the camera returns to the front row
   // and stays with it.
   bool m_allBarked = false;
   float m_focusTimer = 0.0f;
   bool m_ending = false;
};

#endif
