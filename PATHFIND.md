# furroy's NPC Pathfinding Notes  10/23/2025

Only implemented in Sandbox mode.  To enable in Trinsic Demo, each NPC honors its m_followingSchedule, so when an NPC is controlled by a cutscene it just needs to set this flag appropriately.

Use red/green square in upper left corner of the screen to toggle schedules on/off (m_npcSchedulesEnabled)  Loops through all NPCs to toggle their m_followingSchedule.

Added F10 to toggle pathfinding debug tiles. Green is walkable, red is not.

Added F7 to toggle being able to move static objects to help debug pathing.

NPCs will open doors standing in their way by using door->Interact()

Made some fixes so both sides of double doors open properly. These might not be the "correct" fixes, but they do open/close properly. They do not open in tandem and perhaps they should?

Pressing right arrow -> bumps time to next whole hour to help test schedule changes.

Added FPS display in lower right corner to aid debugging.

When lua debug is on, clicking NPCs will output their schedule (sorted by time) in the debug console. If currently pathfinding, it will show their waypoints.

Updated tile path costing values in Redist\Data\terrain_walkable.csv Note: these must be greater than 0!

Updated red/green tiles to show an array of colors to more easily see path costs

Updated doors in shapedata.dat and a couple lua scripts so they open/close when clicked.

When F10 is active, clicking an NPC that has active astar waypoints will plot them in blue tiles

# KNOWN ISSUES

A couple NPCs have crazy longs paths and the astar gives up before a path is found.

# 2026-08-11 pathfinding climb / stacking work

- Standable tops: any solid with TFA height (crates, boxes, chests…) plus floors/stairs allowlist.
  Surface Y = obj.y + TFA height (roofs/flats: plane at m_Pos.y). Step limit MAX_CLIMBABLE_HEIGHT (1.0).
  Height-2 props (barrels, tables) need intermediate steps.
- Tile overlap for pathfinding uses TFA SE-origin footprints (not iso draw bboxes).
- A* walkable cache is height-aware; neighbors emit same/up/down surfaces within one step.
- Diagonal moves require both orthogonal corners free (no corner-cutting).
- maxNodesToExplore raised 500 → 4000; hierarchical threshold 240 → 48.
- Path smoothing removes redundant waypoints (Bresenham walkability).
- Right-click pathfind targets tile centers + standable surface Y (including crate tops).

# 2026-08-13 robustness / NPC slide

- All units wall-slide in UpdateMovement (prefer slide that still approaches dest).
- Micro-step slide: if full deltav blocked, try 50% then 25% step with same axis slide.
- Discrete climb snap on path-follow when dest Y is within one step and XZ is close.
- Stuck recovery: skip next waypoint after ~10 blocked frames; repath to final goal
  after ~28; give up after ~60.
- Near-dest snap when blocked within 0.55 tiles XZ.
- Manual TryMove clears path waypoints so click-path cannot fight steer.

# 2026-08-13 A* speed

- CheckTileWalkable: single GetOverlappingObjects (heights derived, no double scan).
- GetWalkableSurfaceHeightsFromObjects for reuse.
- ValidateMove: removed unused overlapping-objects fetch.
- A* move-cost cache per (x,z); node pool reuses open keys / skips closed.
- Hierarchical intermediates carry start.y (not forced ground).

# 2026-08-15 stairs / curtains

- Climb rewrite removed hard skips for curtains (657/678) and treated stairs as
  solid volumes → stair tiles blocked at ground, curtains impassable.
- Pass-through objects (curtains): never block, not stand surfaces.
- Non-blocking walk surfaces (floors/stairs/rugs/bridges; not crates): never
  block body volume; still contribute stand heights for climbs.

# 2026-08-15 1-tile climb steps on tall solids

- Tall standables (fence height 2, stair-on-fence, etc.) emit intermediate
  surface heights every MAX_CLIMBABLE_HEIGHT (1.0) between base and top.
- CanStandOnSurface / ValidateMove allow feet anywhere in [base, surface]
  of a standable object (intermediate rungs), not only the exact top.
- Manual walk prefers highest reachable surface within one step.

# 2026-08-15 roof walk over walls

- ValidateMove used full iso draw AABBs for collision; wall art boxes extend
  through upper floors and blocked roof movement.
- Collision Y is clamped to TFA logical [base, surface]; objects with top at
  or below feet never block (roof over wall).

# SANDBOX TEST (chimney stairs)

1. F10 path debug; F7 if needed to move statics.
2. Place height-1 crates as steps (offset each level).
3. Double-right-click ground → crate → higher crate / roof ledge.
4. 1-tile hallways should path orthogonally without wall clips.

# 2026-10 three-tier pathfinding (combat FPS)

Policy matching Exult / original Black Gate cost model:

| Who / situation | API | Budget |
|---|---|---|
| Monsters (combat chase) | `FindMonsterChasePath` | Straight line if clear → greedy slide → tiny Monster Fast (`max_cost` clamp 2×est, 18..48). Never Full A*. |
| NPC schedules | `FindFastPath` | Exult Fast: current-floor A*, `max_cost` clamp(2×est, 8..64). Async workers unchanged. |
| Avatar + party unknown→unknown | `FindPath` (Full) | Climb-aware; Actor-like `max_cost` ~3× estimate (floor 96). Soft concurrency cap 6. |

