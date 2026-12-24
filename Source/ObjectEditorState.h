#ifndef _OBJECTEDITORSTATE_H_
#define _OBJECTEDITORSTATE_H_

#include "Geist/State.h"
#include "Geist/Gui.h"
#include <memory>
#include <string>

class U7Object;
struct ObjectEdit;

// Sandbox-only Object Editor (F2). The world on the left, a panel on the
// right. Click a static object to select it, then nudge its tile, lift,
// draw offset, scale and turn. Changes show at once and go into the object
// edit table (Data/object_edits.csv), which a new game applies.
//
// Only static scenery can be edited: no movable items, containers, eggs,
// doors, NPCs or monsters (see IsObjectEditable).
class ObjectEditorState : public State
{
public:
   ObjectEditorState() {}
   ~ObjectEditorState();

   virtual void Init(const std::string& configfile);
   virtual void Shutdown();
   virtual void Update();
   virtual void Draw();

   virtual void OnEnter();
   virtual void OnExit();

private:
   // One editable number: label, value and the arrows either side of it.
   enum class Field
   {
      TileX = 0,
      TileZ,
      Lift,
      OffsetX,
      OffsetY,
      OffsetZ,
      ScaleX,
      ScaleY,
      ScaleZ,
      ScaleAll,
      Yaw,
      Count
   };

   enum GuiElements
   {
      GE_PANELBORDER = 0,
      GE_TITLE,
      GE_SAVEBUTTON,
      GE_REVERTBUTTON,
      GE_DESELECTBUTTON,

      GE_INFO_ID,
      GE_INFO_SHAPE,
      GE_INFO_NAME,
      GE_INFO_TYPE,
      GE_INFO_DRAWTYPE,
      GE_INFO_ORIGIN,
      GE_INFO_STATUS,

      GE_HELP1,
      GE_HELP2,
      GE_HELP3,
      GE_HELP4,

      // Per field: label, minus arrow, value, plus arrow.
      GE_FIELD_FIRST,
      GE_FIELD_LAST = GE_FIELD_FIRST + static_cast<int>(Field::Count) * 4,
   };

   static int FieldLabelId(Field f) { return GE_FIELD_FIRST + static_cast<int>(f) * 4; }
   static int FieldMinusId(Field f) { return FieldLabelId(f) + 1; }
   static int FieldValueId(Field f) { return FieldLabelId(f) + 2; }
   static int FieldPlusId(Field f) { return FieldLabelId(f) + 3; }

   void BuildGui();
   void RefreshPanel();
   void HandleGuiInput();
   void HandleWorldClick();
   void Select(U7Object* obj);
   U7Object* Selected() const;
   // The edit-table entry for the selection, created on first change.
   ObjectEdit* EditForSelection();
   void Nudge(Field field, int direction);
   bool MouseOverPanel() const;
   void DrawSelectionBoxes();

   // Panel size in GUI (virtual 640x360) pixels.
   static constexpr int kPanelWidth = 150;
   static constexpr int kPanelHeight = 360;

   std::unique_ptr<Gui> m_gui;
   int m_selectedId = -1;
   bool m_dirty = false;          // edits not yet written to object_edits.csv
   std::string m_status;
   int m_savedCameraLockId = -1;  // camera lock to restore on exit
};

#endif
