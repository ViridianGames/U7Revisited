#include "U7GumpPaperdoll.h"
#include "U7Globals.h"
#include "MainState.h"
#include "U7Object.h"
#include "ShapeData.h"
#include "Geist/ResourceManager.h"
#include "Geist/Logging.h"
#include "Geist/StateMachine.h"
#include "Geist/Engine.h"
#include <filesystem>
#include <algorithm>
#include <vector>

#include "InputSystem.h"

namespace
{
	// Equip icons that need DrawInventoryIcon (palette LUT glisten) instead of a
	// static GuiSprite texture. Do not cycle VGA frames — fire is pixel cycling.
	bool NeedsPaletteIconOverlay(U7Object* obj, ShapeData* sd)
	{
		return obj && sd && sd->HasPaletteAnimation();
	}
}

extern std::unique_ptr<ResourceManager> g_ResourceManager;
extern std::unique_ptr<U7Player> g_Player;
extern std::unordered_map<int, std::unique_ptr<NPCData>> g_NPCData;
extern std::unordered_map<int, std::unique_ptr<U7Object>> g_objectList;
extern std::shared_ptr<Font> g_SmallFont;
extern std::shared_ptr<Font> g_ConversationFont;
extern float g_DrawScale;
extern std::shared_ptr<Sprite> g_gumpCheckmarkUp;
extern std::shared_ptr<Sprite> g_gumpCheckmarkDown;

namespace
{
	U7Object* PaperdollActor(int npcId)
	{
		auto it = g_NPCData.find(npcId);
		if (it == g_NPCData.end() || !it->second)
			return nullptr;
		return GetObjectFromID(it->second->m_objectID);
	}

	GuiCycle* PaperdollCycle(Gui& gui, int elementId)
	{
		if (elementId == -1)
			return nullptr;
		auto elem = gui.GetElement(elementId);
		if (!elem || elem->m_Type != GUI_CYCLE)
			return nullptr;
		return static_cast<GuiCycle*>(elem.get());
	}
}

GumpPaperdoll::GumpPaperdoll()
	: m_npcId(-1)
	, m_paperdollType(0)
	, m_data{}
	, m_backgroundTexture(nullptr)
{
}

GumpPaperdoll::~GumpPaperdoll()
{
}

void GumpPaperdoll::Init(const std::string& data)
{
	// Nothing to do here for now
}

void GumpPaperdoll::Setup(int npcId)
{
	m_npcId = npcId;
	// Map NPC ID to paperdoll type. IDs match npc_*.lua / npc.dat order
	// (npc_spark_0002, npc_shamino_0003, npc_dupre_0004, …) — not Exult's
	// alternate companion ordering.
	// 0=Avatar, 1=Iolo, 2=Spark, 3=Shamino, 4=Dupre, 5=Jaana,
	// 7=Sentri, 8=Julia, 9=Katrina, 10=Tseramed
	switch (npcId)
	{
	case 0:  // Avatar
		if (g_Player->GetIsMale())
			m_paperdollType = static_cast<int>(PaperdollType::PAPERDOLL_MALE_AVATAR);
		else
			m_paperdollType = static_cast<int>(PaperdollType::PAPERDOLL_FEMALE_AVATAR);
		break;
	case 1:  // Iolo
		m_paperdollType = static_cast<int>(PaperdollType::PAPERDOLL_IOLO);
		break;
	case 2:  // Spark
		m_paperdollType = static_cast<int>(PaperdollType::PAPERDOLL_SPARK);
		break;
	case 3:  // Shamino
		m_paperdollType = static_cast<int>(PaperdollType::PAPERDOLL_SHAMINO);
		break;
	case 4:  // Dupre
		m_paperdollType = static_cast<int>(PaperdollType::PAPERDOLL_DUPRE);
		break;
	case 5:  // Jaana
		m_paperdollType = static_cast<int>(PaperdollType::PAPERDOLL_JAANA);
		break;
	case 7:  // Sentri
		m_paperdollType = static_cast<int>(PaperdollType::PAPERDOLL_SENTRI);
		break;
	case 8:  // Julia
		m_paperdollType = static_cast<int>(PaperdollType::PAPERDOLL_JULIA);
		break;
	case 9:  // Katrina
		m_paperdollType = static_cast<int>(PaperdollType::PAPERDOLL_KATRINA);
		break;
	case 10: // Tseramed
		m_paperdollType = static_cast<int>(PaperdollType::PAPERDOLL_TSERAMED);
		break;
	default:
		// Unknown NPC, default to Iolo paperdoll
		Log("WARNING: Unknown NPC ID " + std::to_string(npcId) + ", defaulting to Iolo paperdoll");
		m_paperdollType = static_cast<int>(PaperdollType::PAPERDOLL_IOLO);
		break;
	}

	// Cache the paperdoll data
	m_data = m_paperdollData[m_paperdollType];

	Log("GumpPaperdoll::Setup - NPC " + std::to_string(npcId) + ", type " + std::to_string(m_paperdollType));

	// #define DEBUG_PAPERDOLLS 1
#ifdef DEBUG_PAPERDOLLS
	// Create Debug/Paperdolls folder if it doesn't exist
	std::filesystem::create_directories("Debug/Paperdolls");

	// Load the biggumps texture
	Texture* biggumps = g_ResourceManager->GetTexture(GUMPS_TEXTURE_PATH);
	if (biggumps)
	{
		Image paperdollImage = LoadImageFromTexture(*biggumps);

		// Loop through all paperdoll types and extract them
		for (int i = 0; i < static_cast<int>(PaperdollType::PAPERDOLL_LAST); i++)
		{
			PaperdollData data = m_paperdollData[i];

			// Skip entries with zero coordinates (not yet mapped)
			if (data.m_texturePos.x == 0 && data.m_texturePos.y == 0)
				continue;

			// Extract the paperdoll region from the texture
			Image cropped = ImageFromImage(paperdollImage,
				Rectangle{
					data.m_texturePos.x,
					data.m_texturePos.y,
					data.m_textureSize.x,
					data.m_textureSize.y
				});

			// Build filename based on paperdoll type
			std::string filename = "Debug/Paperdolls/paperdoll_" + std::to_string(i) + ".png";

			// Save the cropped image
			ExportImage(cropped, filename.c_str());

			// Clean up
			UnloadImage(cropped);

			Log("DEBUG: Saved paperdoll image to " + filename);
		}

		// Clean up
		UnloadImage(paperdollImage);
	}
#endif
}

