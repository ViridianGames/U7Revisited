#include "Geist/Globals.h"
#include "Geist/Engine.h"
#include "Geist/StateMachine.h"
#include "Geist/Logging.h"
#include "U7Globals.h"
#include "U7Object.h"
#include "Terrain.h"
#include "ObjectEditorState.h"
#include "rlgl.h"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <string>

using namespace std;

namespace
{
	// Stretch button sized to its label (same look as the Shape Editor's).
	void AddAutoStretchButton(Gui* gui, int id, int x, int y, const string& label, Font* font)
	{
		const int width = static_cast<int>(MeasureTextEx(*font, label.c_str(), font->baseSize, 1).x * 1.15f);
		gui->AddStretchButton(id, x, y, width, label,
			g_ShapeButtonL, g_ShapeButtonR, g_ShapeButtonM,
			g_ShapeButtonL, g_ShapeButtonR, g_ShapeButtonM);
	}

	string Fixed(float value, int decimals)
	{
		ostringstream out;
		out << fixed << setprecision(decimals) << value;
		return out.str();
	}

	const char* DrawTypeName(ShapeDrawType type)
	{
		switch (type)
		{
		case ShapeDrawType::OBJECT_DRAW_BILLBOARD: return "Billboard";
		case ShapeDrawType::OBJECT_DRAW_CUBOID: return "Cuboid";
		case ShapeDrawType::OBJECT_DRAW_FLAT: return "Flat";
		case ShapeDrawType::OBJECT_DRAW_CUSTOM_MESH: return "Mesh";
		case ShapeDrawType::OBJECT_DRAW_CUSTOM_MESH_DEFER: return "Mesh (deferred)";
		case ShapeDrawType::OBJECT_DRAW_ANIMFLAT: return "Animated flat";
		case ShapeDrawType::OBJECT_DRAW_DONT_DRAW: return "Not drawn";
		default: return "?";
		}
	}

	const char* UnitTypeName(U7Object::UnitTypes type)
	{
		switch (type)
		{
		case U7Object::UnitTypes::UNIT_TYPE_STATIC: return "Static";
		case U7Object::UnitTypes::UNIT_TYPE_OBJECT: return "Fixed object";
		case U7Object::UnitTypes::UNIT_TYPE_NPC: return "NPC";
		case U7Object::UnitTypes::UNIT_TYPE_EGG: return "Egg";
		case U7Object::UnitTypes::UNIT_TYPE_MONSTER: return "Monster";
		default: return "?";
		}
	}

	float SnapTo(float value, float step)
	{
		return roundf(value / step) * step;
	}
}

////////////////////////////////////////////////////////////////////////////////
//  ObjectEditorState
////////////////////////////////////////////////////////////////////////////////

ObjectEditorState::~ObjectEditorState()
{
	Shutdown();
}

void ObjectEditorState::Init(const string& configfile)
{
	BuildGui();
}

void ObjectEditorState::Shutdown()
{
}

void ObjectEditorState::BuildGui()
{
	m_gui = make_unique<Gui>();
	m_gui->m_Font = g_guiFont;
	m_gui->SetLayout(0, 0, kPanelWidth, kPanelHeight, 1, Gui::GUIP_UPPERRIGHT);
	m_gui->m_InputScale = g_DrawScale;

	m_gui->AddOctagonBox(GE_PANELBORDER, 0, 0, kPanelWidth, kPanelHeight, g_Borders);

	Font* font = g_guiFont.get();
	int y = 4;
	m_gui->AddTextArea(GE_TITLE, font, "Object Editor", 6, y, 0, 0, YELLOW);
	y += 12;

	AddAutoStretchButton(m_gui.get(), GE_SAVEBUTTON, 6, y - 2, " Save ", font);
	AddAutoStretchButton(m_gui.get(), GE_REVERTBUTTON, 44, y - 2, " Revert ", font);
	AddAutoStretchButton(m_gui.get(), GE_DESELECTBUTTON, 92, y - 2, " Deselect ", font);
	y += 16;

	const int infoIds[] = { GE_INFO_ID, GE_INFO_SHAPE, GE_INFO_NAME, GE_INFO_TYPE, GE_INFO_DRAWTYPE, GE_INFO_ORIGIN };
	for (int id : infoIds)
	{
		m_gui->AddTextArea(id, font, "", 6, y);
		y += 10;
	}
	y += 4;

	static const char* kLabels[static_cast<int>(Field::Count)] = {
		"Tile X", "Tile Z", "Lift",
		"Offset X", "Offset Y", "Offset Z",
		"Scale X", "Scale Y", "Scale Z", "Scale all",
		"Turn"
	};
	for (int i = 0; i < static_cast<int>(Field::Count); ++i)
	{
		const Field f = static_cast<Field>(i);
		// Gap between the position, offset, scale and turn groups.
		if (f == Field::OffsetX || f == Field::ScaleX || f == Field::Yaw)
			y += 4;
		m_gui->AddTextArea(FieldLabelId(f), font, kLabels[i], 6, y);
		m_gui->AddIconButton(FieldMinusId(f), 66, y, g_LeftArrow);
		m_gui->AddTextArea(FieldValueId(f), font, "", 77, y);
		m_gui->AddIconButton(FieldPlusId(f), 134, y, g_RightArrow);
		y += 13;
	}
	y += 4;

	m_gui->AddTextArea(GE_INFO_STATUS, font, "", 6, y, 0, 0, SKYBLUE);
	y += 14;

	m_gui->AddTextArea(GE_HELP1, font, "Click: select object", 6, y, 0, 0, LIGHTGRAY);
	y += 10;
	m_gui->AddTextArea(GE_HELP2, font, "Shift+arrow: big step", 6, y, 0, 0, LIGHTGRAY);
	y += 10;
	m_gui->AddTextArea(GE_HELP3, font, "WASD/QE/wheel: camera", 6, y, 0, 0, LIGHTGRAY);
	y += 10;
	m_gui->AddTextArea(GE_HELP4, font, "F2/Esc: exit (saves)", 6, y, 0, 0, LIGHTGRAY);
}

