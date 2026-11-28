# Phase 1: audit, hard parts, performance and memory budget

Source: `HotlineMiami.gmx/Source/GameMaker Studio 1.4/` (approved 2026-11-26).
Numbers marked [L] were measured locally with `tools/inventory.py` and shell scans. Numbers marked [E] are estimates that slice 1 and later profiling must replace with hardware measurements.

Reproduce:
```
python -m venv tools/.venv && tools/.venv/Scripts/pip install -r tools/requirements.txt
tools/.venv/Scripts/python -I tools/inventory.py "HotlineMiami.gmx/Source/GameMaker Studio 1.4" build/inventory
```
(Runs in ~10 s. Writes `build/inventory/inventory.json`, which git ignores.)

---

## 1. Inventory [L]

| Asset | Count | Size |
|---|---|---|
| Sprites | 1,504 sprites, 9,654 frames, none over 1024 px | **128.0 MiB raw RGBA8 → 63.8 MiB after alpha-trim** (31.9 MiB at RGBA4444) |
| Collision masks | 1,372 rectangle (kind 0, per-frame), 132 precise (kind 1, 50 per-frame) | Precise masks become 1-bit bitmaps |
| Tilesets | 2 in use: `tlFloorTiles` 816×368 (104,376 tiles) and `tlCorners1` 24×24 (4,075) | One 1024×512 texture |
| Objects | 861, 31,961 lines of GML in events | |
| Scripts | 425, 15,819 lines | ~2,000 of them are dialogue tables (`scrGetMessage*`) |
| Rooms | 159. Largest: `rmEurogamer` 1500×640, `rmHighballer` 808×800 (340 instances, 2,178 tiles) | 18,807 placed instances, 108,453 tiles |
| Views | Gameplay view **480×270**. Menus/cutscenes 640×480 | |
| Music | 29 Ogg Vorbis files, **121.5 min**, all 44.1 kHz stereo, ~223 kbps | 193.7 MiB |
| SFX | 75 WAV, 137 s total. 58 mono 44.1k, 14 stereo 44.1k, 3 mono 22k. 64 distinct sounds played by code | 15.3 MiB PCM |
| Fonts | 23 GM font resources plus TTFs | <1 MiB |

**Naive load** (everything decoded at once, RGBA8, PCM): 128 + 194 MiB decoded music (≈1.3 GiB as PCM) + 15 MiB. That's impossible, as expected. The plan below brings the resident set to ~85 MiB.

### Per-room texture working set
`inventory.py` builds an upper-bound closure for each room: placed objects → sprites, parents, objects created, scripts called, and any sprite named in that code.

- The whole set reachable from the player and controllers, i.e. a room with only the start object (`rmControls`): **673 sprites, 28.4 MiB trimmed RGBA8**. This is effectively the **global core set**: player, every weapon, masks, HUD and enemies reachable through shared scripts.
- The worst gameplay room, `rmHouse5Upstairs`, comes to 711 sprites, **33.7 MiB**. Rooms add only **0–5 MiB** on top of the core.
- **Design consequence:** no per-floor atlas streaming is needed. Keep a resident core atlas (~28 MiB trimmed, ~36 MiB after POT packing) and load a small per-room atlas when a room loads. Fall back to RGBA4444 for low-colour sprites if packing overhead is worse than 1.3×.

---

## 2. Hard parts