void GumpPaperdoll::OnExit()
{
	m_IsDead = true;

	// Clear any cached state to prevent accessing stale data
	m_npcId = -1;
	m_highlightedSlots.clear();
	m_backgroundTexture = nullptr;
	m_embedded = false;
}

void GumpPaperdoll::ApplyPaperdollSpriteSource()
{
	if (!m_serializer)
		return;
	int paperdollSpriteID = m_serializer->GetElementID("PAPERDOLL");
	if (paperdollSpriteID == -1)
		return;
	auto paperdollSprite = m_gui.GetElement(paperdollSpriteID);
	if (paperdollSprite && paperdollSprite->m_Type == GUI_SPRITE)
	{
		auto sprite = static_cast<GuiSprite*>(paperdollSprite.get());
		sprite->m_Sprite->m_sourceRect = Rectangle{
			m_data.m_texturePos.x,
			m_data.m_texturePos.y,
			m_data.m_textureSize.x,
			m_data.m_textureSize.y
		};
	}
}

void GumpPaperdoll::EnsureGuiLoaded()
{
	if (m_serializer)
		return;

	m_serializer = std::make_unique<GhostSerializer>();
	if (m_serializer->LoadFromFile("GUI/paperdoll.ghost", &m_gui))
	{
		Log("GumpPaperdoll::EnsureGuiLoaded - Successfully loaded paperdoll.ghost");
		m_loadedFonts = m_serializer->GetLoadedFonts();

		int closeButtonID = m_serializer->GetElementID("CLOSE");
		if (closeButtonID != -1)
			m_gui.SetDoneButtonId(closeButtonID);
	}
	else
	{
		Log("ERROR: GumpPaperdoll::EnsureGuiLoaded - Failed to load paperdoll.ghost");
	}

	m_backgroundTexture = g_ResourceManager->GetTexture(GUMPS_TEXTURE_PATH);
}

bool GumpPaperdoll::IsInteractiveTopmost() const
{
	if (m_embedded)
	{
		// Embedded panel: interactive when the cursor is over us and no floating gump claims the mouse.
		if (g_gumpManager && g_gumpManager->m_gumpUnderMouse != nullptr)
			return false;
		Vector2 mousePos = GetMousePosition();
		mousePos.x /= g_DrawScale;
		mousePos.y /= g_DrawScale;
		return const_cast<GumpPaperdoll*>(this)->IsMouseOverSolidPixel(mousePos);
	}
	return g_gumpManager && g_gumpManager->m_gumpUnderMouse == this;
}

void GumpPaperdoll::SetupEmbedded(int npcId, Vector2 pos)
{
	Setup(npcId);
	m_embedded = true;
	m_IsDead = false;
	m_Pos.x = pos.x;
	m_Pos.y = pos.y;

	m_gui.m_Font = g_SmallFont;
	m_gui.SetLayout(m_Pos.x, m_Pos.y, m_data.m_textureSize.x, m_data.m_textureSize.y, g_DrawScale, Gui::GUIP_USE_XY);
	EnsureGuiLoaded();
	ApplyPaperdollSpriteSource();

	// Stats-panel paperdoll stays pinned; hide CLOSE (mode tabs switch away instead).
	m_gui.m_Draggable = false;
	m_gui.m_DragAreaValidationCallback = nullptr;
	if (m_serializer)
	{
		int closeButtonID = m_serializer->GetElementID("CLOSE");
		if (closeButtonID != -1)
		{
			auto closeElem = m_gui.GetElement(closeButtonID);
			if (closeElem)
				closeElem->m_Visible = false;
		}
	}
}

void GumpPaperdoll::OnEnter()
{
	Log("GumpPaperdoll::OnEnter - NPC " + std::to_string(m_npcId));
	m_embedded = false;

	// Position paperdoll on screen with cascading offsets for multiple paperdolls
	int paperdollCount = 0;
	for (const auto& gump : g_gumpManager->m_GumpList)
	{
		if (dynamic_cast<GumpPaperdoll*>(gump.get()))
			paperdollCount++;
	}

	const int CASCADE_OFFSET = 30;
	m_Pos.x = 100 + (paperdollCount * CASCADE_OFFSET);
	m_Pos.y = 100 + (paperdollCount * CASCADE_OFFSET);

	m_gui.m_Font = g_SmallFont;
	m_gui.SetLayout(m_Pos.x, m_Pos.y, m_data.m_textureSize.x, m_data.m_textureSize.y, g_DrawScale, Gui::GUIP_USE_XY);

	EnsureGuiLoaded();
	ApplyPaperdollSpriteSource();

	// Floating paperdolls show CLOSE and can be dragged.
	if (m_serializer)
	{
		int closeButtonID = m_serializer->GetElementID("CLOSE");
		if (closeButtonID != -1)
		{
			auto closeElem = m_gui.GetElement(closeButtonID);
			if (closeElem)
				closeElem->m_Visible = true;
		}
	}

	m_gui.m_Draggable = true;
	m_gui.m_DragAreaHeight = int(m_gui.m_Height);
	m_gui.m_DragAreaValidationCallback = [this](Vector2 mousePos) {
		return this->IsMouseOverSolidPixel(mousePos) && !this->IsOverSlot(mousePos);
	};

	Log("GumpPaperdoll::OnEnter - GUI bounds: pos(" + std::to_string(m_gui.m_Pos.x) + ", " + std::to_string(m_gui.m_Pos.y) +
		") size(" + std::to_string(m_gui.m_Width) + ", " + std::to_string(m_gui.m_Height) + ")");
}