Combat chase (`EngageCombatTarget`) repaths only when path missing, stuck, target changed, goal drifted ≳2.5 tiles, or cooldown (~0.35 s) — never every frame.

Telemetry (`Redist/telemetry.txt`): per-second `#FindPath` by tag (`Monster`, `ScheduleFast`, `AvatarParty`, `StuckRepath`, `Other`) with call count / ms / nodes.

`kCombatStateEnabled` re-enabled after this policy landed.

# 2026-10 swamp walkability

- Swamp shapes 22 and 113–117 are **impassable** in `terrain_walkable.csv` (cost 99),
  matching Exult (you cannot walk into swamps).
- Earlier pass briefly set them to cost 5 and trusted CSV over TFA so key-drive
  could enter; reverted once Exult behavior was confirmed.
- `CanStandOnSurface` still trusts a warm ground-cost map over TFA when CSV says
  walkable, so F10 overlay and ValidateMove stay aligned for other tiles.

# 2026-12-04 NPC pathfinding rework

All NPCs (not the Avatar or party) now share one planner and one mover.

- **Every NPC is simulated every frame**, near the Avatar or not. No more
  "wake into the interest bubble" teleport snap. (MainState object loop adds
  all of g_NPCData; U7Object::NPCUpdate.)
- **Planner**: `PathfindingSystem::FindNpcPath`. Flat tile A* over a 256x256
  window, using a per-tile ground stand cache (`GetGroundStand`, refreshed by
  NotifyPathfindingGridUpdate). Climb-aware search is used only when the start
  or goal is above the ground floor.
  - Terrain costs are flat (`terrain_walkable.csv`: 1, roads 0.8, fords 1.5,
    muck 2). Indoor floors no longer beat outdoor grass.
  - Doors are costed steps: locked = wall, closed = +2 (and only for
    characters with intelligence >= 6), open = +0.5.
  - Tiles inside *other* buildings (roof groups) cost +1.5, so houses are not
    shortcuts. The start and goal buildings are free.
  - A goal nobody can stand on (bed, counter) moves to the nearest stand tile
    in the same building.
  - Long walks come back in legs (`outPartial`); the next leg is planned when
    the NPC reaches the end of the current one.
  - Paths are straightened only where a body-wide corridor is clear, never
    across doors or height changes.
- **Queue**: `MainState::EnqueueNpcPathRequest` / `ProcessNpcPathQueue`.
  Schedule and Lua activity walks are planned on the main thread, 4 ms per
  frame (40 ms while the screen is black at game start). No worker threads.
  `request_pathfind` returns an id; `is_path_ready(id)` turns true once applied.
- **Mover**: `U7Object::UpdateNpcPathMovement`. Walks waypoint to waypoint and
  checks each new tile with the planner's own test (`CanNpcEnterTile`). No
  wall-sliding or waypoint skipping. Waits for a character in the way, replans
  around them, and walks through after 3 s rather than deadlock.
- **Doors**: the NPC opens a closed door when it steps into it and closes it
  once it is 2 tiles further away than its closest approach (original
  Route::checkDoorDistance), never on someone standing in the doorway.
- **Schedules**: the schedule spot is snapped to a stand tile in the same
  building. Activities start only once the walk arrives. After 4 failed walks
  the NPC takes up the activity where it stands until the next slot.
- Tests: `PathfindingTests` (CTest) builds a small synthetic town and checks
  the planner's rules.

# 2026-12-04 party follow rework

Party members follow the Avatar in the original formation (partymov.c):
the Avatar leads, then rows of 2, 3 and 2, two tiles apart. Code:
`PartyFormation.h/.cpp`, `MainState::MaybeUpdatePartyFollowing`.

- **Facing** comes from where the Avatar has been walking (his trail), not his
  exact facing. Like the original's TurnFormation, it turns a quarter when the
  heading is 90 degrees off and a half turn at 135-180, so small turns do not
  swing every slot into a wall.
- **Reach map**: a flood fill of the tiles the Avatar can walk to within 8
  tiles, with the surface height each is reached at
  (`PathfindingSystem::FindStandHeight`). Rebuilt when he changes tile and
  twice a second.
- **Slots are checked.** A slot is used only if it is reachable almost directly
  (steps <= distance + 1, so no detour round a wall), not ahead of the Avatar,
  and in the same building as him. Otherwise the follower takes the nearest
  usable tile within 2 of its slot, and failing that a tile on the Avatar's
  trail (single file on narrow bridges and corridors).
- **No blind walking.** A follower walks an A* path to its spot, or the
  Avatar's own trail (tiles he stood on, at his height, so it crosses bridges),
  or stands still. It replans when its spot moves 1.5 tiles off the end of its
  path or it is stuck, at most 2 followers per frame.
- **Teleports** only when the player cannot see the follower: off-screen and
  more than 25 tiles away, or off-screen and lost for 3 s. A follower lost for
  10 s is moved even on screen rather than left stuck.
- **Standing still**: the formation is worked out for an anchor tile (with a
  little hysteresis at tile edges) and kept until the anchor, facing or party
  changes. Once the Avatar rests, a follower within about a tile of its spot,
  or blocked by a friend near it, settles and stays put until he moves on.
- Downed and sleeping members drop out of the formation and the rest close up,
  as in the original.
- Tests: `PathfindingTests` covers the slot table, turning, a 1-wide bridge over
  a river, posts on slots and a house wall beside the Avatar.
