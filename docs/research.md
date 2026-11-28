# Phase 0 research: Hotline Miami → New Nintendo 3DS

Status key: **[V]** confirmed in a cited source · **[M]** must be measured in slice 1 (sources disagree or are silent) · **[L]** measured locally from `HotlineMiami.gmx/`.

Research date: 2026-11-26.

---

## 0. Source audit (step 0)

`./source/` does not exist. The working folder `C:\Projects\3ds` contains one directory, `HotlineMiami.gmx/`. It is a **clone of a third-party GitHub repository**, not a dump of a retail install:

| Item | Finding |
|---|---|
| Git origin | `https://github.com/Pi0h1/HotlineMiami.gmx.git` [L]. The author's devlog describes it as a cleaned-up base for modding, ported from the GameMaker 7/8 original to GMS 1.4 (https://pi0h1.itch.io/hlm-redux/devlog/482191/on-the-future-of-hotline-miami-redux) |
| Recent commits | "surfaces and a lot of misc fixes", "rewrote global.factor … replaced it with scrGetFactor", "fixed annoying music crash when trying to port game to gm2", "**disabled extra levels**" [L] |
| `Source/Game Maker 7.0 & 8.1/` | Original-format project: `HotlineMiami.gmk` and `HotlineMiami.gm81` (binary GM8 project files), plus the Windows runtime DLLs (bass, cg, steam_api, GMXInput…), `README.txt` ("Hotline Miami 1.1 … Dennaton Games"), saves and logs [L] |
| `Source/GameMaker Studio 1.4/` | **GameMaker Studio 1.4 project** (`HotlineMiami.project.gmx`) with readable XML and GML [L] |
| `Media/` | Fonts for HM1 and HM2 (2.3 MB) [L] |
| `data.win` | **Not present.** No compiled game is in the folder [L] |
| Size | 921 MB total, 587 MB of which is `.git` history [L] |

### Contents of the GMS 1.4 project [L]

| Asset type | Count | Disk size | Notes |
|---|---|---|---|
| Sprites | 1,504 `.sprite.gmx`, 9,658 frame PNGs | 27 MB | 0 frames over 1024 px. **33.9 Mpx total = 129 MiB as raw RGBA8** |
| Backgrounds/tilesets | 4 | 85 KB | |
| Objects | 861 | 5.4 MB | Event code is inline GML in XML. ~98.7k lines of XML in total |
| Scripts | 425 `.gml` | 1.3 MB | 15,394 lines. Largest: `scrGetMessage` (2,081 lines of dialogue), `scrPlayerShoot` (646), `scrUpdateMaskPos` (645) |
| Rooms | 159 | 23 MB | 18,807 placed instances, 108,453 tiles. All rooms at 60 room speed |
| Sound effects | 75 WAV | 16 MB | |
| Music | 29 OGG in `datafiles/` | ~203 MB | Streamed files, not sound resources |
| Fonts | 23 font definitions (46 files) | 0.6 MB | |
| Extensions | `GMSched` (Windows DLL) | | Plus `external_call` into Steam/AlienInMiami DLLs (59 call sites). These must be stubbed |

### Engine features in use (grep counts over objects + scripts) [L]

| Feature | Count | Port impact |
|---|---|---|
| `instance_create` | 1,570 | Instance pool and allocator speed matter |
| `place_meeting` | 460 | Main collision primitive. Needs a spatial grid |
| `draw_set_blend_mode` | 364 | PICA200 blending handles it |
| `audio_play_sound` | 577 | Already the GMS 1.4 audio API |
| `file_text_*` | 156 | Save, options and level files. Map to SD |
| `d3d_*` | 111 | Needs checking: probably transforms or a fake perspective |
| `surface_*` | 56 create, 100 set_target | Render-to-texture (blood, lighting). citro3d supports texture render targets |
| `view_angle[0]` | 145 | **Camera rotates.** The scene must be drawn through a matrix, not blitted |
| `collision_line` | 2 | Line-of-sight is rarely used, so it's cheap |
| `shader_*`, `execute_string` | 0 | No shaders and no runtime eval. **Good for transpiling** |
| `variable_local_*` | 5 | Minor dynamic access |