void GumpPaperdoll::Update()
{
	// Debug: Log accepting input state
	static bool loggedOnce = false;
	if (!loggedOnce)
	{
		Log("GumpPaperdoll::Update - m_gui.m_AcceptingInput: " + std::to_string(m_gui.m_AcceptingInput) +
			", m_gui.m_Active: " + std::to_string(m_gui.m_Active));
		loggedOnce = true;
	}

	// Update GUI elements
	m_gui.Update();

	// Ensure GUI position stays integer-aligned (like Gump does)
	m_gui.m_Pos.x = int(m_gui.m_Pos.x);
	m_gui.m_Pos.y = int(m_gui.m_Pos.y);

	// Slot names array - shared by multiple sections
	static const char* slotNames[] = {
		"SLOT_HEAD", "SLOT_NECK", "SLOT_TORSO", "SLOT_LEGS", "SLOT_HANDS", "SLOT_FEET",
		"SLOT_LEFT_HAND", "SLOT_RIGHT_HAND", "SLOT_AMMO", "SLOT_LEFT_RING", "SLOT_RIGHT_RING",
		"SLOT_BELT", "SLOT_BACKPACK"
	};

	// Handle slot highlighting when dragging over paperdoll
	Vector2 mousePos = GetMousePosition();
	mousePos.x /= g_DrawScale;
	mousePos.y /= g_DrawScale;

	bool shouldHighlight = false;
	std::vector<EquipmentSlot> validSlots;

	if (g_gumpManager->m_draggingObject && g_gumpManager->m_draggedObjectId != -1)
	{
		// Check if THIS paperdoll is interactive under the mouse cursor
		if (IsInteractiveTopmost())
		{
			// Get the dragged object
			auto objIt = g_objectList.find(g_gumpManager->m_draggedObjectId);
			if (objIt != g_objectList.end() && objIt->second && objIt->second->m_shapeData)
			{
				int shape = objIt->second->m_shapeData->GetShape();
				validSlots = GetEquipmentSlotsForShape(shape);

				// Enable highlighting if item is equippable OR if we have any equipped containers
				if (!validSlots.empty())
				{
					shouldHighlight = true;
					static bool loggedOnce = false;
					if (!loggedOnce)
					{
						Log("Paperdoll - Highlighting enabled for shape " + std::to_string(shape) + ", " + std::to_string(validSlots.size()) + " valid slots");
						loggedOnce = true;
					}
				}
				else
				{
					// Item not equippable, but check if we have any equipped containers to highlight
					auto npcData = g_NPCData[m_npcId].get();
					for (int i = 0; i < 13; i++)
					{
						int equippedItemId = npcData->GetEquippedItem(static_cast<EquipmentSlot>(i));
						if (equippedItemId != -1)
						{
							U7Object* equippedItem = GetObjectFromID(equippedItemId);
							if (equippedItem && equippedItem->m_isContainer)
							{
								shouldHighlight = true;
								break;
							}
						}
					}
				}
			}
		}
	}

	// Determine which slots should be highlighted
	m_highlightedSlots.clear();
	if (shouldHighlight)
	{
		auto npcData = g_NPCData[m_npcId].get();
		for (int i = 0; i < 13; i++)
		{
			EquipmentSlot slot = static_cast<EquipmentSlot>(i);
			bool isValidSlot = std::find(validSlots.begin(), validSlots.end(), slot) != validSlots.end();
			int equippedItemId = npcData->GetEquippedItem(slot);
			bool isEmpty = equippedItemId == -1;

			// Also check if the slot has an equipped container
			bool hasContainer = false;
			if (!isEmpty)
			{
				U7Object* equippedItem = GetObjectFromID(equippedItemId);
				if (equippedItem && equippedItem->m_isContainer)
				{
					hasContainer = true;
				}
			}

			// Highlight if: (valid slot for equipping AND empty) OR (has container regardless of validity)
			if ((isValidSlot && isEmpty) || hasContainer)
			{
				m_highlightedSlots.insert(i);
				static int logCount = 0;
				if (logCount < 5)
				{
					Log("Paperdoll - Will highlight slot " + std::to_string(i) + " (" + std::string(slotNames[i]) +
						(hasContainer ? ") [has container]" : ")"));
					logCount++;
				}
			}
		}
	}

	// Handle cycle button clicks
	int peaceID = m_serializer->GetElementID("PEACE");
	int haloID = m_serializer->GetElementID("HALO");
	int formationID =  m_serializer->GetElementID("FORMATION");

	// Log active element every frame for debugging
	static int lastActiveElement = -999;
	if (m_gui.m_ActiveElement != lastActiveElement && m_gui.m_ActiveElement != -1)
	{
		Log("GumpPaperdoll::Update - m_ActiveElement changed to: " + std::to_string(m_gui.m_ActiveElement));
		lastActiveElement = m_gui.m_ActiveElement;
	}

	// The cycle widget advances itself on click. Stance and halo frames are rewritten
	// from the actor below, so a companion never lands on the Avatar-only Manual frame.
	U7Object* actor = PaperdollActor(m_npcId);

	// Sync PEACE icon (dove/sword) with combat mode: frame 0 = peace (dove), 1 = combat (sword)
	if (peaceID != -1)
	{
		auto peaceElem = m_gui.GetElement(peaceID);
		if (peaceElem && peaceElem->m_Type == GUI_CYCLE)
		{
			auto cycle = static_cast<GuiCycle*>(peaceElem.get());
			cycle->SetFrameIndex(g_isCombatMode ? 1 : 0);
		}
	}

	if (m_gui.m_ActiveElement == peaceID)
	{
		if (g_mainState)
		{
			if (g_isCombatMode)
				g_mainState->LeaveCombatModeByPlayer();
			else if (kCombatStateEnabled)
				g_mainState->EnterCombatMode();
		}
		m_gui.m_ActiveElement = -1; // Clear to prevent re-triggers
	}
	else if (m_gui.m_ActiveElement == haloID)
	{
		// Exult Halo_button: toggle this member, and turning it on clears the rest of the party.
		if (actor)
		{
			const bool prot = !actor->m_combatProtected;
			actor->m_combatProtected = prot;
			if (prot && g_Player)
			{
				for (int npcId : g_Player->GetPartyMemberIds())
				{
					if (npcId == m_npcId)
						continue;
					if (U7Object* other = PaperdollActor(npcId))
						other->m_combatProtected = false;
				}
			}
			Log("HALO button: NPC " + std::to_string(m_npcId)
				+ (actor->m_combatProtected ? " protected" : " unprotected"));
		}
		m_gui.m_ActiveElement = -1;
	}
	else if (m_gui.m_ActiveElement == formationID)
	{
		// Exult Combat_mode_button: Avatar cycles all 10 stances. Everyone else stays in 0-8.
		if (actor)
		{
			const int span = (m_npcId == 0) ? 10 : 9;
			int mode = actor->m_attackMode;
			int next = 0;
			if (mode >= 0 && mode < span)
				next = (mode + 1) % span;
			actor->SetAttackMode(next);
			Log("FORMATION button: NPC " + std::to_string(m_npcId)
				+ " stance " + AttackModeName(actor->m_attackMode));
		}
		m_gui.m_ActiveElement = -1;
	}

	if (GuiCycle* halo = PaperdollCycle(m_gui, haloID))
		halo->SetFrameIndex(actor && actor->m_combatProtected ? 1 : 0);
	if (GuiCycle* formation = PaperdollCycle(m_gui, formationID))
	{
		int frame = actor ? actor->m_attackMode : 0;
		if (frame < 0)
			frame = 0;
		if (frame > static_cast<int>(AttackMode::Manual))
			frame = static_cast<int>(AttackMode::Manual);
		formation->SetFrameIndex(frame);
	}

	// Check if close button was clicked (floating paperdolls only; embedded hides CLOSE)
	if (!m_embedded && m_gui.m_ActiveElement == m_gui.m_doneButtonId)
	{
		OnExit();
	}

	// Check if DISK button was clicked (opens load/save dialog)
	int diskID = m_serializer->GetElementID("DISK");
	if (m_gui.m_ActiveElement == diskID)
	{
		Log("DISK button clicked - opening load/save dialog");
		g_mainState->OpenLoadSaveGump();
		m_gui.m_ActiveElement = -1; // Clear active element to prevent multiple triggers
	}

	// Check if HEART button was clicked (opens stats gump / switches embedded panel to Stats)
	int heartID = m_serializer->GetElementID("HEART");
	if (m_gui.m_ActiveElement == heartID)
	{
		Log("HEART button clicked - opening stats for NPC " + std::to_string(m_npcId));
		if (m_embedded && g_mainState)
			g_mainState->SetStatsPanelMode(MainState::StatsPanelMode::Stats);
		else
			g_mainState->OpenStatsGump(m_npcId);
		m_gui.m_ActiveElement = -1; // Clear active element to prevent multiple triggers
	}

	// Handle equipment slot clicks (only if we're the interactive topmost paperdoll)
	bool isTopmostGump = IsInteractiveTopmost();
	const bool selectingTarget = g_mainState && g_mainState->m_objectSelectionMode;
	auto npcIt = g_NPCData.find(m_npcId);
	if (isTopmostGump && !selectingTarget && npcIt != g_NPCData.end() && npcIt->second)
	{
		NPCData* npcData = npcIt->second.get();

		// Get mouse position in GUI space
		Vector2 mousePos = GetMousePosition();
		mousePos.x /= g_DrawScale;
		mousePos.y /= g_DrawScale;

		// Reset pending item-drag if mouse button is released
		if (!g_InputSystem->IsLButtonDown())
		{
			m_dragStart = { 0, 0 };
			m_pendingDragObjectId = -1;
			m_pendingDragSlotIndex = -1;
		}

		for (int i = 0; i < static_cast<int>(EquipmentSlot::SLOT_COUNT); i++)
		{
			int slotID = m_serializer->GetElementID(slotNames[i]);
			if (slotID != -1)
			{
				auto element = m_gui.GetElement(slotID);
				if (element)
				{
					GuiSprite* slotSprite = dynamic_cast<GuiSprite*>(element.get());
					if (slotSprite && slotSprite->m_Sprite)
					{
						// Use m_Width/m_Height (set in Draw) so palette-overlay slots
						// keep the item hit box after the sprite texture is cleared.
						Rectangle slotRect = {
							m_gui.m_Pos.x + slotSprite->m_Pos.x,
							m_gui.m_Pos.y + slotSprite->m_Pos.y,
							slotSprite->m_Width * slotSprite->m_ScaleX,
							slotSprite->m_Height * slotSprite->m_ScaleY
						};

						if (CheckCollisionPointRec(mousePos, slotRect))
						{
							EquipmentSlot slot = static_cast<EquipmentSlot>(i);
							int objectId = npcData->GetEquippedItem(slot);

							// Double-click equipped items: open specials, else run usecode
							// (torches light/extinguish, keys, etc. — same as inventory gump).
							if (objectId != -1 && g_InputSystem->WasLButtonDoubleClicked())
							{
								auto objIt = g_objectList.find(objectId);
								U7Object* object = (objIt != g_objectList.end()) ? objIt->second.get() : nullptr;
								if (g_mainState)
									g_mainState->ClearObjectInfoTooltip();

								if (slot == EquipmentSlot::SLOT_BACKPACK)
								{
									Log("Paperdoll - Double-click on backpack, opening gump for objectId=" + std::to_string(objectId));
									if (g_mainState)
										g_mainState->OpenGump(objectId);
								}
								else if (object && object->m_shapeData && object->m_shapeData->m_shape == 761)
								{
									Log("Paperdoll - Double-click on spellbook, opening spellbook gump for NPC=" + std::to_string(m_npcId));
									if (g_mainState)
										g_mainState->OpenSpellbookGump(m_npcId);
								}
								else if (object && object->m_shapeData && object->m_shapeData->m_shape == 178)
								{
									Log("Paperdoll - Double-click on map, opening minimap gump for NPC=" + std::to_string(m_npcId));
									if (g_mainState)
										g_mainState->OpenMinimapGump(m_npcId);
								}
								else if (object && object->m_isContainer)
								{
									// Bags/sacks in hand etc.: script is often "default".
									if (object->IsLocked())
									{
										if (g_mainState)
											g_mainState->Bark(object, "Locked");
									}
									else if (g_mainState)
									{
										Log("Paperdoll - Double-click equipped container id=" +
											std::to_string(objectId) + ", OpenGump");
										g_mainState->OpenGump(objectId);
									}
								}
								else if (object)
								{
									Log("Paperdoll - Double-click on equipped shape " +
										std::to_string(object->m_ObjectType) +
										" id=" + std::to_string(object->m_ID) + ", Interact(1)");
									object->Interact(1);
								}
								break;
							}

							// Capture equipped item at press time (not when move threshold hits)
							if (objectId != -1 && g_InputSystem->IsLButtonJustDown() && !g_gumpManager->m_draggingObject)
							{
								m_pendingDragObjectId = objectId;
								m_pendingDragSlotIndex = i;
								m_dragStart = mousePos;
							}

							// Single click (without drag): shared object info tooltip
							if (objectId != -1 && g_InputSystem->WasLButtonClicked() && !g_gumpManager->m_draggingObject)
							{
								Log("Paperdoll - Single click on slot " + std::to_string(i) + ", objectId=" + std::to_string(objectId));
								auto objIt = g_objectList.find(objectId);
								if (objIt != g_objectList.end() && objIt->second && g_mainState)
								{
									g_mainState->ShowObjectInfoTooltip(objIt->second.get());
								}
								break;
							}
						}
					}
				}
			}
		}

		// Promote press-time capture to a real drag once the mouse moves a bit,
		// even if the cursor has already left the original slot.
		if (m_pendingDragObjectId != -1 && m_pendingDragSlotIndex >= 0 &&
			!g_gumpManager->m_draggingObject && g_InputSystem->IsLButtonDown() &&
			Vector2DistanceSqr(m_dragStart, mousePos) > 4)
		{
			const int objectId = m_pendingDragObjectId;
			const int slotIndex = m_pendingDragSlotIndex;
			m_pendingDragObjectId = -1;
			m_pendingDragSlotIndex = -1;

			g_gumpManager->m_draggedObjectId = objectId;
			g_gumpManager->m_draggingObject = true;
			g_gumpManager->m_dropValid = true;
			g_gumpManager->m_sourceGump = this;
			g_gumpManager->m_sourceSlotIndex = slotIndex;

			g_gumpManager->CloseGumpForObject(objectId);

			auto objIt = g_objectList.find(objectId);
			if (objIt != g_objectList.end() && objIt->second && objIt->second->m_shapeData)
			{
				const auto& img = objIt->second->m_shapeData->GetDefaultTextureImage();
				g_gumpManager->m_draggedObjectOffset = { -img.width / 2.0f, -img.height / 2.0f };

				int shape = objIt->second->m_shapeData->GetShape();
				if (shape == 761)
					g_gumpManager->CloseSpellbookForNpc(m_npcId);

				std::vector<EquipmentSlot> fillSlots = GetEquipmentSlotsFilled(shape);
				if (!fillSlots.empty())
				{
					for (EquipmentSlot fillSlot : fillSlots)
						npcData->UnequipItem(fillSlot);
					Log("Started dragging equipped item from slot " + std::to_string(slotIndex) + ", objectId=" + std::to_string(objectId) +
						" (cleared " + std::to_string(fillSlots.size()) + " fills slots)");
				}
				else
				{
					npcData->UnequipItem(static_cast<EquipmentSlot>(slotIndex));
					Log("Started dragging equipped item from slot " + std::to_string(slotIndex) + ", objectId=" + std::to_string(objectId));
				}
			}
		}
	}

	// Also allow ESC key to close
	if (IsKeyPressed(KEY_ESCAPE))
	{
		OnExit();
	}
}