void ObjectEditorState::OnEnter()
{
	ClearConsole();
	AddConsoleString("Object Editor: click a static object to edit it.", WHITE);

	// Free camera while editing; the lock (usually the Avatar) comes back on exit.
	m_savedCameraLockId = g_cameraLockObjectId;
	g_cameraLockObjectId = -1;
	// The minimap isn't drawn here, and its click area sits under the panel.
	g_minimapClicksEnabled = false;

	m_selectedId = -1;
	m_status.clear();
	if (m_gui)
	{
		m_gui->m_InputScale = g_DrawScale;
		m_gui->m_Active = true;
		m_gui->m_ActiveElement = -1;
	}
}

void ObjectEditorState::OnExit()
{
	if (m_dirty)
	{
		if (SaveObjectEdits())
		{
			AddConsoleString("Object edits saved to Data/object_edits.csv", WHITE);
			m_dirty = false;
		}
		else
		{
			AddConsoleString("Could not write Data/object_edits.csv!", RED);
		}
	}

	g_cameraLockObjectId = m_savedCameraLockId;
	g_minimapClicksEnabled = true;
	g_mouseOverUI = false;
}

U7Object* ObjectEditorState::Selected() const
{
	if (m_selectedId < 0)
		return nullptr;
	U7Object* obj = GetObjectFromID(m_selectedId);
	if (!obj || obj->GetIsDead())
		return nullptr;
	return obj;
}

void ObjectEditorState::Select(U7Object* obj)
{
	m_selectedId = obj ? obj->m_ID : -1;
	m_status.clear();
}

bool ObjectEditorState::MouseOverPanel() const
{
	const float panelLeft = float(g_Engine->m_ScreenWidth) - float(kPanelWidth) * g_DrawScale;
	return float(GetMouseX()) >= panelLeft;
}

ObjectEdit* ObjectEditorState::EditForSelection()
{
	U7Object* obj = Selected();
	if (!obj)
		return nullptr;
	if (ObjectEdit* existing = FindObjectEditFor(obj))
		return existing;

	// First change to this object: it starts where it is now.
	ObjectEdit edit;
	edit.shape = obj->m_ObjectType;
	edit.frame = obj->m_Frame;
	edit.originX = edit.tileX = (int)floorf(obj->m_Pos.x);
	edit.originZ = edit.tileZ = (int)floorf(obj->m_Pos.z);
	edit.originLift = edit.lift = (int)lroundf(obj->m_Pos.y);
	edit.offset = obj->m_instanceOffset;
	edit.scale = obj->m_instanceScale;
	edit.yaw = obj->m_instanceYaw;
	g_objectEdits.push_back(edit);
	return &g_objectEdits.back();
}

