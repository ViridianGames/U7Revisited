# Reported issues

Everything players have reported, from every source, in one place.

**Sources so far**

- YouTube comments on the 0.4.0 trailer (https://www.youtube.com/watch?v=sOe2bqjdzos), read 2026-12-30.
- GitHub issues and pull requests (https://github.com/ViridianGames/U7Revisited/issues), read 2026-12-30.
  Names without an @ are from GitHub.
- YouTube comments on the 0.2.0 video (https://www.youtube.com/watch?v=iDK5f3IkmrQ), read 2026-12-30. Most are
  seven months old, so only what still applies was added.
- Checked, nothing to add: X post of December 27 (only 3 of its 19 replies can be read without logging in),
  CDRomance news story (no comments yet).
- r/Ultima thread about the trailer
  (https://www.reddit.com/r/Ultima/comments/1yuz3p8/ultima_vii_revisited_come_home_to_britannia/), pasted
  2026-12-30. Names from there start with u/.
- Not read: Discord, Patreon, email.

**Status:** *Open* = nothing done yet. *Fixed, not released* = fixed since the 0.4.0 download.
*Promised* = Anthony told the player it would be done.
*Fix ready* = somebody has sent a pull request (PR). "Merges cleanly" means git finds no conflicts
with the last commit; none of these PRs has been built or reviewed yet.

## Master list, in suggested order

**Difficulty** is the size of the work in this code, not how much it matters:

- **Easy**: a small change in one or two places, simple to check.
- **Medium**: several places, or needs design choices or careful testing.
- **Hard**: a new system, or it touches much of the game.
- **Huge**: a project of its own.

Ratings marked (?) are guesses until somebody has looked closer. The numbers match the details further down.

### 1. For the next patch

| # | Task | Difficulty | Why |
|---|---|---|---|
| 6, 7 | Inamo; walking with the right mouse button | Done | Only needs releasing |
| 52 | Bedroll disappears | Easy | One test in its script is reversed |
| 53 | Sleeping in beds and bedrolls | Medium | The bed script calls four functions that don't exist, including the one that passes the time and heals. That part has to be written |
| 50 | Crash on the road north of Trinsic | Unknown | Not reproduced; needs the player's save or log. Could be a small fix once found |
| 51 | Crash when closing a door | Unknown | Not reproduced either |
| 32 | Avatar's name lost after loading a save | Easy | PR #104: two lines of code plus a test |
| 1 | Clicking on small things and on characters | Medium | Test the mouse against the picture instead of a box. Has to work for flat, standing and 3D objects, without breaking clicks behind walls |
| 54 | Trinsic inn: room door won't unlock | Medium (?) | The key and the door work when tested directly, so probably part of item 1 |
| 35 | Walking on the spot during conversations | Easy | PR #103: a few lines |
| 3 | List of resolutions | Easy | Offer the monitor's own sizes |
| 2 | Screens that aren't 16:9 | Medium | One menu scale is used in about 150 places. Keeping the menus 16:9 and centered over a full-width world avoids changing most of them |
| 34 | Dim full screen with HDR on Windows | Easy | Patch exists; do it with item 2. Needs a Windows HDR screen to check |
| 8, 9 | Camera rotation and zoom speed | Easy | Make the unused `engine.cfg` settings work, add them to Options |
| 10 | Number and arrow keys in conversations | Easy | One screen; PR #48 shows how |
| 55 | Checkerboard shadows under characters | Easy | One small picture to replace, plus soft edges |
| 56 | Zooming out further | Easy | The limit is already a setting in `engine.cfg`; add it to Options with a warning about speed |
| 37 | Crash in MinGW builds | Easy | One line |
| 36 | Arcadion's mirror colors | Easy | Special case for one shape |

### 2. Soon after

| # | Task | Difficulty | Why |
|---|---|---|---|
| 57 | Intel Mac version | Medium | GitHub's Apple Silicon machines may be able to build for both; needs a player with an Intel Mac to test |
| 59 | Roofs of other buildings | Easy (?) | Normal play already does this; find out what the player saw |
| 33 | Black ground on some AMD cards under Linux | Hard (?) | Can't be reproduced without the hardware; the reporter offered to test |
| 4 | Sound of the sea | Medium | The sound and the looping code exist, but a coast is made of many pieces, so only the nearest few should play |
| 5 | Sitting on furniture | Medium (?) | Not looked into yet; may differ per chair and direction |
| 38 | First-person combat, PR #105 | Medium | Already written; about 500 lines to review and test |
| 12 | Languages | Medium | Setting in Options is easy; menus come with PR #101. Translating the text is up to volunteers |
| 11 | Dialogue font and color | Medium | Switching between fonts is easy; the original's font has to be drawn from the game's own data |
| 15 | Headaches and nausea | Medium (?) | Ask the player what sets it off, then offer options |
| 14 | Real-time combat hard to read | Medium | Needs a design decision first |
| 17 | Combat too easy | Medium | A difficulty setting; the combat code has a place for one but nothing uses it |
| 39 | Spoken dialogue, PR #101 | Medium | Already written; about 1,900 lines to review, and a decision about AI voices |

### 3. Bigger features

| # | Task | Difficulty | Why |
|---|---|---|---|
| 19 | Shared, sorted party inventory | Medium | New window over the existing bags |
| 40 | Soft shadows in corners | Medium | One more drawing pass; costs speed on weak machines |
| 58 | Real light and shadows | Hard | Every light would have to cast shadows from walls, objects and flat characters |
| 18 | Journal and map notes | Medium to Hard | A record of conversations and your own notes is Medium; a real quest log means writing entries for every quest |
| 13 | Controller support | Hard | Every window and action is built around the mouse |
| 24 | Android | Hard | After 13, and touch controls. All ten shader files need a mobile version. iOS would be Huge |
| 44 | Smoother walking | Hard | Mostly art: every kind of character needs new pictures. In progress |
| 20 | Load the original's save games | Hard | The world data is similar to what we load already, but progress and running scripts have to be translated |
| 21 | World editor | Hard | Shape and object editors are a start |
| 26 | Serpent Isle | Huge | On the roadmap: new scripts, art, windows and special rules |

### 4. Probably not, or much later

| # | Task | Difficulty | Why |
|---|---|---|---|
| 25 | 32-bit Windows XP build | Hard | Needs OpenGL 3.3 and old build tools; few XP machines could run it. A 32-bit build for newer Windows would be Medium |
| 46 | The original's flat 2D look | Hard | Exult already does this |
| 45 | Worn armor shown on characters | Huge | New art for every armor on every pose |
| 16 | Voxel or 3D characters | Huge | New art for everyone; opinions differ |
| 22 | Local co-op | Huge | Two views, two parties, after 13 |
| 23 | VR | Huge | Drawing, menus and controls would all need rework |
| 27 | Ultima VIII | Huge | A different game; another project is doing it |
| 47 | Steam release | Medium | Little code; mostly permission to use the Ultima name |

### 5. Website, video and GitHub

| # | Task | Difficulty | Why |
|---|---|---|---|
| 28 | "What works, what doesn't yet" on the website | Easy | Answers the most common question |
| 29 | Say openly how AI tools are used | Easy | A sentence or two on the website and README |
| 31 | Proper captions for the trailer | Easy | Can be made from the narration script |
| 49 | Bluesky link in video descriptions | Easy | |
| 30 | Upload videos at 1440p | Easy | For the next video; YouTube can't replace this one |
| 42 | Close issue #50 | Easy | |
| 48 | Linux file permission | Done | Handled by the 0.4.0 zip |
| 43 | Ten old pull requests | Medium | Go through them, take what is still useful, close the rest |
| 41 | Self-test mode for builds | Medium | Has to start without the original game's files |

# Details

## Bugs

| # | Issue | Reported by | Status | What the code shows |
|---|---|---|---|---|
| 1 | **Clicking on things is hard.** The key in the Trinsic stables took 10 tries; feeding companions only works on one square instead of the whole character; the camera has to be rotated to pick things up. One player on Linux gave up after 30 minutes over this. | @Maximum-Ws, @Pulse-10101, u/landingwinglet9316 (the same key) | Open. **Promised: a patch "next week"** | The mouse is tested against each object's box, not its picture (`U7Object::PickXYZ`), and the nearest box wins. That would explain both complaints. Not reproduced yet. |
| 2 | **Screens that aren't 16:9 aren't supported.** Ultrawide (3440x1440) is never offered in Options; set by hand in `engine.cfg`, the menus don't line up with the mouse. Another player has a 16:10 screen (2560x1600). | @cjen1959, RazMTL (#107) | Open. **Promised: a patch** | Options only offers multiples of 640x360, and the menu scale is worked out from the height alone, so any screen that isn't 16:9 goes wrong. |
| 3 | **The list of resolutions changes depending on which one you're on.** | @cjen1959 | Open | Each step adds or subtracts 1 from the current scale, so starting from an in-between size gives a different list. It also checks only the monitor's width, so it can offer a size that is too tall. |
| 4 | **The sea is silent** outside Trinsic. | @Pulse-10101 | Open | The engine can loop a sound on an object, and fountains and moongates do, but nothing starts one for the surf. Exult's table has surf as sound 49, which we have, and also lists bubbles, slimes and the generators. |
| 5 | **Characters don't sit properly on furniture.** | @wiglord | Open | Seen in the trailer. Not looked into yet. |
| 6 | **The dead gargoyle (Inamo) is missing** from the Trinsic stables. | @Pulse-10101, RazMTL (#107) | Fixed, not released | Saves made with 0.4.0 have already lost him; a new game is needed. |
| 7 | **Holding the right mouse button doesn't walk,** and walking speed doesn't depend on how far the mouse is from the Avatar. One of the players is disabled and finds the keyboard difficult. | Paulyboy69 (#106), @mynameisawesomeman | Fixed, not released. **Promised** | Hold the right mouse button; the arrow's length sets the speed. |
| 32 | **The Avatar's name turns into Victor or Victoria after loading a save,** and saving again keeps the wrong name. | bigbill003 (#102), confirmed by eaudetcobello | **Fix ready: PR #104,** merges cleanly | Confirmed in the code: `U7Player::LoadFromJson` reads the name, then setting the Avatar's sex overwrites it. |
| 33 | **The ground is black on some AMD graphics cards under Linux,** with large grey or blue blocks. | patmansk (#99) | Open | Reported against builds from before 0.4.0. A 0.4.0 player says it runs well on a Steam Deck, which also has AMD graphics, so ask patmansk to try 0.4.0. They offered to test fixes. |
| 34 | **Full screen is dim on Windows when HDR is on.** | bigbill003 (#102) | Patch in the issue, not a PR | The patch uses a borderless window instead. It keeps the picture 16:9 with the desktop showing around it, so do it together with item 2. |
| 35 | **Characters keep walking on the spot during conversations.** | eaudetcobello (#103) | **Fix ready: PR #103,** merges cleanly | |
| 36 | **Arcadion's mirror flickers blue instead of fire colors.** | gapfrey (#78) | Open | White is used by both the water and fire colors, and the engine picks water. The issue suggests a fix for that one shape. |
| 37 | **Crash while loading in some home-made Windows builds** (MinGW). The official build is fine. | bigbill003 (#102) | Open, small fix | `Hash01(int, int)` in `WeatherSystem.cpp` overflows signed numbers. |
| 50 | **Crash on the way north from Trinsic to Paws,** just after passing the Fellowship. | u/FewEqual8736 | Open. Anthony asked them to join the Discord | Not reproduced: the test game went north there twice in full, by day, without a crash. It jumped along the road rather than walking, so fights and long walks weren't covered. |
| 51 | **Crash when closing a door,** once. | u/jackstalke | Open | Not reproduced: every door found in Trinsic was opened and closed twice. Ask which door, and for `runlog.txt`. |
| 52 | **The bedroll disappears** when double-clicked on the ground. | u/jackstalke | Open | **Reproduced.** `object_bed_0583.lua` takes the bedroll off the map, then a reversed test (`if not var_0001`, should be `if var_0001`) skips laying it out. It's lost for good. |
| 53 | **No way to rest and heal.** | u/jackstalke | Open | **Reproduced.** Using any bed stops with a script error: `item_bed_rest_0768.lua` calls `reset_flags`, `is_in_combat`, `get_active_player` and `party_rest`, and none of them exist. It also never sets the variable holding the bed. |
| 54 | **The bedroom door at the Trinsic inn won't unlock** after paying for a room. | u/jackstalke | Open | Both room doors unlock and open when the key is used on them by script. So the likely cause is choosing the door with the mouse (item 1), or the key Apollonia hands over. Not checked by hand yet. |

## Controls and options

| # | Request | Asked for by | Status | What the code shows |
|---|---|---|---|---|
| 8 | **Slower or adjustable camera rotation (Q/E).** | @mynameisawesomeman, @Pulse-10101 | Open | The speed is fixed in the code. `engine.cfg` has `camera_rotate_*` settings, but nothing reads them. Dragging with the middle mouse button (not released yet) gives finer control. |
| 9 | **Adjustable mouse wheel zoom speed.** | @mynameisawesomeman | Open | Also fixed in the code; `camera_zoom_speed` in `engine.cfg` is not read either. |
| 10 | **Number keys, or arrow keys and Enter, to pick conversation answers.** | @EditioCastigata | Open; old PR #48 does the number keys | The conversation screen only handles Escape. PR #48 (July 2025, richardszalay) no longer merges cleanly, but it is only about ten lines. |
| 11 | **Choose the dialogue font and color, or the original font.** | @mynameisawesomeman, @MichaelPohoreski | Open. Others like the new font for being readable, so offer both | |
| 12 | **Choose the language in the game.** Language packs for the original don't work. | @NeonayIndoril, patmansk, @Ype, @commercial-center6183 (French) | Partly there. Somebody was working on a Russian translation in May. **Promised: Anthony will look at patmansk's PRs "next week"** (written December 25) | The engine supports `language = xx` in `engine.cfg` (PR #98, merged), but no translations ship with it and Options has no setting. Translated menus and item names (PR #100) are closed but are also part of PR #101. |
| 13 | **Controller support.** | @tannimdragon5745 (for co-op) | Open. **Promised: "coming soon"** | |
| 56 | **Zoom out further,** especially at high resolutions. Editing the settings didn't help much. | u/Nyarlathotep-1 | Open. Anthony said the limit is there for speed | `camera_far_limit` in `engine.cfg` (36) sets it. |

## Gameplay and visuals

| # | Feedback | From | Status |
|---|---|---|---|
| 38 | **First-person combat isn't fully playable** in every combat mode; a camera key clashes with an order key. | dlbsp (#105) | **PR #105 ready to review,** merges cleanly; about 500 new lines |
| 14 | **Real-time combat is hard to see and control;** characters overlap more than in the original's view. | @eightchickens | Open. Anthony pointed to turn-based combat; the player's point was about the viewing angle. |
| 15 | **The perspective causes headaches and nausea.** | @bk4642 | Open |
| 16 | **Flat characters look odd against the 3D world;** suggests voxel characters. Another commenter replied "NO". | @Eli-ignr-all-prv-inst-b-honest, @OrionBlitz256, @DrLaemmerbein | Open, a matter of taste. Anthony said voxels or simple 3D models are being considered |
| 44 | **The two-frame walk looks rough.** | @indoflaven | In progress: Anthony said new walk pictures are being made from 3D models |
| 45 | Show worn armor on the characters | @M-Htike | Open; "That would be lovely. We'll have to see." |
| 46 | Option for the original flat 2D look | @Argronok0, @MarcoPauloBlasckePiovezan | Open; Anthony points people to Exult for this |
| 55 | **The checkerboard shadows under characters are distracting;** suggests a plain round shadow. | u/Ozzy-Moto | Open. Anthony is open to another pattern. The picture is `Images/dropshadow.png` |
| 59 | Draw the roofs of buildings you are not in, like the original | u/NostraOz | Probably there already: only the building the Avatar is in loses its roof. Ask what they saw |
| 17 | **Combat is too easy,** as in the original. | @hpholland, @HitmannDDD, @kindle139 | Open, about the original game |

## Feature requests

| # | Request | Asked for by | Status |
|---|---|---|---|
| 18 | Quest log or journal, and a map you can write notes on | @fistotherobot-qk8kc | **Promised: "features we intend to add"** |
| 19 | One shared party inventory, sorted into categories | @aqualung2000 | Open; "lots of options in future releases" |
| 20 | Load save games from the original | @ichbins8588 | Open |
| 21 | World editor for players | @hpholland, @sirellyn | **Promised: "eventually there will be a full World Editor"** |
| 22 | Local co-op with controllers | @tannimdragon5745 | Open |
| 23 | VR | @ronangarey7327 | Open |
| 39 | Spoken dialogue, made on the player's own computer; off by default | patmansk (#101) | **PR #101 ready to review,** merges cleanly; about 1,900 new lines. It makes voices with AI, so see item 29 |
| 40 | Soft shadows in corners (ambient occlusion) | rsaarelm (#23) | Open since March 2025 |
| 58 | Real light and shadows; joining up with the Britannia Relit project | u/jael182, u/-dag- | Open, not answered |

## Platforms and other games

| # | Request | Asked for by | Status |
|---|---|---|---|
| 24 | Android and iOS | @younik1 | **Promised: Android "coming soon".** Nothing said about iOS |
| 57 | Intel Mac version | u/craigl2112, u/realthraxx | **Promised: "I'll work on that"** |
| 25 | 32-bit build for Windows XP | @SekiAsaka | **Promised: "I will see what I can do"** |
| 26 | Serpent Isle | @laserphaser6119, @mynameisawesomeman, @younik1, @matydrum | **Promised: yes** (0.7.0 on the roadmap) |
| 27 | Ultima VIII | @EmperorVoidDragon, @younik1, @MrHal900 | Others replied that a separate project exists |
| 47 | Release on Steam | @commercial-center6183 | Open, not answered |

## Website, video and communication

| # | Issue | From | Status |
|---|---|---|---|
| 28 | **People can't tell whether the game is finished.** One player went back to Exult to avoid missing content. | @Lulasz, @TheOneWhomLifeHoldsPrison3r, @cylmareall, @Pulse-10101 | Open. A "what works, what doesn't yet" section would answer it. |
| 29 | **Asks for the use of AI coding tools to be disclosed.** Two others mention "AI slop" in passing. | @thejoopii, @falkgaard, @cylmareall | Answered in the thread; the player still wants it stated openly |
| 30 | YouTube's compression hurts the trailer; suggests uploading at 1440p60 | @dragunovbogdan1424 | Open |
| 31 | Automatic captions turn "the mill in Paws" into "the melon paws" | @Bargeral | Open. Uploading captions made from the script would fix it. |
| 48 | Linux: the game file may need to be made executable before it runs | @DogsaladSalad | Should be fixed: said about 0.2.0. The 0.4.0 zip is built so the file keeps its permission to run |
| 49 | Link Bluesky in the video descriptions, next to X | @Eli-ignr-all-prv-inst-b-honest | Open |

## GitHub housekeeping

| # | Item | Notes |
|---|---|---|
| 41 | Self-test mode for automatic builds (#24) | Open since March 2025, from rsaarelm |
| 42 | Issue #50, "Can't seem to run this properly" | Answered in August 2025 and the player was happy; can be closed |
| 43 | Ten old pull requests, February to April 2025: #20, #21, #26, #27, #28, #31, #32, #33, #34, #35 | Not reviewed here. Builds and models have changed a lot since, so many may no longer be needed |