// Helper function to update a sprite's texture and resize it
static void SetSpriteTexture(GuiSprite* sprite, Texture* texture)
{
	if (!sprite || !sprite->m_Sprite || !texture)
		return;

	sprite->m_Sprite->m_texture = texture;
	sprite->m_Sprite->m_sourceRect.x = 0;
	sprite->m_Sprite->m_sourceRect.y = 0;
	sprite->m_Sprite->m_sourceRect.width = texture->width;
	sprite->m_Sprite->m_sourceRect.height = texture->height;
	sprite->m_Width = texture->width;
	sprite->m_Height = texture->height;
}

void GumpPaperdoll::Draw()
{
	// CARRY weight: hide the ghost textarea (its CENTERED width-gate skipped Avatar
	// when the string was wider than the box) and draw babyblocks at the corrected
	// size (g_guiFont = babyblocks @ 8; ghost had requested 10 and looked soft).
	std::string carryWeightText;
	float carryX = 0.0f;
	float carryY = 0.0f;
	float carryW = 0.0f;
	int carryTextID = m_serializer ? m_serializer->GetElementID("CARRY") : -1;
	if (carryTextID != -1)
	{
		auto carryElement = m_gui.GetElement(carryTextID);
		if (carryElement && carryElement->m_Type == GUI_TEXTAREA)
		{
			auto carryText = static_cast<GuiTextArea*>(carryElement.get());
			carryText->m_Visible = false;
			carryX = carryText->m_Pos.x;
			carryY = carryText->m_Pos.y;
			carryW = carryText->m_Width;

			auto npcIt = g_NPCData.find(m_npcId);
			if (npcIt != g_NPCData.end() && npcIt->second)
			{
				U7Object* npcObject = g_objectList[npcIt->second->m_objectID].get();
				if (npcObject)
				{
					const int str = (m_npcId == 0 && g_Player)
						? g_Player->GetStr()
						: static_cast<int>(npcIt->second->str);
					const int currentWeight = static_cast<int>(npcObject->GetWeight());
					const int maxWeight = static_cast<int>(GetMaxWeightFromStrength(str));
					carryWeightText = std::to_string(currentWeight) + "/" + std::to_string(maxWeight);
				}
			}
		}
	}

	// Update slot sprites to show equipped items
	auto it = g_NPCData.find(m_npcId);
	if (it != g_NPCData.end() && it->second)
	{
		NPCData* npcData = it->second.get();

		// Slot name mapping
		const char* slotNames[] = {
			"SLOT_HEAD", "SLOT_NECK", "SLOT_TORSO", "SLOT_LEGS", "SLOT_HANDS", "SLOT_FEET",
			"SLOT_LEFT_HAND", "SLOT_RIGHT_HAND", "SLOT_AMMO", "SLOT_LEFT_RING",
			"SLOT_RIGHT_RING", "SLOT_BELT", "SLOT_BACKPACK"
		};

		// Debug: Log equipment check
		static bool loggedOnce = false;
		if (!loggedOnce && m_npcId == 0)
		{
			Log("Paperdoll Draw - Checking equipment for NPC " + std::to_string(m_npcId));
			loggedOnce = true;
		}

		struct EquippedIconOverlay
		{
			int x = 0;
			int y = 0;
			ShapeData* shapeData = nullptr;
		};
		std::vector<EquippedIconOverlay> iconOverlays;

		for (int i = 0; i < static_cast<int>(EquipmentSlot::SLOT_COUNT); i++)
		{
			EquipmentSlot slot = static_cast<EquipmentSlot>(i);
			int slotSpriteID = m_serializer->GetElementID(slotNames[i]);

			if (slotSpriteID != -1)
			{
				auto slotElement = m_gui.GetElement(slotSpriteID);
				if (slotElement && slotElement->m_Type == GUI_SPRITE)
				{
					auto slotSprite = static_cast<GuiSprite*>(slotElement.get());
					int objectId = npcData->GetEquippedItem(slot);

					// Update slot texture based on equipped item (highlighting is done separately via border drawing)
					if (objectId != -1 && objectId != g_gumpManager->m_draggedObjectId)
					{
						auto objIt = g_objectList.find(objectId);
						if (objIt != g_objectList.end() && objIt->second && objIt->second->m_shapeData)
						{
							U7Object* obj = objIt->second.get();
							ShapeData* iconSd = obj->m_shapeData;
							Texture* itemTexture = iconSd ? iconSd->GetTexture() : nullptr;

							// Palette-glisten icons (lit torch fire, gems, …) via
							// DrawInventoryIcon after m_gui.Draw — not VGA frame cycling.
							if (NeedsPaletteIconOverlay(obj, iconSd))
							{
								int iw = 0;
								int ih = 0;
								if (itemTexture)
								{
									iw = itemTexture->width;
									ih = itemTexture->height;
								}
								else if (Texture2D* indexTex = iconSd->GetIndexTexture())
								{
									iw = indexTex->width;
									ih = indexTex->height;
								}

								// Clear the GuiSprite so DrawInventoryIcon owns the pixels,
								// but keep the slot's hit box at the item size (Update uses
								// m_Width/m_Height; sourceRect must match too).
								SetSpriteTexture(slotSprite, g_EmptyTexture);
								if (iw > 0 && ih > 0 && slotSprite->m_Sprite)
								{
									slotSprite->m_Width = iw;
									slotSprite->m_Height = ih;
									slotSprite->m_Sprite->m_sourceRect.width = float(iw);
									slotSprite->m_Sprite->m_sourceRect.height = float(ih);
								}
								iconOverlays.push_back({
									static_cast<int>(m_gui.m_Pos.x + slotSprite->m_Pos.x),
									static_cast<int>(m_gui.m_Pos.y + slotSprite->m_Pos.y),
									iconSd
								});
							}
							else
							{
								SetSpriteTexture(slotSprite, itemTexture);
							}
						}
					}
					else
					{
						// No item equipped (or currently dragged out) - use empty texture
						SetSpriteTexture(slotSprite, g_EmptyTexture);
					}
				}
			}
		}

		// Draw all GUI elements (including slot sprites)
		m_gui.Draw();

		// Lit torch / glisten overlays on top of empty slot sprites.
		for (const EquippedIconOverlay& overlay : iconOverlays)
		{
			if (overlay.shapeData)
				overlay.shapeData->DrawInventoryIcon(overlay.x, overlay.y);
		}
	}
	else
	{
		m_gui.Draw();
	}

	// Draw weight with babyblocks at its loaded size (black, no outline).
	// Snap to integer pixels: half-pixel X from centering clips the thin trailing
	// digit (Avatar "11/36" hit a .5 offset). Left-align when wider than the box.
	if (!carryWeightText.empty() && g_guiFont)
	{
		SetTextureFilter(g_guiFont->texture, TEXTURE_FILTER_POINT);
		const float fontSize = float(g_guiFont->baseSize);
		const float textWidth = MeasureTextEx(*g_guiFont, carryWeightText.c_str(), fontSize, 1).x;
		float drawX = m_gui.m_Pos.x + carryX;
		if (carryW > 0.0f && textWidth < carryW)
			drawX += (carryW - textWidth) * 0.5f;
		drawX = floorf(drawX + 0.5f);
		const float drawY = floorf(m_gui.m_Pos.y + carryY + 0.5f);
		DrawTextEx(*g_guiFont, carryWeightText.c_str(), { drawX, drawY }, fontSize, 1, BLACK);
	}

	// Draw green borders around highlighted slots
	if (!m_highlightedSlots.empty())
	{
		static const char* slotNames[] = {
			"SLOT_HEAD", "SLOT_NECK", "SLOT_TORSO", "SLOT_LEGS", "SLOT_HANDS", "SLOT_FEET",
			"SLOT_LEFT_HAND", "SLOT_RIGHT_HAND", "SLOT_AMMO", "SLOT_LEFT_RING", "SLOT_RIGHT_RING",
			"SLOT_BELT", "SLOT_BACKPACK"
		};

		for (int slotIndex : m_highlightedSlots)
		{
			int slotID = m_serializer->GetElementID(slotNames[slotIndex]);
			if (slotID != -1)
			{
				auto element = m_gui.GetElement(slotID);
				if (element)
				{
					GuiSprite* slotSprite = dynamic_cast<GuiSprite*>(element.get());
					if (slotSprite)
					{
						// Draw green border around the slot (use at least 16x16 for empty slots)
						float width = slotSprite->m_Width * slotSprite->m_ScaleX;
						float height = slotSprite->m_Height * slotSprite->m_ScaleY;
						if (width < 16.0f) width = 16.0f;
						if (height < 16.0f) height = 16.0f;

						Rectangle slotRect = {
							m_gui.m_Pos.x + slotSprite->m_Pos.x,
							m_gui.m_Pos.y + slotSprite->m_Pos.y,
							width,
							height
						};
						DrawRectangleLinesEx(slotRect, 1.0f, Color{ 0, 255, 0, 200 });
					}
				}
			}
		}
	}

}