void ObjectEditorState::Nudge(Field field, int direction)
{
	U7Object* obj = Selected();
	if (!obj)
		return;
	ObjectEdit* edit = EditForSelection();
	if (!edit)
		return;

	const bool big = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
	const float d = static_cast<float>(direction);
	const float offsetStep = big ? 0.5f : 0.05f;
	const float scaleStep = big ? 0.25f : 0.05f;
	const float yawStep = big ? 45.0f : 5.0f;
	constexpr float kMinScale = 0.05f;

	switch (field)
	{
	case Field::TileX:
		edit->tileX = std::clamp(edit->tileX + direction * (big ? 8 : 1), 0, 3071);
		break;
	case Field::TileZ:
		edit->tileZ = std::clamp(edit->tileZ + direction * (big ? 8 : 1), 0, 3071);
		break;
	case Field::Lift:
		edit->lift = std::clamp(edit->lift + direction * (big ? 5 : 1), 0, 15);
		break;
	case Field::OffsetX:
		edit->offset.x = SnapTo(edit->offset.x + d * offsetStep, 0.01f);
		break;
	case Field::OffsetY:
		edit->offset.y = SnapTo(edit->offset.y + d * offsetStep, 0.01f);
		break;
	case Field::OffsetZ:
		edit->offset.z = SnapTo(edit->offset.z + d * offsetStep, 0.01f);
		break;
	case Field::ScaleX:
		edit->scale.x = std::max(kMinScale, SnapTo(edit->scale.x + d * scaleStep, 0.01f));
		break;
	case Field::ScaleY:
		edit->scale.y = std::max(kMinScale, SnapTo(edit->scale.y + d * scaleStep, 0.01f));
		break;
	case Field::ScaleZ:
		edit->scale.z = std::max(kMinScale, SnapTo(edit->scale.z + d * scaleStep, 0.01f));
		break;
	case Field::ScaleAll:
		edit->scale.x = std::max(kMinScale, SnapTo(edit->scale.x + d * scaleStep, 0.01f));
		edit->scale.y = std::max(kMinScale, SnapTo(edit->scale.y + d * scaleStep, 0.01f));
		edit->scale.z = std::max(kMinScale, SnapTo(edit->scale.z + d * scaleStep, 0.01f));
		break;
	case Field::Yaw:
		edit->yaw = fmodf(edit->yaw + d * yawStep, 360.0f);
		if (edit->yaw < 0.0f)
			edit->yaw += 360.0f;
		break;
	default:
		return;
	}

	ApplyObjectEditToObject(obj, *edit);
	m_dirty = true;
	m_status = "Changed (not saved yet)";
}

void ObjectEditorState::HandleGuiInput()
{
	const int active = m_gui->GetActiveElementID();
	if (active < 0)
		return;

	if (active == GE_SAVEBUTTON)
	{
		if (SaveObjectEdits())
		{
			m_dirty = false;
			m_status = "Saved " + to_string(g_objectEdits.size()) + " edits";
		}
		else
		{
			m_status = "Save FAILED";
		}
	}
	else if (active == GE_REVERTBUTTON)
	{
		U7Object* obj = Selected();
		if (obj && obj->m_hasInstanceEdit)
		{
			RevertObjectEdit(obj);
			m_dirty = true;
			m_status = "Back to original";
		}
	}
	else if (active == GE_DESELECTBUTTON)
	{
		Select(nullptr);
	}
	else if (active >= GE_FIELD_FIRST && active < GE_FIELD_LAST)
	{
		const int rel = active - GE_FIELD_FIRST;
		const Field field = static_cast<Field>(rel / 4);
		const int part = rel % 4;
		if (part == 1)
			Nudge(field, -1);
		else if (part == 3)
			Nudge(field, +1);
	}

	m_gui->m_ActiveElement = -1;
}

void ObjectEditorState::HandleWorldClick()
{
	U7Object* obj = g_objectUnderMousePointer;
	if (!obj)
	{
		Select(nullptr);
		return;
	}

	string reason;
	if (!IsObjectEditable(obj, reason))
	{
		AddConsoleString(GetShapeFrameName(obj->m_ObjectType, obj->m_Frame) +
			" can't be edited: " + reason + ".", YELLOW);
		return;
	}
	Select(obj);
}