| # | Area | What the original does [L] | 3DS approach | Risk |
|---|---|---|---|---|
| 1 | **Camera rotation and zoom** | `view_angle[0]` (145 uses) plus `d3d_set_projection_ortho` (71). The camera sways and rotates | The whole scene goes through a citro3d ortho matrix with rotation. The runtime treats `view_angle` as matrix input | Low |
| 2 | **Gore/decal surfaces** | `objGoreSurface` stamps blood, shells, debris, bodies and clothing into 3 room-sized surfaces at **2× room scale**, then destroys the instances. Rooms up to 1500×640 → 3000×1280 per surface (more than the 1024 limit) | Bake at **1× scale** (the top screen shows the 480×270 view at 0.83×, so 2× detail is never visible). Split each surface into 1024×512 tiles (`surface_*` is virtualised by the runtime). Typical room is 1 tile × 3 surfaces = 6 MiB RGBA8. Worst (`rmEurogamer`) is 4 tiles × 3 = 24 MiB RGBA8, or 12 MiB with RGBA4444 for that room only | **Medium**: render-to-texture in linear FCRAM vs VRAM needs a slice-1 check [M] |
| 3 | **Tile "surface" mode** | `scrSurfaceTiles` can pre-render tile layers to a 3× room surface (behind `global.surfaces`) | Ignore this path. Build static per-room **tile vertex buffers** once at room load: zero CPU per frame, frustum-culled by 256 px chunk | Low |
| 4 | **Lighting** | `objLightingEngine`: 500×272 surface with subtract/add-blended circle gradients (dream levels and a few others). `objDiscoLights`, `objSequence12Light`, `objTutorialLight` are similar | 512×512 render target with the same blend modes. `draw_circle_color` becomes a triangle fan with vertex colours | Low |
| 5 | **Blend modes** | `draw_set_blend_mode` 364×: normal, add, subtract, ext | PICA200 blend equations cover add and normal. `bm_subtract` in GM = `(0, 1−src colour)`, which also maps directly | Low |
| 6 | **Fog-as-tint** | `d3d_set_fog` 40× (the GM trick for drawing a sprite as a solid colour, e.g. flashes and silhouettes) | TexEnv stage: colour = constant, alpha = texture alpha. No real fog | Low |
| 7 | **Line of sight** | `scrCollisionLineExt` steps 3 px along the ray and calls `place_meeting` against 3 object types at each step (~73 steps for the 220 px range). Each enemy checks once every 30 frames | Transpiled as-is, with `place_meeting` on a 32 px uniform grid. Optional later: an intrinsic DDA raycast that replaces the script. ≈30 enemies × 220 checks / 30 frames ≈ 220 grid queries per frame | Low |
| 8 | **Pathfinding** | `mp_grid` 38 uses (16 px cells), `mp_grid_path` for chase/return | Native A* on the grid. One grid per room, rebuilt only when doors change | Low–medium (per-path cost [E] ~0.1–0.5 ms on a 50×40 grid) |
| 9 | **Collision** | `place_meeting` 460 sites, mostly rectangle masks. 132 precise masks | Bounding-box broadphase plus 1-bit mask test only for kind-1 sprites | Low |
| 10 | **Instance churn** | `instance_create` 1,570 sites. Shells, blood and debris spawn heavily during fights | Pooled allocator per object type, with free lists | Medium (burst cost) |
| 11 | **`with` / `other`** | 984 `with obj…` blocks | Typed per-object instance lists. Parent dispatch expanded at transpile time | Medium (semantics) |
| 12 | **Music paths** | Code builds `working_directory+"\X.mp3"` (168×) but the shipped files are `.ogg` (the GMS port's music extension does the mapping) | The runtime maps any `*.mp3` / `*.ogg` name to the romfs stream ID | Low |
| 13 | **Windows-only calls** | Steam (`external_call` 59×), GMSched DLL, `window_*`, `display_*` (119) | Stubs. `display_*` returns 400×240 or reports the original logical size as needed | Low |
| 14 | **Mouse aim** | `mouse_x/y` / `global.mousex` (133 `mouse_` uses), `keyboard_check` 145 | Virtual cursor driven by the C-stick or touch (Phase 2). Keys go through the remap layer | Medium (feel) |
| 15 | **Screen shake** | Done through view offsets and angle | Free with item 1 | Low |
| 16 | **Large rooms** | Up to 1500×640, 2,560 tiles | Chunked tile buffers. The gore tiles in item 2 are the only real cost | Low |

There are no shaders and no `execute_string`. That confirms strategy B.

---

## 3. Performance budget (New 3DS, 804 MHz, L2 on)

**Target: 60 fps logic and render** (GM room speed is 60 everywhere). Fallback: render at 30 fps while keeping logic at 60 (two logic ticks per frame) so game speed matches the original. That's preferred to halving logic.

### Core 0 (app core): 16.67 ms per frame
| Item | Budget | Basis |
|---|---|---|
| Input scan and remap | 0.1 ms | Shared-memory read [E] |
| GML logic (step/alarm/collision events, transpiled) | **6.0 ms** | ~300 active instances worst case (`rmHighballer` 340 placed) at ~20 µs each [E] |
| Pathfinding and LOS | 1.0 ms | Item 7 and 8 estimates |
| Draw-event execution and batch building | 3.5 ms | ~600 sprites per frame visible worst case at ~5 µs each [E] |
| citro3d frame begin/end, command submit, top+bottom | 1.5 ms | [E] |
| Bottom-screen UI | 0.5 ms | Redrawn only when it changes |
| **Headroom** | **4.0 ms** | |

### GPU (runs alongside the CPU)
| Item | Budget |
|---|---|
| Top screen gameplay, 400×240 (tiles as static VBO plus sprites) | 5 ms [E] |
| Gore stamps into surface tiles (bursty) | 1 ms |
| Lighting surface (only in rooms that use it) | 1 ms |
| Bottom screen | 1 ms |
| Headroom | 8 ms |

### Other cores
| Core | Work |
|---|---|
| Core 2 (needs exheader flag, `.cia`) | Vorbis decode for music, asset loading and texture decompression on room change. Expected cost: 10–20% of the core for 44.1 kHz stereo [E, M in slice 8] |
| Core 1 (syscore, `APT_SetAppCpuTimeLimit` 30%) | Fallback for the same work if core 2 is unavailable (e.g. `.3dsx` under HBL) |
| DSP | All SFX (ADPCM) and music PCM mixing, 24 channels |

**Profiling method:** `svcGetSystemTick` brackets around each phase (268 MHz tick), shown in an on-screen overlay and logged over `3dslink`/the debug console. The worst-case room for the Phase 3 step 11 pass will be `rmHighballer` or `rmHouse5Upstairs`.

---

## 4. Memory budget (124 MB application region; real free memory [M] in slice 1)

| Item | Budget | Notes |
|---|---|---|
| Code (transpiled ~48k GML lines) + runtime + libs | 8 MiB | [E] ~150 bytes of ARM code per GML line |
| Static data: dialogue, room instance/tile tables | 3 MiB | Rooms loaded one at a time |
| Instance heap and runtime structures | 8 MiB | Pools |
| **Core sprite atlas** (resident) | **36 MiB** | 28.4 MiB trimmed RGBA8 × 1.25 packing |
| Per-room sprite atlas | 8 MiB | 0–5 MiB measured delta + packing |
| Tileset | 2 MiB | 1024×512 RGBA8 |
| Gore surfaces | 12 MiB | RGBA8 for normal rooms (6 MiB). RGBA4444 fallback for the 3 largest rooms |
| Lighting/other surfaces | 2 MiB | |
| Fonts and bottom-screen UI atlas | 3 MiB | |
| Framebuffers and render targets (VRAM/linear) | 2 MiB | |
| SFX resident, DSP-ADPCM | 5 MiB | 15.3 MiB PCM / ~3.5 |
| Music stream buffers and Vorbis state | 1 MiB | |
| **Total** | **90 MiB** | **~30 MiB headroom** in 124 MB (minus the libctru/system share [M]) |

Linear vs heap: textures, surfaces, framebuffers and audio (~70 MiB) must be linear. Code, heap and static data (~19 MiB) are regular heap. The startup split is set from this table once slice 1 reports the real free amount.

Storage (romfs in the `.cia`, or an SD data folder for the `.3dsx`): music 194 MiB (original Vorbis) + textures ~40 MiB compressed + rest ~10 MiB ≈ **~245 MiB**.

---

## 5. What Phase 1 changed in the plan
- **No per-floor streaming**: a resident core atlas plus a small per-room atlas fits.
- **Gore surfaces at 1× instead of 2×**: the only way they fit the 1024 limit and memory. No visual loss at the 3DS display scale.
- **Static tile VBOs instead of the original's 3× tile surfaces.**
- **Logic stays at 60 Hz even if rendering drops to 30.**
- The `.mp3` name mapping and Steam stubs are needed from the very first room.