bool GumpPaperdoll::IsOverSlot(Vector2 mousePos)
{
	// Check for buttons (HEART, CLOSE, DISK, etc.)
	const char* buttonNames[] = { "HEART", "CLOSE", "DISK", "PEACE", "HALO", "FORMATION" };
	for (int i = 0; i < 6; i++)
	{
		int buttonID = m_serializer->GetElementID(buttonNames[i]);
		if (buttonID != -1)
		{
			auto element = m_gui.GetElement(buttonID);
			if (element)
			{
				Rectangle btnRect = element->GetBounds();
				btnRect.x += m_gui.m_Pos.x;
				btnRect.y += m_gui.m_Pos.y;
				if (CheckCollisionPointRec(mousePos, btnRect))
				{
					return true;
				}
			}
		}
	}

	// Check for equipment slots
	const char* slotNames[] = {
		"SLOT_HEAD", "SLOT_NECK", "SLOT_TORSO", "SLOT_LEGS", "SLOT_HANDS", "SLOT_FEET",
		"SLOT_LEFT_HAND", "SLOT_RIGHT_HAND", "SLOT_AMMO", "SLOT_LEFT_RING", "SLOT_RIGHT_RING",
		"SLOT_BELT", "SLOT_BACKPACK"
	};
	for (int i = 0; i < 13; i++)
	{
		int slotID = m_serializer->GetElementID(slotNames[i]);
		if (slotID != -1)
		{
			auto element = m_gui.GetElement(slotID);
			if (element)
			{
				Rectangle slotRect = element->GetBounds();
				slotRect.x += m_gui.m_Pos.x;
				slotRect.y += m_gui.m_Pos.y;
				if (CheckCollisionPointRec(mousePos, slotRect))
				{
					return true;
				}
			}
		}
	}

	return false;
}