void ObjectEditorState::RefreshPanel()
{
	U7Object* obj = Selected();
	auto set = [&](int id, const string& text)
	{
		if (auto element = m_gui->GetElement(id))
			element->m_String = text;
	};

	set(GE_TITLE, m_dirty ? "Object Editor *" : "Object Editor");
	set(GE_INFO_STATUS, m_status);

	if (!obj)
	{
		set(GE_INFO_ID, "No object selected");
		set(GE_INFO_SHAPE, "");
		set(GE_INFO_NAME, "");
		set(GE_INFO_TYPE, "");
		set(GE_INFO_DRAWTYPE, "");
		set(GE_INFO_ORIGIN, "");
		for (int i = 0; i < static_cast<int>(Field::Count); ++i)
			set(FieldValueId(static_cast<Field>(i)), "-");
		return;
	}

	set(GE_INFO_ID, "ID: " + to_string(obj->m_ID));
	set(GE_INFO_SHAPE, "Shape " + to_string(obj->m_ObjectType) + "  Frame " + to_string(obj->m_Frame));
	string name = GetShapeFrameName(obj->m_ObjectType, obj->m_Frame);
	if (name.size() > 26)
		name = name.substr(0, 25) + ".";
	set(GE_INFO_NAME, name);
	set(GE_INFO_TYPE, string("Type: ") + UnitTypeName(obj->m_UnitType));
	set(GE_INFO_DRAWTYPE, string("Draw: ") + (obj->m_shapeData ? DrawTypeName(obj->m_shapeData->m_drawType) : "?"));

	const int ox = obj->m_hasInstanceEdit ? obj->m_editOriginX : (int)floorf(obj->m_Pos.x);
	const int oz = obj->m_hasInstanceEdit ? obj->m_editOriginZ : (int)floorf(obj->m_Pos.z);
	const int ol = obj->m_hasInstanceEdit ? obj->m_editOriginLift : (int)lroundf(obj->m_Pos.y);
	set(GE_INFO_ORIGIN, "Original: " + to_string(ox) + "," + to_string(oz) + " lift " + to_string(ol)
		+ (obj->m_hasInstanceEdit ? "  (edited)" : ""));

	set(FieldValueId(Field::TileX), to_string((int)floorf(obj->m_Pos.x)));
	set(FieldValueId(Field::TileZ), to_string((int)floorf(obj->m_Pos.z)));
	set(FieldValueId(Field::Lift), to_string((int)lroundf(obj->m_Pos.y)));
	set(FieldValueId(Field::OffsetX), Fixed(obj->m_instanceOffset.x, 2));
	set(FieldValueId(Field::OffsetY), Fixed(obj->m_instanceOffset.y, 2));
	set(FieldValueId(Field::OffsetZ), Fixed(obj->m_instanceOffset.z, 2));
	set(FieldValueId(Field::ScaleX), Fixed(obj->m_instanceScale.x, 2));
	set(FieldValueId(Field::ScaleY), Fixed(obj->m_instanceScale.y, 2));
	set(FieldValueId(Field::ScaleZ), Fixed(obj->m_instanceScale.z, 2));
	const bool uniform = obj->m_instanceScale.x == obj->m_instanceScale.y
		&& obj->m_instanceScale.y == obj->m_instanceScale.z;
	set(FieldValueId(Field::ScaleAll), uniform ? Fixed(obj->m_instanceScale.x, 2) : "mixed");
	set(FieldValueId(Field::Yaw), Fixed(obj->m_instanceYaw, 0) + " deg");
}

void ObjectEditorState::Update()
{
	if (IsKeyPressed(KEY_ESCAPE) || IsKeyPressed(KEY_F2))
	{
		g_StateMachine->PopState();
		return;
	}

	if ((IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL)) && IsKeyPressed(KEY_S))
	{
		if (SaveObjectEdits())
		{
			m_dirty = false;
			m_status = "Saved " + to_string(g_objectEdits.size()) + " edits";
		}
	}

	CameraInput();
	CameraUpdate();

	// The panel owns the mouse when it's over it; the world picks otherwise.
	g_mouseOverUI = MouseOverPanel();
	UpdateSortedVisibleObjects();
	if (g_Terrain)
		g_Terrain->Update();

	m_gui->Update();
	HandleGuiInput();

	if (!MouseOverPanel() && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
		HandleWorldClick();

	RefreshPanel();
}

void ObjectEditorState::DrawSelectionBoxes()
{
	BeginWorldMode3D(g_camera);
	rlDisableDepthTest();

	U7Object* hover = MouseOverPanel() ? nullptr : g_objectUnderMousePointer;
	U7Object* selected = Selected();
	if (hover && hover != selected)
	{
		string reason;
		const Color c = IsObjectEditable(hover, reason) ? Color{ 255, 255, 255, 160 } : Color{ 255, 80, 80, 160 };
		DrawBoundingBox(hover->m_boundingBox, c);
	}
	if (selected)
		DrawBoundingBox(selected->m_boundingBox, YELLOW);

	rlDrawRenderBatchActive();
	rlEnableDepthTest();
	EndMode3D();
}

void ObjectEditorState::Draw()
{
	rlSetBlendMode(BLEND_ALPHA);

	DrawGameWorldFrame(true);
	DrawSelectionBoxes();

	BeginTextureMode(g_guiRenderTarget);
	ClearBackground({ 0, 0, 0, 0 });

	DrawConsole();
	m_gui->Draw();

	EndTextureMode();
	DrawTexturePro(g_guiRenderTarget.texture,
		{ 0, 0, float(g_guiRenderTarget.texture.width), float(g_guiRenderTarget.texture.height) },
		{ 0, float(g_Engine->m_ScreenHeight), float(g_Engine->m_ScreenWidth), -float(g_Engine->m_ScreenHeight) },
		{ 0, 0 }, 0, WHITE);
}