Gameplay view: 129 room views are **480×270** (port 1366×768). 1,105 are 640×480 (inactive default views, mostly) [L]. 480×270 → 400×240 is a 0.833 scale, or a 1:1 crop that keeps 83% × 89% of the view.

> **Provenance flag (your call):** your brief says assets come from "your own copy of the game" and that `data.win` would be extracted. What is here is someone else's published repository of the full source project, the original `.gmk`, and Windows binaries. I've treated it as your input, as instructed. Either way the port repo will never contain any of it (see `.gitignore`).

---

## 1. New 3DS hardware budget

### CPU and cores
- New 3DS: ARM11 MPCore, 4 cores, up to 804 MHz, L2 cache (secondary source: https://en.wikipedia.org/wiki/New_Nintendo_3DS) [V]
- `osSetSpeedupEnable(true)` is the libctru call to turn on the high clock and L2 cache. It replaced older PTM-based code in SDL's 3DS port (https://git.axiodl.com/encounter/SDL/commit/af2bc2ed0e3a2c131f40aaec8acfc43a0ec759d5.diff). SDL's 3DS build enables it by default (https://git.kmx.io/kc3-lang/SDL/_tree/6784d84c9dec5177b26f71ea6cd7ebb396a195af/docs/README-n3ds.md) [V]
- In a `.cia`, the exheader can also request `CpuSpeed: 804MHz` and `EnableL2Cache: true` through the makerom RSF (https://github.com/SaturnSH2x2/PayloadSpinner3DS/blob/master/assets/PayloadSpinner3DS.rsf, parser in https://github.com/Relys/Project_CTR/blob/master/makerom/rsf_settings.c) [V]
- **Core IDs:** core 0 is the app core and is always usable. Core 1 is the system core: an app may create threads on it after `APT_SetAppCpuTimeLimit` (https://libctru.devkitpro.org/thread_8h.html, https://libctru.devkitpro.org/svc_8h.html). On New 3DS, valid IDs are below 4, and 2 and 3 are the extra cores. Per 3dbrew, creating a thread on core 2 requires exheader kernel flag 0x2000 for non-BASE processes (https://www.3dbrew.org/wiki/Multi-threading, quoted in search results; the page returned 403 to my fetch) [V, with partial access]
- `APT:SetApplicationCpuTimeLimit` sets the percentage of syscore time the app gets (range 5–89%). Per 3dbrew, going above 30% helps on New 3DS (https://www.3dbrew.org/wiki/APT:SetApplicationCpuTimeLimit) [V]. A libctru issue reports poor performance at high limits (mirror of devkitPro/libctru#556: https://identichosting.duckdns.org/devkitPro/libctru/issues/556) [M]
- **Whether core 2 is reachable from a `.3dsx` under the Homebrew Launcher** depends on the host process's exheader. Core 3 is reserved by the system. **[M]**: slice 1 will try `threadCreate` on cores 1, 2 and 3 and log the result codes.

### Memory
- FCRAM is 128 MiB on Old 3DS and 256 MiB on New 3DS, split into APPLICATION, SYSTEM and BASE regions (https://www.3dbrew.org/wiki/Memory_map) [V]
- New 3DS application memory modes are Legacy (falls back to the Old 3DS size), **Prod = 124 MB** (retail), Dev1 = 178 MB and Dev2 = 124 MB. Requested in the NCCH extended header (https://www.3dbrew.org/w/index.php?diff=17956). The makerom RSF key is `SystemModeExt: Legacy|124MB|178MB` (PayloadSpinner RSF above) [V]
- 178 MB mode: HOME Menu can't run alongside it, so returning HOME crashes or isn't available (Luma3DS sample config: https://3ds.hacks.guide/assets/config.ini) [V]. **Decision: target 124 MB.**
- **.3dsx:** every Homebrew Launcher app runs inside the launcher's process. The memory mode can't change after the launcher starts. Changing it needs a firmlaunch (Luma3DS maintainer, https://github.com/LumaTeam/Luma3DS/issues/1862) [V]. Luma's "autoboot homebrew" option lists N3DS normal = 124 MB (config.ini above). **What a `.3dsx` launched from the usual Rosalina/Download Play route actually gets on N3DS is [M].** Slice 1 logs `osGetMemRegionFree(MEMREGION_APPLICATION)`.
- **Linear vs heap:** GPU-visible buffers (textures, vertex and command buffers, framebuffers, NDSP wave buffers) must be in linear memory (`linearAlloc`). Ordinary `malloc` comes from the app heap. libctru splits the app region between them at startup (`__ctru_heap_size` and `__ctru_linear_heap_size` are overridable). The split is chosen in slice 1 and recorded. Exact default sizes [M].
- VRAM: 6 MB, used for render targets and depth. Textures live in linear FCRAM. [M: confirm budget with citro3d `vramAlloc` in slice 1]

### Screens
- Top: 400×240 per eye, or 800×240 when the stereo "wide" mode is set. Bottom: 320×240 resistive touch (Wikipedia above) [V]
- Framebuffers are physically **rotated 90°**: memory is 240×400 and scans in columns. Format values include RGB565 and RGBA8 (https://www.3dbrew.org/wiki/GPU/External_Registers; rotation report in libctru issue 579, mirror https://ghproxy-9d2.pages.dev/devkitPro/libctru/issues/579) [V]. citro3d/citro2d handle this with a rotated projection (`Mtx_OrthoTilt`).
- The right-eye framebuffer address is top screen only (https://3dbrew.org/wiki/GX_Commands) [V].

### GPU (PICA200)
- Max texture dimension is 1024 on either axis (https://www.3dbrew.org/w/index.php?diff=12272) [V]. Texels are stored in Z-order (Morton) tiles (same page) [V]. Power-of-two dimensions are standard practice with citro3d. **[M]**: I found no primary page stating the POT rule. We'll author everything POT regardless.
- Formats: RGBA8888, RGB888, RGBA5551, RGB565, RGBA4444, IA8, HILO8, L8, A8, LA4, L4, A4, ETC1, ETC1A4 (https://www.3dbrew.org/w/index.php?diff=13103; matches the tex3ds `-f` list, https://github.com/devkitPro/tex3ds) [V]
- tex3ds generates atlases (`-a`), compresses (lz11 and others) and emits a header. License GPL-3.0, but it's a build tool and its output isn't covered (https://github.com/devkitPro/tex3ds) [V]
- citro2d sits on citro3d and supports tex3ds sprite sheets (https://github.com/devkitPro/citro2d) [V]. A devkitPro forum report puts it near ~350 sprites per screen before lag on Old 3DS (https://devkitpro.org/viewtopic.php?p=16670). That's anecdotal [M].
- **Implication:** HM needs a rotating camera, blend modes and render-to-texture surfaces, and some rooms draw a lot (108k tiles across 159 rooms). Plan: a **custom citro3d sprite/tile batcher**, with one vertex buffer per frame, sorted by texture page and depth. citro2d only for bottom-screen UI if it's convenient.

---

## 2. Input on New 3DS
- `hidCstickRead` is a macro for `irrstCstickRead`, which reads the C-stick through the ir:rst service (https://libctru.devkitpro.org/irrst_8h.html) [V]. Raw range is about ±0x9C (±156), centre 0 (https://www.3dbrew.org/wiki/IRRST_Shared_Memory) [V]
- ZL/ZR and the C-stick also appear as digital bits (`KEY_ZL`, `KEY_ZR`, `KEY_CSTICK_*`, marked New 3DS only) and are merged into the normal key state (https://libctru.devkitpro.org/hid_8h.html) [V]
- Circle pad: `hidCircleRead`, range about ±156 (https://libctru.devkitpro.org/hid_8h.html) [V]
- Touch: `hidTouchRead` fills **one** `touchPosition`. The panel is resistive and single-point. Two fingers produce an averaged point, not two touches (same header) [V for the API, M for the averaging behaviour on hardware]
- Polling cost: `hidScanInput` reads shared memory that the HID sysmodule updates. It's not an IPC round trip (https://libctru.devkitpro.org/input_2read-controls_2source_2main_8c-example.html). Expect microseconds [M].
- Deadzones: no hardware deadzone. Pick our own (initial 15% radial for the pad, 20% for the C-stick, to be tuned on hardware).
- **Azahar:** has a New 3DS system model setting. In the libretro core, the right analog stick can be set to "C-Stick", "Touchscreen Pointer" or both (default both, which **conflicts** with touch-aim testing). ZL/ZR map to L2/R2. Analog deadzone 0–35% (https://docs.libretro.com/library/azahar/, https://wiki.retrobat.org/systems-and-emulators/supported-game-systems/portable-game-consoles/nintendo-portable-game-consoles/nintendo-3ds) [V]. Set it to "C-Stick" only for our tests.

---

## 3. Toolchain
- Windows: run the devkitPro graphical installer and tick 3DS. Then from devkitPro MSYS: `pacman -S 3ds-dev` (https://devkitpro.org/wiki/Getting_Started, https://devkitpro.org/wiki/devkitPro_pacman) [V]
- `3ds-dev` provides devkitARM, libctru, citro3d, citro2d, tex3ds, 3dsxtool and smdhtool. Portlibs (`3ds-libvorbisidec`, `3ds-opusfile`, `3ds-libopus`, `3ds-libogg`…) also install through pacman (https://devkitpro.org/wiki/portlibs, package list in https://github.com/deltabeard/ctrmus) [V]
- `makerom` (CIA/CCI) comes from Project_CTR (https://github.com/3DSGuy/Project_CTR/releases). One report says v0.18.2 segfaults and v0.18 works [V as a report, M for us]. `bannertool` is a separate download for CIA banners [M: pick a maintained fork].
- **.3dsx vs .cia:** a `.3dsx` goes in `sdmc:/3ds/` and launches from the Homebrew Launcher. A `.cia` installs to HOME Menu (https://wiki.hacks.guide/wiki/3DS:Installing_software) [V]. A `.cia` declares services, memory and CPU in its RSF. A `.3dsx` inherits the launcher's setup (https://ankush.one/blogs/nintendo-3ds-homebrew/, a blog, consistent with Luma #1862) [V].
- **Decision:** build both from one Makefile. The `.cia` is the reference target, with `SystemModeExt: 124MB`, `CpuSpeed: 804MHz`, `EnableL2Cache: true`, and kernel flags allowing core 2. The `.3dsx` is for fast iteration in Azahar, and must run within whatever slice 1 measures.

---

## 4. Audio
- NDSP has 24 channels (IDs 0–23). Encodings are PCM8, PCM16 (mono and stereo) and DSP-ADPCM (**mono only**) (https://libctru.devkitpro.org/ndsp_8h.html, https://libctru.devkitpro.org/channel_8h_source.html) [V]
- DSP-ADPCM is decoded on the DSP, so the ARM cores pay nothing. Size is about 4 bits per sample.
- Vorbis: `libvorbisidec` (Tremor, integer-only). Opus: `opusfile`/`libopus`. Both ship as devkitPro portlibs, and ctrmus plays both on 3DS (https://github.com/deltabeard/ctrmus) [V]. **CPU cost per stream at 804 MHz [M]**: I found no published 3DS numbers.
- The soundtrack is 29 Ogg Vorbis files, ~203 MB [L]. That's too big for RAM, so it has to stream from romfs or SD.
- **Plan (to be confirmed by measurement in Phase 1):**
  - SFX (75 WAV, 16 MB raw): convert to mono DSP-ADPCM, resident in linear memory, zero CPU.
  - Music: stream the **original Ogg Vorbis files unchanged** through Tremor on a worker thread (core 1 or 2), with no generational loss. Fallback if Tremor costs >10% of a core: re-encode to Opus (lower memory, similar CPU) or to stereo ADPCM as two mono channels (zero CPU, ~4× the size of Vorbis).

---

## 5. GameMaker source extraction
- **We have the source project**, so decompilation isn't needed. GML is readable text in `.gml` files and in the object XML [L].
- `.gmx` is documented XML: sprites list frames, origin, bounding box and collision kind; rooms list views, instances (with creation code), tiles and backgrounds [L].
- If a `data.win` route is ever needed (for example to compare against the retail build): UndertaleModTool reads GMS 1.x/2 `data.win`, decompiles GML to readable code, and has `ExportAllCode.csx` and `ExportAllSprites.csx` scripts (https://github.com/UnderminersTeam/UndertaleModTool, https://tcrf.net/Help:Contents/Finding_Content/Game_Engines/GameMaker:_Studio). Room export needs third-party tools such as gm2tiled (https://docs.rs/crate/gm2tiled/0.1.0/source/readme.md). The decompiler output is GML-like but not original source (https://yal.cc/on-gamemaker-studio-game-decompilation/) [V].
- Sprite texture pages in `data.win` pack frames with padding. The `.gmx` route gives us per-frame PNGs directly [L].

---

## 6. Prior art

| Project | What | License | Reusable for us? |
|---|---|---|---|
| **Cinnamon** (https://github.com/Project-Sunshine-Native/cinnamon) | Butterscotch fork: a GMS bytecode runner for 3DS/Wii U. Undertale reported at ~30 fps on both Old and New 3DS (self-reported, https://80.lv/articles/pizza-tower-runs-on-3ds-due-to-custom-gml-runner-cinnamon/) | AGPL-3.0 (inherited) | Proof that a VM runs on 3DS, at 30 fps for a far lighter game. Needs `data.win`, which we don't have. AGPL would cover our engine. **Reference only** |
| **Butterscotch** (https://github.com/ButterscotchRunner/Butterscotch) | GMS 1.0–2.2 runner in C, WAD 8–17, `data.win` only. README says it's "very slow" on low-end hardware with many instances | AGPL-3.0 | Same as above |
| **OpenGML** (https://github.com/maiple/opengml) | GML 1.4 interpreter for desktop. **Loads `.project.gmx` directly**. SDL2/OpenGL, debugger | **MIT** | **Yes:** its parser can feed our transpiler front end, and it's a desktop **reference oracle** for differential testing |
| GM8Emulator (https://github.com/OpenGM8/GM8Emulator) | GM8 runner rewrite | (check) | Reference for GM8 semantics if we read the `.gmk` |
| Abstraction Games' HM port (PS3/Vita) (https://www.slideshare.net/FransKasper/from-gamemaker-to-game-baker-porting-hotline-miami, https://www.abstraction.games/game/hotline-miami) | Converted GameMaker data and code into a shared C++ codebase with in-house tools (ENIGMA-derived and "IRONY.NET") on their "SilverWare" layer | Proprietary | **Strategy evidence:** the shipped console port used build-time conversion to C++ (strategy B) |
| YoYo Compiler (YYC) | YoYo's own GML→C++ path | Proprietary | Same evidence for B |

---

## 7. Strategy comparison

Scores are 1–5 (5 best). The input: **all logic exists as readable GML** (~15k script lines plus event code in 861 objects), with no `execute_string` or shaders. It's GM8-era code moved to the GMS 1.4 API.

| | (A) GML interpreter/VM on 3DS | (B) Transpile GML → C++ + GM-compat runtime | (C) Hand rewrite in C++ |
|---|---|---|---|
| CPU cost on N3DS | 2: dispatch and dynamic lookup per op. Cinnamon gets ~30 fps on lighter games | **4**: native code. Variants remain, but hot paths can get typed fast paths | 5 |
| Time to first playable | 3: needs a full VM plus the runtime | 3: needs a transpiler plus the runtime (the runtime is the same work as in A) | 1: 861 objects to rewrite by hand |
| Fidelity | 5 | **5**: same logic, same order of events | 2: drifts by construction |
| Debuggability | 3: needs a VM-level debugger | **4**: `#line` maps back to `.gml`, so gdb/GDB-stub and Azahar's GDB see original line numbers | 5 |
| Use of the existing source | 5 | **5** | 1 |
| Licensing | Cinnamon/Butterscotch are AGPL. Our own VM would be clean | Clean. OpenGML parser is MIT | Clean |
| **Total** | 21 | **26** | 15 |

**Recommendation: (B)**, chosen by the user (transpile the GML to C++).