U7Object* GumpPaperdoll::GetObjectUnderMousePointer()
{
	auto npcIt = g_NPCData.find(m_npcId);
	if (npcIt == g_NPCData.end() || !npcIt->second || !m_serializer)
		return nullptr;

	NPCData* npcData = npcIt->second.get();
	static const char* slotNames[] = {
		"SLOT_HEAD", "SLOT_NECK", "SLOT_TORSO", "SLOT_LEGS", "SLOT_HANDS", "SLOT_FEET",
		"SLOT_LEFT_HAND", "SLOT_RIGHT_HAND", "SLOT_AMMO", "SLOT_LEFT_RING", "SLOT_RIGHT_RING",
		"SLOT_BELT", "SLOT_BACKPACK"
	};

	Vector2 mousePos = GetMousePosition();
	mousePos.x = int(mousePos.x / g_DrawScale);
	mousePos.y = int(mousePos.y / g_DrawScale);

	for (int i = 0; i < static_cast<int>(EquipmentSlot::SLOT_COUNT); i++)
	{
		const int slotID = m_serializer->GetElementID(slotNames[i]);
		if (slotID == -1)
			continue;

		auto element = m_gui.GetElement(slotID);
		if (!element)
			continue;

		GuiSprite* slotSprite = dynamic_cast<GuiSprite*>(element.get());
		if (!slotSprite || !slotSprite->m_Sprite)
			continue;

		Rectangle slotRect = {
			m_gui.m_Pos.x + slotSprite->m_Pos.x,
			m_gui.m_Pos.y + slotSprite->m_Pos.y,
			slotSprite->m_Sprite->m_sourceRect.width,
			slotSprite->m_Sprite->m_sourceRect.height
		};

		if (!CheckCollisionPointRec(mousePos, slotRect))
			continue;

		const int objectId = npcData->GetEquippedItem(static_cast<EquipmentSlot>(i));
		if (objectId == -1)
			return nullptr;

		return GetObjectFromID(objectId);
	}

	return nullptr;
}

bool GumpPaperdoll::IsMouseOverSolidPixel(Vector2 mousePos)
{
	// Convert mouse position to local paperdoll coordinates
	const float localX = mousePos.x - m_gui.m_Pos.x;
	const float localY = mousePos.y - m_gui.m_Pos.y;

	// Must be inside the paperdoll itself. The sheet holds the other gumps too, so
	// without this the Equip panel claimed half the screen, wherever some other
	// gump's picture would have been.
	if (localX < 0 || localY < 0 ||
		localX >= m_data.m_textureSize.x || localY >= m_data.m_textureSize.y)
		return false;

	// Check if over solid background pixel (transparent areas let world clicks through)
	const Image* img = GetCachedGuiImage(GUMPS_TEXTURE_PATH);
	if (!img || img->data == nullptr)
		return true;

	const int texX = int(m_data.m_texturePos.x + localX);
	const int texY = int(m_data.m_texturePos.y + localY);

	if (texX < 0 || texY < 0 || texX >= img->width || texY >= img->height)
		return false;

	return GetImageColor(*img, texX, texY).a > 0;
}

bool GumpPaperdoll::HandleDrop(U7Object* object, Vector2 mousePos)
{
	if (!object)
		return false;

	bool droppedSuccessfully = false;
	int shape = object->m_shapeData->GetShape();
	std::vector<EquipmentSlot> validSlots = GetEquipmentSlotsForShape(shape);
	std::vector<EquipmentSlot> fillSlots = GetEquipmentSlotsFilled(shape);

	static const char* slotNames[] = {
		"SLOT_HEAD", "SLOT_NECK", "SLOT_TORSO", "SLOT_LEGS", "SLOT_HANDS", "SLOT_FEET",
		"SLOT_LEFT_HAND", "SLOT_RIGHT_HAND", "SLOT_AMMO", "SLOT_LEFT_RING", "SLOT_RIGHT_RING",
		"SLOT_BELT", "SLOT_BACKPACK"
	};

	auto npcIt = g_NPCData.find(m_npcId);
	if (npcIt == g_NPCData.end())
		return false;

	NPCData* npcData = npcIt->second.get();

	// FIRST: Check if mouse is directly over a container slot - if so, prioritize adding to container
	for (int slotIndex : m_highlightedSlots)
	{
		EquipmentSlot slot = static_cast<EquipmentSlot>(slotIndex);
		int equippedItemId = npcData->GetEquippedItem(slot);

		if (equippedItemId != -1)
		{
			U7Object* equippedItem = GetObjectFromID(equippedItemId);
			if (equippedItem && equippedItem->m_isContainer)
			{
				// Check if mouse is over this container slot
				int slotID = m_serializer->GetElementID(slotNames[slotIndex]);
				if (slotID != -1)
				{
					auto element = m_gui.GetElement(slotID);
					if (element)
					{
						GuiSprite* slotSprite = dynamic_cast<GuiSprite*>(element.get());
						if (slotSprite)
						{
							float width = slotSprite->m_Width * slotSprite->m_ScaleX;
							float height = slotSprite->m_Height * slotSprite->m_ScaleY;
							if (width < 16.0f) width = 16.0f;
							if (height < 16.0f) height = 16.0f;

							Rectangle slotRect = {
								m_gui.m_Pos.x + slotSprite->m_Pos.x,
								m_gui.m_Pos.y + slotSprite->m_Pos.y,
								width,
								height
							};

							if (CheckCollisionPointRec(mousePos, slotRect))
							{
								// Mouse is over a container slot - check weight and add to container
								U7Object* rootNPC = GetRootNPCFromContainer(equippedItem);
								float itemWeight = object->GetWeight();
								bool canCarry = true;

								if (rootNPC != nullptr)
								{
									float remainingCapacity = rootNPC->GetRemainingCarryCapacity();
									if (itemWeight > remainingCapacity)
									{
										canCarry = false;
										AddConsoleString("Too heavy! Cannot carry that much.", RED);
										Log("Drop failed: Item weight " + std::to_string(itemWeight) +
											" exceeds NPC remaining capacity " + std::to_string(remainingCapacity));
									}
								}

								if (canCarry)
								{
									if (equippedItem->AddObjectToInventory(object->m_ID))
									{
										object->m_InventoryPos = { 0, 0 };
										Log("Added item to equipped container in slot " + std::to_string(static_cast<int>(slot)));
										return true;
									}
									// Lit torch etc. rejected — do not claim the drop succeeded.
									return false;
								}
								// Exit early - we tried to drop on container
								return false;
							}
						}
					}
				}
			}
		}
	}

	// SECOND: If not dropped on container, try to equip if item is equippable
	if (!validSlots.empty())
	{
		// Check if mouse is over a specific highlighted slot
		EquipmentSlot targetSlot = EquipmentSlot::SLOT_COUNT;
		if (!m_highlightedSlots.empty())
		{
			// Check each highlighted slot to see if mouse is over it
			for (int slotIndex : m_highlightedSlots)
			{
				EquipmentSlot slot = static_cast<EquipmentSlot>(slotIndex);
				// Check if this is a valid slot for this item
				if (std::find(validSlots.begin(), validSlots.end(), slot) != validSlots.end())
				{
					// Get slot sprite bounds to check mouse position
					int slotID = m_serializer->GetElementID(slotNames[slotIndex]);
					if (slotID != -1)
					{
						auto element = m_gui.GetElement(slotID);
						if (element)
						{
							GuiSprite* slotSprite = dynamic_cast<GuiSprite*>(element.get());
							if (slotSprite)
							{
								float width = slotSprite->m_Width * slotSprite->m_ScaleX;
								float height = slotSprite->m_Height * slotSprite->m_ScaleY;
								if (width < 16.0f) width = 16.0f;
								if (height < 16.0f) height = 16.0f;

								Rectangle slotRect = {
									m_gui.m_Pos.x + slotSprite->m_Pos.x,
									m_gui.m_Pos.y + slotSprite->m_Pos.y,
									width,
									height
								};

								if (CheckCollisionPointRec(mousePos, slotRect))
								{
									targetSlot = slot;
									break;
								}
							}
						}
					}
				}
			}
		}

		// If we found a specific target slot, try that first; otherwise try all valid slots.
		// Prefer the drag's original slot when re-equipping on this same paperdoll so a
		// failed backpack drop does not jump the torch to the other hand.
		std::vector<EquipmentSlot> slotsToTry;
		if (targetSlot != EquipmentSlot::SLOT_COUNT)
		{
			slotsToTry.push_back(targetSlot);
			for (EquipmentSlot slot : validSlots)
			{
				if (slot != targetSlot)
					slotsToTry.push_back(slot);
			}
		}
		else
		{
			slotsToTry = validSlots;
		}
		if (g_gumpManager && g_gumpManager->m_sourceGump == this
			&& g_gumpManager->m_sourceSlotIndex >= 0
			&& g_gumpManager->m_sourceSlotIndex < static_cast<int>(EquipmentSlot::SLOT_COUNT))
		{
			const auto srcSlot = static_cast<EquipmentSlot>(g_gumpManager->m_sourceSlotIndex);
			if (std::find(validSlots.begin(), validSlots.end(), srcSlot) != validSlots.end())
			{
				slotsToTry.erase(std::remove(slotsToTry.begin(), slotsToTry.end(), srcSlot), slotsToTry.end());
				slotsToTry.insert(slotsToTry.begin(), srcSlot);
			}
		}

		// Wearing an item counts its weight against the wearer's STR limit, as
		// carrying it does; volume plays no part in equipping. The dragged item
		// has already left its source, so this is right even when it comes out
		// of the wearer's own pack.
		if (npcData->m_objectID > 0)
		{
			auto wearerIt = g_objectList.find(npcData->m_objectID);
			U7Object* wearer = (wearerIt != g_objectList.end()) ? wearerIt->second.get() : nullptr;
			if (wearer)
			{
				const float itemWeight = object->GetWeight();
				const float remainingCapacity = wearer->GetRemainingCarryCapacity();
				if (itemWeight > remainingCapacity)
				{
					AddConsoleString("Too heavy! Cannot carry that much.", RED);
					Log("Equip failed: item weight " + std::to_string(itemWeight) +
						" exceeds remaining capacity " + std::to_string(remainingCapacity));
					return false;
				}
			}
		}

		// Try each slot in order (target slot first if specified)
		for (EquipmentSlot slot : slotsToTry)
		{
			// If item has explicit fills, check all those slots are empty
			// Otherwise just check the single slot
			bool allSlotsEmpty = true;
			if (!fillSlots.empty())
			{
				// Multi-slot item (e.g., crossbow, gauntlets) - check ALL fill slots
				for (EquipmentSlot fillSlot : fillSlots)
				{
					if (npcData->GetEquippedItem(fillSlot) != -1)
					{
						allSlotsEmpty = false;
						break;
					}
				}
			}
			else
			{
				// Single-slot item - just check this slot
				allSlotsEmpty = (npcData->GetEquippedItem(slot) == -1);
			}

			if (allSlotsEmpty)
			{
				// Equip: if fills is specified, use those slots; otherwise just the single slot
				if (!fillSlots.empty())
				{
					for (EquipmentSlot fillSlot : fillSlots)
					{
						npcData->SetEquippedItem(fillSlot, object->m_ID);
					}
				}
				else
				{
					npcData->SetEquippedItem(slot, object->m_ID);
				}
				Log("Equipped shape " + std::to_string(shape) + " to slot " + std::to_string(static_cast<int>(slot)) +
					" (fills " + std::to_string(fillSlots.size()) + " slots)");
				return true;
			}
		}

		Log("Cannot equip - required slots are occupied");
	}
	else
	{
		Log("Cannot equip shape " + std::to_string(shape) + " - not an equippable item");
	}

	// THIRD: If not equipped and not dropped yet, check if there are any highlighted container slots as fallback
	for (int slotIndex : m_highlightedSlots)
	{
		EquipmentSlot slot = static_cast<EquipmentSlot>(slotIndex);
		int equippedItemId = npcData->GetEquippedItem(slot);

		if (equippedItemId != -1)
		{
			U7Object* equippedItem = GetObjectFromID(equippedItemId);
			if (equippedItem && equippedItem->m_isContainer)
			{
				// Check weight capacity
				U7Object* rootNPC = GetRootNPCFromContainer(equippedItem);
				float itemWeight = object->GetWeight();
				bool canCarry = true;

				if (rootNPC != nullptr)
				{
					float remainingCapacity = rootNPC->GetRemainingCarryCapacity();
					if (itemWeight > remainingCapacity)
					{
						canCarry = false;
						AddConsoleString("Too heavy! Cannot carry that much.", RED);
						Log("Drop failed: Item weight " + std::to_string(itemWeight) +
							" exceeds NPC remaining capacity " + std::to_string(remainingCapacity));
						return false;
					}
				}

				if (canCarry)
				{
					if (equippedItem->AddObjectToInventory(object->m_ID))
					{
						object->m_InventoryPos = { 0, 0 };
						Log("Added item to equipped container in slot " + std::to_string(static_cast<int>(slot)) + " (fallback)");
						return true;
					}
					return false;
				}
			}
		}
	}

	return false;
}
